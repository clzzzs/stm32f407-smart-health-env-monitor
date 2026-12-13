#include "ir_tx.h"

/* TIM1 ARR=1894 (周期 1895), 33% 占空比 CCR1 = 631 */
#define IR_CARRIER_DUTY_ON   631U
#define IR_CARRIER_DUTY_OFF  0U

static void carrier_on(void)
{
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, IR_CARRIER_DUTY_ON);
}

static void carrier_off(void)
{
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, IR_CARRIER_DUTY_OFF);
}

static void send_mark(uint32_t us)
{
    carrier_on();
    IR_DelayUs(us);
}

static void send_space(uint32_t us)
{
    carrier_off();
    IR_DelayUs(us);
}

/* 按低位在前(LSB first)发送一个字节 */
static void send_byte_lsb(uint8_t data, uint8_t bits, uint16_t mark_us, uint16_t zero_us, uint16_t one_us)
{
    uint8_t i;
    for (i = 0U; i < bits; i++) {
        send_mark(mark_us);
        if ((data & (1U << i)) != 0U) {
            send_space(one_us);
        } else {
            send_space(zero_us);
        }
    }
}

/* 按高位在前(MSB first)发送一个字节（美的协议使用） */
static void send_byte_msb(uint8_t data, uint16_t mark_us, uint16_t zero_us, uint16_t one_us)
{
    int i;
    for (i = 7; i >= 0; i--) {
        send_mark(mark_us);
        if ((data & (1U << i)) != 0U) {
            send_space(one_us);
        } else {
            send_space(zero_us);
        }
    }
}

void IR_Tx_Init(void)
{
    HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1);
    carrier_off();
    HAL_TIM_Base_Start(&htim3);
}

void IR_DelayUs(uint32_t us)
{
    while (us > 50000U) {
        __HAL_TIM_SET_COUNTER(&htim3, 0U);
        while (__HAL_TIM_GET_COUNTER(&htim3) < 50000U) {
        }
        us -= 50000U;
    }
    if (us > 0U) {
        __HAL_TIM_SET_COUNTER(&htim3, 0U);
        while (__HAL_TIM_GET_COUNTER(&htim3) < us) {
        }
    }
}

/**
  * @brief  1:1 回放 W25Q64 槽位中录制的原始红外脉宽数组（偶数索引载波开，奇数索引载波关）。
  */
void IR_Tx_SendRaw(const uint16_t pulses[], uint16_t count)
{
    uint16_t i;

    for (i = 0U; i < count; i++) {
        if ((i % 2U) == 0U) {
            carrier_on();
        } else {
            carrier_off();
        }
        IR_DelayUs(pulses[i]);
    }
    carrier_off();
}

/**
  * @brief  发送标准 32 位 NEC 红外指令（可用于对准自己板上的 VS1838B 做自发自收闭环验证）。
  */
void IR_Tx_SendNEC(uint8_t addr, uint8_t cmd)
{
    send_mark(9000U);
    send_space(4500U);

    send_byte_lsb(addr, 8U, 560U, 560U, 1690U);
    send_byte_lsb((uint8_t)(~addr), 8U, 560U, 560U, 1690U);
    send_byte_lsb(cmd, 8U, 560U, 560U, 1690U);
    send_byte_lsb((uint8_t)(~cmd), 8U, 560U, 560U, 1690U);

    send_mark(560U);
    carrier_off();
}

/**
  * @brief  发送标准格力 (YAN1F1/YB0F2) 67 位空调红外指令。
  *         帧格式: 9000/4500 引导码 + 35位前半帧 + 620/20000 连接码 + 32位后半帧 + 620 结束位
  */
