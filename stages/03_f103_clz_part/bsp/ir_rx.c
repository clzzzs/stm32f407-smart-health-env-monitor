#include "ir_rx.h"
#include "tim.h"    /* 引入 CubeMX 生成的 TIM2 句柄: extern TIM_HandleTypeDef htim2; */
#include <stdio.h>

/* =====================================================================
 * 中断与主循环共享变量 (凡是中断里改、主循环里读的变量都必须加 volatile!)
 * ===================================================================== */
static volatile uint16_t s_pulses[IR_MAX_PULSES]; /* 原始捕获脉宽数组 (单位: us) */
static volatile uint16_t s_count      = 0U;       /* 已捕获到的脉宽点数 */
static volatile uint8_t  s_capturing  = 0U;       /* 1=正在接收一帧中, 0=空闲等待下降沿 */
static volatile uint8_t  s_expect_ris = 0U;       /* 1=下一次等上升沿, 0=下一次等下降沿 */
static volatile uint8_t  s_ready      = 0U;       /* 1=整帧接收完毕, 等待主循环取走 */
static volatile uint8_t  s_paused     = 0U;       /* 1=暂停接收(发码时屏蔽自收) */

/* ---------------------------------------------------------------------
 * 1. 初始化并启动 TIM2_CH1 输入捕获 + 50ms 溢出超时中断
 * --------------------------------------------------------------------- */
void IR_Rx_Init(void)
{
    s_paused = 0U;
    IR_Rx_Restart();
}

/* 暂停接收 (发射红外码前调用, 防止自己录到自己) */
void IR_Rx_Pause(void)
{
    s_paused    = 1U;
    s_capturing = 0U;
    s_count     = 0U;
    HAL_TIM_IC_Stop_IT(&htim2, TIM_CHANNEL_1);
    HAL_TIM_Base_Stop_IT(&htim2);
}

/* 清空状态并重新开始等待下一帧遥控器信号 */
void IR_Rx_Restart(void)
{
    s_paused     = 0U;
    s_capturing  = 0U;
    s_count      = 0U;
    s_ready      = 0U;
    s_expect_ris = 0U;

    /* 先停掉定时器, 复位计数器和极性(回到等第一个下降沿), 清掉残留中断标志 */
    HAL_TIM_IC_Stop_IT(&htim2, TIM_CHANNEL_1);
    HAL_TIM_Base_Stop_IT(&htim2);
    __HAL_TIM_SET_COUNTER(&htim2, 0U);
    __HAL_TIM_SET_CAPTUREPOLARITY(&htim2, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_FALLING);
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_UPDATE | TIM_FLAG_CC1);

    /* 重新开启输入捕获中断 + 50ms 溢出超时中断 */
    HAL_TIM_Base_Start_IT(&htim2);
    HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1);
}

/* 查询是否有新帧就绪 */
uint8_t IR_Rx_IsReady(void)
{
    return s_ready;
}

/* ---------------------------------------------------------------------
 * 2. 取出整帧脉宽数据, 并自动做 200us 近距展宽补偿!
 *    原理: VS1838B 收到强红外光时, 输出低电平(Mark)会被拉宽约 200us,
 *          紧接着的高电平(Space)会相应缩短约 200us (两者之和周期不变)。
 *          这里把偶数位(Mark)减 200us、奇数位(Space)加 200us 还原真实脉宽!
 * --------------------------------------------------------------------- */
uint16_t IR_Rx_GetFrame(uint16_t out_buf[], uint16_t max_len)
{
    uint16_t n = (s_count < max_len) ? s_count : max_len;
    uint16_t i;

    for (i = 0; i < n; i++)
    {
        uint16_t w = s_pulses[i];

        if ((i % 2U) == 0U)
        {
            /* 偶数位是 Mark(有载波): 减去 200us 展宽 (保护下限防止减成负数) */
            if (w > (IR_RX_STRETCH_COMP_US + 200U))
            {
                w -= IR_RX_STRETCH_COMP_US;
            }
        }
        else
        {
            /* 奇数位是 Space(无载波): 补回 200us (20ms 以上的超长帧间隔不用补) */
            if (w < 15000U)
            {
                w += IR_RX_STRETCH_COMP_US;
            }
        }
        out_buf[i] = w;
    }

    return n;
}

