#include "ir_tx.h"
#include "tim.h"    /* 引入 CubeMX 生成的定时器句柄: htim1 和 htim3 */

/* =====================================================================
 * 一、底层载波与微秒延时函数 (第 7 步已验证, 保持不变)
 * ===================================================================== */

void IR_Tx_Init(void)
{
    /* 启动 TIM1_CH1 38kHz PWM 输出 (HAL 会自动使能高级定时器的 MOE 主输出) */
    HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1);
    /* 上电先把占空比清 0, 保持 PA8 静音 */
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, IR_PWM_DUTY_OFF);
    /* 启动 TIM3 1us 自由计数定时器 */
    HAL_TIM_Base_Start(&htim3);
}

void IR_Tx_DelayUs(uint32_t us)
{
    while (us > 0U)
    {
        uint16_t step  = (us > 50000U) ? 50000U : (uint16_t)us;
        uint16_t start = (uint16_t)__HAL_TIM_GET_COUNTER(&htim3);
        while ((uint16_t)((uint16_t)__HAL_TIM_GET_COUNTER(&htim3) - start) < step)
        {
        }
        us -= step;
    }
}

void IR_Tx_Mark(uint32_t us)
{
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, IR_PWM_DUTY_ON);
    IR_Tx_DelayUs(us);
}

void IR_Tx_Space(uint32_t us)
{
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, IR_PWM_DUTY_OFF);
    IR_Tx_DelayUs(us);
}

void IR_Tx_SendRaw(uint16_t pulses[], uint16_t count)
{
    uint16_t i;
    for (i = 0; i < count; i++)
    {
        if ((i % 2U) == 0U)
        {
            IR_Tx_Mark(pulses[i]);
        }
        else
        {
            IR_Tx_Space(pulses[i]);
        }
    }
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, IR_PWM_DUTY_OFF);
}

/* =====================================================================
 * 二、按位发送辅助函数 (把字节拆成一位一位按脉宽发出去)
 * ===================================================================== */

/* 低位先发 (LSB First: 先发 Bit0, 再发 Bit1 ... 格力协议专用)
 * 参数: data    = 要发送的数据
 *       bits    = 发送位数 (普通字节发 8 位, 格力中间连接标志发 3 位)
 *       mark_us = 载波点亮时长 (us)
 *       zero_us = 逻辑 0 的静音时长 (us)
 *       one_us  = 逻辑 1 的静音时长 (us) */
static void send_bits_lsb(uint8_t data, uint8_t bits,uint16_t mark_us, uint16_t zero_us, uint16_t one_us)
{
    uint8_t i;
    for (i = 0; i < bits; i++)
    {
        IR_Tx_Mark(mark_us);                /* 每一位先发固定长度的 38kHz 载波 */

        if ((data & (1U << i)) != 0U)       /* 检查第 i 位是 1 还是 0 */
        {
            IR_Tx_Space(one_us);            /* 逻辑 1: 静音时间长 */
        }
        else
        {
            IR_Tx_Space(zero_us);           /* 逻辑 0: 静音时间短 */
        }
    }
}

/* 高位先发 (MSB First: 先发 Bit7, 再发 Bit6 ... 到 Bit0, 美的协议专用) */
static void send_byte_msb(uint8_t data, uint16_t mark_us, uint16_t zero_us, uint16_t one_us)
{
    int8_t i;
    for (i = 7; i >= 0; i--)
    {
        IR_Tx_Mark(mark_us);
        if ((data & (1U << i)) != 0U)
        {
            IR_Tx_Space(one_us);
        }
        else
        {
            IR_Tx_Space(zero_us);
        }
    }
}

/* =====================================================================
 * 三、格力 & 美的标准空调红外协议发码函数
 * ===================================================================== */

/* 1. 发送格力 (YAN1F1 / YB0F2) 67 位空调指令 (双帧连发, 模拟原装遥控器) */
/* 内部辅助函数: 计算校验和并发送 1 帧完整的 67 位格力协议 (时序严格对齐 ir_Gree.cpp) */
static void send_gree_frame(uint8_t b[8])
{
    uint8_t chk;

    /* 按格力公式计算 4 位校验和, 存入 b[7] 高 4 位 */
    chk = (uint8_t)(((b[0] & 0x0FU) + (b[1] & 0x0FU) + (b[2] & 0x0FU) + (b[3] & 0x0FU) +
                     (b[4] >> 4)    + (b[5] >> 4)    + (b[6] >> 4)    + 10U) & 0x0FU);
    b[7] = (uint8_t)(chk << 4);

    /* (1) 引导码: 9000us 亮 + 4500us 灭 */
    IR_Tx_Mark(9000U);
    IR_Tx_Space(4500U);

    /* (2) 前半帧 35 位: b[0]~b[3] (32位) + 固定连接位 0b010 (3位) */
    send_bits_lsb(b[0],  8, 620U, 540U, 1600U);
    send_bits_lsb(b[1],  8, 620U, 540U, 1600U);
    send_bits_lsb(b[2],  8, 620U, 540U, 1600U);
    send_bits_lsb(b[3],  8, 620U, 540U, 1600U);
    send_bits_lsb(0x02U, 3, 620U, 540U, 1600U);

    /* (3) 格力特有连接码: 620us 亮 + 19980us (约20ms) 长停顿 */
    IR_Tx_Mark(620U);
    IR_Tx_Space(19980U);

    /* (4) 后半帧 32 位: b[4]~b[7] (含校验和) + 620us 结束位 */
    send_bits_lsb(b[4], 8, 620U, 540U, 1600U);
    send_bits_lsb(b[5], 8, 620U, 540U, 1600U);
    send_bits_lsb(b[6], 8, 620U, 540U, 1600U);
    send_bits_lsb(b[7], 8, 620U, 540U, 1600U);
    IR_Tx_Mark(620U);

    /* 发完立刻关闭 38kHz 载波 */
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, IR_PWM_DUTY_OFF);
}