void IR_Tx_SendGree(uint8_t power, uint8_t mode, uint8_t temp)
{
    uint8_t b[8] = {0};
    uint8_t chk;

    if (temp < 16U) {
        temp = 16U;
    }
    if (temp > 30U) {
        temp = 30U;
    }

    /* Byte0: 模式(bit0..2) + 开关(bit3) + 自动风速(bit4..5=0) */
    b[0] = (uint8_t)((mode & 0x07U) | (power ? 0x08U : 0x00U));
    /* Byte1: 设定温度 = temp - 16 */
    b[1] = (uint8_t)((temp - 16U) & 0x0FU);
    /* Byte2: 灯光开(bit5=1) */
    b[2] = 0x20U;
    /* Byte3: 固定标志 0x50 */
    b[3] = 0x50U;
    /* Byte4..6 默认 0x00 */
    b[4] = 0x00U;
    b[5] = 0x00U;
    b[6] = 0x00U;

    /* 格力 4 位校验和计算公式 */
    chk = (uint8_t)(((b[0] & 0x0FU) + (b[1] & 0x0FU) + (b[2] & 0x0FU) + (b[3] & 0x0FU) +
                     (b[4] >> 4) + (b[5] >> 4) + (b[6] >> 4) + 10U) & 0x0FU);
    b[7] = (uint8_t)(chk << 4);

    /* 1. 引导码 */
    send_mark(9000U);
    send_space(4500U);

    /* 2. 前 35 位 (b0..b3 共 32 位 + 固定 3 位 0,1,0) */
    send_byte_lsb(b[0], 8U, 620U, 580U, 1640U);
    send_byte_lsb(b[1], 8U, 620U, 580U, 1640U);
    send_byte_lsb(b[2], 8U, 620U, 580U, 1640U);
    send_byte_lsb(b[3], 8U, 620U, 580U, 1640U);
    send_byte_lsb(0x02U, 3U, 620U, 580U, 1640U);

    /* 3. 连接码 (620us 载波 + 20ms 空闲) */
    send_mark(620U);
    send_space(20000U);

    /* 4. 后 32 位 (b4..b7) + 结束码 */
    send_byte_lsb(b[4], 8U, 620U, 580U, 1640U);
    send_byte_lsb(b[5], 8U, 620U, 580U, 1640U);
    send_byte_lsb(b[6], 8U, 620U, 580U, 1640U);
    send_byte_lsb(b[7], 8U, 620U, 580U, 1640U);

    send_mark(620U);
    carrier_off();
}

/**
  * @brief  发送标准美的 (R05D) 48 位空调红外指令（连发两帧）。
  */
void IR_Tx_SendMidea(uint8_t power, uint8_t mode, uint8_t temp)
{
    /* 美的 17~30℃ 温度编码查表 */
    static const uint8_t temp_code[14] = {
        0x0U, 0x1U, 0x3U, 0x2U, 0x6U, 0x7U, 0x5U,
        0x4U, 0xCU, 0xDU, 0x9U, 0x8U, 0xAU, 0xBU
    };
    uint8_t pkt[6];
    uint8_t rep;
    uint8_t i;

    pkt[0] = 0xB2U;
    pkt[1] = 0x4DU;

    if (!power) {
        /* 标准关机固定帧 */
        pkt[2] = 0x7BU;
        pkt[3] = 0x84U;
        pkt[4] = 0xE0U;
        pkt[5] = 0x1FU;
    } else {
        uint8_t t_idx;
        if (temp < 17U) {
            temp = 17U;
        }
        if (temp > 30U) {
            temp = 30U;
        }
        t_idx = (uint8_t)(temp - 17U);

        pkt[2] = 0xBFU; /* 自动风速 */
        pkt[3] = (uint8_t)(~pkt[2]);
        pkt[4] = (uint8_t)((temp_code[t_idx] << 4) | ((mode & 0x03U) << 2));
        pkt[5] = (uint8_t)(~pkt[4]);
    }

    for (rep = 0U; rep < 2U; rep++) {
        send_mark(4400U);
        send_space(4400U);
        for (i = 0U; i < 6U; i++) {
            send_byte_msb(pkt[i], 540U, 540U, 1620U);
        }
        send_mark(540U);
        if (rep == 0U) {
            send_space(5220U);
        }
    }
    carrier_off();
}