/* ---------------------------------------------------------------------
 * 3. HAL 库输入捕获中断回调函数 (每来一个上升沿/下降沿自动进入这里!)
 *    直接重写 HAL 的 __weak 弱函数, 不用去改 CubeMX 生成的 stm32f1xx_it.c
 * --------------------------------------------------------------------- */
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM2 || s_paused != 0U || s_ready != 0U)
    {
        return;
    }

    if (s_capturing == 0U)
    {
        /* 收到本帧第 1 个下降沿 (引导码亮开始):
         * 把计时器清 0, 标记开始录码, 立刻切去抓下一个上升沿! */
        __HAL_TIM_SET_COUNTER(&htim2, 0U);
        s_count      = 0U;
        s_capturing  = 1U;
        s_expect_ris = 1U;
        __HAL_TIM_SET_CAPTUREPOLARITY(&htim2, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_RISING);
    }
    else
    {
        /* 读出距上一个边沿经过了多少微秒, 并把计数器清 0 给下一段重新计时 */
        uint16_t width = (uint16_t)HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_1);
        __HAL_TIM_SET_COUNTER(&htim2, 0U);

        if (s_count < IR_MAX_PULSES)
        {
            s_pulses[s_count] = width;
            s_count++;
        }

        /* 交替翻转抓边沿方向: 刚抓完上升沿就去抓下降沿, 刚抓完下降沿就去抓上升沿 */
        if (s_expect_ris == 1U)
        {
            s_expect_ris = 0U;
            __HAL_TIM_SET_CAPTUREPOLARITY(&htim2, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_FALLING);
        }
        else
        {
            s_expect_ris = 1U;
            __HAL_TIM_SET_CAPTUREPOLARITY(&htim2, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_RISING);
        }
    }
}

/* ---------------------------------------------------------------------
 * 4. HAL 库定时器溢出中断回调函数 (连续 50ms 没再收到新跳变 -> 判定本帧结束!)
 * --------------------------------------------------------------------- */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM2 || s_paused != 0U || s_ready != 0U)
    {
        return;
    }

    if (s_capturing == 1U)
    {
        s_capturing = 0U;

        /* 抗顶灯干扰双重过滤:
         * 1) 脉冲总数 >= 20 个;
         * 2) 引导码 pulses[0] >= 1500us (日光灯频闪毛刺只有 ~480us, 直接秒滤!) */
        if (s_count >= IR_RX_MIN_PULSES && s_pulses[0] >= IR_RX_MIN_HDR_US)
        {
            s_ready = 1U;   /* 有效遥控器信号! 通知主循环来取数据 */
        }
        else
        {
            /* 判定为环境光干扰噪声, 悄悄丢弃并复位等下一帧下降沿 */
            s_count      = 0U;
            s_expect_ris = 0U;
            __HAL_TIM_SET_CAPTUREPOLARITY(&htim2, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_FALLING);
        }
    }
}

/* ---------------------------------------------------------------------
 * 5. 格力协议"透视解码器" (把抓到的脉宽还原成真实的 b[0]~b[7], 5秒查清真协议!)
 *    妙招: 用 (Mark + Space) 总周期判 0/1 (约 1160us=0, 约 2220us=1, 中点 1700us),
 *          完全不受展宽误差影响!
 * --------------------------------------------------------------------- */
void IR_Rx_PrintGreeDecode(uint16_t pulses[], uint16_t count)
{
    uint8_t  b[8] = {0};
    uint8_t  footer = 0;
    uint8_t  i;
    uint16_t period;

    /* 格力单帧至少 139 个脉冲, 且引导码应在 7500~10500us 之间 */
    if (count < 139U || pulses[0] < 7500U || pulses[0] > 10500U)
    {
        printf("  [Decode] Not a 67-bit Gree frame (hdr=%u us, count=%u)\r\n", pulses[0], count);
        return;
    }

    /* 解码前半帧 32 位 -> b[0]..b[3] (脉冲下标 2..65, 低位先发 LSB) */
    for (i = 0; i < 32U; i++)
    {
        period = (uint16_t)(pulses[2U + i * 2U] + pulses[3U + i * 2U]);
        if (period > 1700U)
        {
            b[i / 8U] |= (uint8_t)(1U << (i % 8U));
        }
    }

    /* 解码中间 3 位连接码 (脉冲下标 66..71) */
    for (i = 0; i < 3U; i++)
    {
        period = (uint16_t)(pulses[66U + i * 2U] + pulses[67U + i * 2U]);
        if (period > 1700U)
        {
            footer |= (uint8_t)(1U << i);
        }
    }

    /* 解码后半帧 32 位 -> b[4]..b[7] (脉冲下标 74..137, 跳过了 72/73 的 20ms 连接码) */
    for (i = 0; i < 32U; i++)
    {
        period = (uint16_t)(pulses[74U + i * 2U] + pulses[75U + i * 2U]);
        if (period > 1700U)
        {
            b[4U + i / 8U] |= (uint8_t)(1U << (i % 8U));
        }
    }

    printf("  [GREE DECODED] Bytes: %02X %02X %02X %02X | %02X %02X %02X %02X (footer=%u, gap=%u us)\r\n",
           b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], footer, pulses[73]);
    printf("  [GREE INFO]    Power=%u, Mode=%u, Temp=%u C, Checksum=0x%X\r\n",
           (b[0] >> 3) & 1U, b[0] & 7U, (b[1] & 0x0FU) + 16U, (b[7] >> 4) & 0x0FU);
}