/* 1. 发送格力 279 脉冲完整双子帧指令 (100% 匹配实测格力柜机/中央空调!)
 *    以后改温度只改 temp, 改开关只改 power, 改制冷制热只改 mode, 无需再录码! */
void IR_Tx_SendGree(uint8_t power, uint8_t mode, uint8_t temp)
{
    uint8_t b[8] = {0};

    /* 温度限幅到格力合法范围 16~30℃ */
    if (temp < 16U) { temp = 16U; }
    if (temp > 30U) { temp = 30U; }

    /* 组装公共字段:
     * b[0]: bit0..2=模式, bit3=开关, bit4..5=风速(0x30 匹配实测遥控器)
     * b[1]: 目标温度 - 16
     * b[2]: 0x20 (面板灯光开) */
    b[0] = (uint8_t)(0x30U | (mode & 0x07U) | ((power != 0U) ? 0x08U : 0x00U));
    b[1] = (uint8_t)((temp - 16U) & 0x0FU);
    b[2] = 0x20U;
    b[4] = 0x00U;
    b[5] = 0x00U;

    /* 第 1 子帧 (139 脉冲): b[3]=0x50, b[6]=0x00, 校验和由 send_gree_frame 自动算出 */
    b[3] = 0x50U;
    b[6] = 0x00U;
    send_gree_frame(b);

    /* 帧间隔 40ms (实测 40124us) */
    IR_Tx_Space(40000U);

    /* 第 2 子帧 (139 脉冲): b[3]=0x70, b[6]=0xD0, 校验和同样自动算出! */
    b[3] = 0x70U;
    b[6] = 0xD0U;
    send_gree_frame(b);
}

/* 2. 发送美的 (R05D) 48 位空调指令 (连发双帧, 高位先发 MSB First) */
void IR_Tx_SendMidea(uint8_t power, uint8_t mode, uint8_t temp)
{
    /* 美的 17~30℃ 对应的 4 位格雷码查表 (下标 0=17℃, 1=18℃ ... 13=30℃) */
    static const uint8_t temp_code[14] = {
        0x0U, 0x1U, 0x3U, 0x2U, 0x6U, 0x7U, 0x5U,
        0x4U, 0xCU, 0xDU, 0x9U, 0x8U, 0xAU, 0xBU
    };
    uint8_t pkt[6];
    uint8_t rep;
    uint8_t i;

    pkt[0] = 0xB2U;                 /* 美的固定帧头字节 */
    pkt[1] = 0x4DU;                 /* 0xB2 的按位取反校验 (~0xB2 = 0x4D) */

    if (power == 0U)
    {
        /* 美的标准关机固定 4 字节 */
        pkt[2] = 0x7BU;
        pkt[3] = 0x84U;             /* ~0x7B */
        pkt[4] = 0xE0U;
        pkt[5] = 0x1FU;             /* ~0xE0 */
    }
    else
    {
        /* 温度限幅到美的合法范围 17~30℃ */
        if (temp < 17U) { temp = 17U; }
        if (temp > 30U) { temp = 30U; }

        pkt[2] = 0xBFU;             /* 自动风速 */
        pkt[3] = (uint8_t)(~pkt[2]);
        /* 高 4 位放查表温度码, bit2..3 放模式 (0=制冷, 3=制热) */
        pkt[4] = (uint8_t)((temp_code[temp - 17U] << 4) | ((mode & 0x03U) << 2));
        pkt[5] = (uint8_t)(~pkt[4]);
    }

    /* 美的协议固定连发 2 帧, 两帧间隔 5220us */
    for (rep = 0; rep < 2U; rep++)
    {
        IR_Tx_Mark(4400U);          /* 引导码: 4400us 亮 + 4400us 灭 */
        IR_Tx_Space(4400U);

        for (i = 0; i < 6U; i++)    /* 依次发送 6 字节 (48位) */
        {
            send_byte_msb(pkt[i], 540U, 540U, 1620U);
        }

        IR_Tx_Mark(540U);           /* 结束位 */

        if (rep == 0U)
        {
            IR_Tx_Space(5220U);     /* 帧间隔 */
        }
    }

    /* 发完彻底关闭载波 */
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, IR_PWM_DUTY_OFF);
}
