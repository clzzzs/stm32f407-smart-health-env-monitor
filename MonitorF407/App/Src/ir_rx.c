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
            /* 偶数项为 Mark（载波低电平）：近距 AGC 展宽约 200 us，减去补偿值还原真实脉宽 */
            if (w > (IR_RX_STRETCH_COMP_US + 200U))
            {
                w -= IR_RX_STRETCH_COMP_US;
            }
        }
        else
        {
            /* 奇数项为 Space（静音高电平）：短间隔被压窄约 200 us，加回补偿值；长帧间隔保持不变 */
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
 * 3. HAL 库输入捕获中断回调函数 (每来一个上升沿/下降沿自动进入这里)
 * --------------------------------------------------------------------- */
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM2 || s_paused != 0U || s_ready != 0U)
    {
        return;
    }

    if (s_capturing == 0U)
    {
        /* 检测到引导码首个下降沿：清零定时器计数器，切换为等待上升沿以测量 Mark 脉宽 */
        __HAL_TIM_SET_COUNTER(&htim2, 0U);
        s_count      = 0U;
        s_capturing  = 1U;
        s_expect_ris = 1U;
        __HAL_TIM_SET_CAPTUREPOLARITY(&htim2, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_RISING);
    }
    else
    {
        /* 读取本段脉宽（1 tick = 1 us），立即清零计数器准备测量下一段 */
        uint16_t width = (uint16_t)HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_1);
        __HAL_TIM_SET_COUNTER(&htim2, 0U);

        /* 防数组越界保护：若脉冲数异常超限，丢弃本帧并恢复下降沿空闲检测 */
        if (s_count >= IR_MAX_PULSES) { s_count=0; s_capturing=0; __HAL_TIM_SET_CAPTUREPOLARITY(&htim2,TIM_CHANNEL_1,TIM_INPUTCHANNELPOLARITY_FALLING); return; }
        if (s_count < IR_MAX_PULSES)
        {
            s_pulses[s_count] = width;
            s_count++;
        }

        /* 双边沿交替翻转捕获极性：上升沿 -> 下降沿 -> 上升沿 */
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
 * 4. TIM2 溢出超时处理函数 (连续 50ms 没新跳变 -> 判定本帧结束)
 *    由 main.c 的 HAL_TIM_PeriodElapsedCallback 在 htim->Instance == TIM2 时调用
 * --------------------------------------------------------------------- */
void IR_Rx_OnTim2Overflow(void)
{
    if (s_paused != 0U || s_ready != 0U)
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
            s_ready = 1U;
        }
        else
        {
            s_count      = 0U;
            s_expect_ris = 0U;
            __HAL_TIM_SET_CAPTUREPOLARITY(&htim2, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_FALLING);
        }
    }
}

/* ---------------------------------------------------------------------
 * 5. 格力协议"透视解码器" (把抓到的脉宽还原成真实的 b[0]~b[7])
 * --------------------------------------------------------------------- */
void IR_Rx_PrintGreeDecode(uint16_t pulses[], uint16_t count)
{
    uint8_t  b[8] = {0};
    uint8_t  footer = 0;
    uint8_t  i;
    uint16_t period;

    if (count < 139U || pulses[0] < 7500U || pulses[0] > 10500U)
    {
        (void)0;
        return;
    }

    /* 解析格力前半帧 32 位数据 b[0]~b[3]（低位先发，位周期 >1700 us 判为逻辑 1） */
    for (i = 0; i < 32U; i++)
    {
        period = (uint16_t)(pulses[2U + i * 2U] + pulses[3U + i * 2U]);
        if (period > 1700U)
        {
            b[i / 8U] |= (uint8_t)(1U << (i % 8U));
        }
    }

    /* 解析前半帧末尾 3 位固定连接标志（原装格力协议为 0b010） */
    for (i = 0; i < 3U; i++)
    {
        period = (uint16_t)(pulses[66U + i * 2U] + pulses[67U + i * 2U]);
        if (period > 1700U)
        {
            footer |= (uint8_t)(1U << i);
        }
    }

    /* 跳过约 20 ms 长连接码后，解析后半帧 32 位数据 b[4]~b[7]（b[7] 高 4 位为校验和） */
    for (i = 0; i < 32U; i++)
    {
        period = (uint16_t)(pulses[74U + i * 2U] + pulses[75U + i * 2U]);
        if (period > 1700U)
        {
            b[4U + i / 8U] |= (uint8_t)(1U << (i % 8U));
        }
    }

    (void)0;
    (void)0;
}
