#include "ir_rx.h"
#include <string.h>

typedef enum {
    IR_RX_IDLE = 0,
    IR_RX_CAPTURING
} IrRxState_t;

static volatile IrRxState_t s_state         = IR_RX_IDLE;
static volatile bool        s_expect_rising = false;
static volatile bool        s_frame_ready   = false;
static volatile uint16_t    s_pulse_count   = 0U;
static uint16_t             s_rx_buf[IR_MAX_PULSES];

void IR_Rx_Start(void)
{
    HAL_NVIC_DisableIRQ(TIM2_IRQn);
    s_state         = IR_RX_IDLE;
    s_expect_rising = false;
    s_frame_ready   = false;
    s_pulse_count   = 0U;

    __HAL_TIM_DISABLE_IT(&htim2, TIM_IT_UPDATE);
    __HAL_TIM_SET_CAPTUREPOLARITY(&htim2, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_FALLING);
    __HAL_TIM_SET_COUNTER(&htim2, 0U);
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC1 | TIM_FLAG_UPDATE);
    HAL_NVIC_EnableIRQ(TIM2_IRQn);

    HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1);
}

bool IR_Rx_IsReady(void)
{
    return s_frame_ready;
}

uint16_t IR_Rx_Fetch(uint16_t out_buf[], uint16_t max_len)
{
    uint16_t n = 0U;

    if (!s_frame_ready) {
        return 0U;
    }

    HAL_NVIC_DisableIRQ(TIM2_IRQn);
    n = (s_pulse_count < max_len) ? s_pulse_count : max_len;
    memcpy(out_buf, s_rx_buf, n * sizeof(uint16_t));
    s_pulse_count = 0U;
    s_frame_ready = false;
    HAL_NVIC_EnableIRQ(TIM2_IRQn);

    return n;
}

bool IR_TryDecodeNEC(const uint16_t pulses[], uint16_t count, uint8_t *addr, uint8_t *cmd)
{
    uint32_t word = 0U;
    uint16_t bit;
    uint8_t b0, b2, b3;

    if (count < 66U) {
        return false;
    }
    if (pulses[0] < 7500U || pulses[0] > 10500U ||
        pulses[1] < 3500U || pulses[1] > 5500U) {
        return false;
    }

    for (bit = 0U; bit < 32U; bit++) {
        uint16_t mark  = pulses[2U + 2U * bit];
        uint16_t space = pulses[3U + 2U * bit];

        if (mark < 300U || mark > 900U) {
            return false;
        }
        if (space >= 1200U && space <= 2200U) {
            word |= (1UL << bit);
        } else if (space < 300U || space > 900U) {
            return false;
        }
    }

    b0 = (uint8_t)(word & 0xFFU);
    b2 = (uint8_t)((word >> 16) & 0xFFU);
    b3 = (uint8_t)((word >> 24) & 0xFFU);

    if ((uint8_t)(b2 ^ b3) != 0xFFU) {
        return false;
    }

    *addr = b0;
    *cmd  = b2;
    return true;
}

/* TIM2_CH1 输入捕获中断: F1 靠软件交替翻转上升/下降沿实现双边沿录制 */
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    uint16_t cap;

    if (htim->Instance != TIM2 || htim->Channel != HAL_TIM_ACTIVE_CHANNEL_1) {
        return;
    }
    if (s_frame_ready) {
        return;
    }

    cap = (uint16_t)HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1);
    __HAL_TIM_SET_COUNTER(htim, 0U);
    __HAL_TIM_CLEAR_FLAG(htim, TIM_FLAG_UPDATE);

    if (s_state == IR_RX_IDLE) {
        s_state         = IR_RX_CAPTURING;
        s_pulse_count   = 0U;
        s_expect_rising = true;
        __HAL_TIM_SET_CAPTUREPOLARITY(htim, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_RISING);
        __HAL_TIM_ENABLE_IT(htim, TIM_IT_UPDATE);
    } else {
        if (s_pulse_count < IR_MAX_PULSES) {
            s_rx_buf[s_pulse_count++] = cap;
        }
        s_expect_rising = !s_expect_rising;
        __HAL_TIM_SET_CAPTUREPOLARITY(
            htim,
            TIM_CHANNEL_1,
            s_expect_rising ? TIM_INPUTCHANNELPOLARITY_RISING : TIM_INPUTCHANNELPOLARITY_FALLING);
    }
}

/* 50ms 超时未跳变即判定一帧红外信号录制完成 */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != TIM2 || s_state != IR_RX_CAPTURING) {
        return;
    }

    __HAL_TIM_DISABLE_IT(htim, TIM_IT_UPDATE);
    s_state         = IR_RX_IDLE;
    s_expect_rising = false;
    __HAL_TIM_SET_CAPTUREPOLARITY(htim, TIM_CHANNEL_1, TIM_INPUTCHANNELPOLARITY_FALLING);

    if (s_pulse_count >= 4U) {
        s_frame_ready = true;
    } else {
        s_pulse_count = 0U;
    }
}
