#include "buzzer_led.h"

static uint8_t  s_alarm_level   = ALARM_NONE;
static uint8_t  s_learn_mode    = 0U;
static uint8_t  s_storage_err   = 0U;

static uint32_t s_alarm_tick    = 0U;
static uint8_t  s_alarm_phase   = 0U;
static uint32_t s_heart_tick    = 0U;

/* 控制蜂鸣器发声: freq_hz=0 表示静音 */
static void buzzer_drive(uint16_t freq_hz)
{
#if BUZZER_IS_ACTIVE
    if (freq_hz > 0U) {
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_RESET); /* 低电平触发发声 */
    } else {
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_SET);   /* 高电平静音 */
    }
#else
    if (freq_hz == 0U) {
        __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_3, 0U);
    } else {
        uint32_t arr = (1000000UL / freq_hz) - 1UL;
        __HAL_TIM_SET_AUTORELOAD(&htim4, (uint16_t)arr);
        __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_3, (uint16_t)(arr / 2U));
    }
#endif
}

/* 红灯 PB15: 高电平点亮 */
static void red_led_set(uint8_t on)
{
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_15, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* 黄灯 PB9: 高电平点亮 */
static void yellow_led_set(uint8_t on)
{
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void BuzzerLed_Init(void)
{
#if !BUZZER_IS_ACTIVE
    MX_TIM4_Init();
    HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_3);
#endif
    buzzer_drive(0U);
    red_led_set(0U);
    yellow_led_set(0U);
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);

    s_alarm_tick = HAL_GetTick();
    s_heart_tick = HAL_GetTick();
}

void BuzzerLed_SetAlarm(uint8_t level)
{
    s_alarm_level = level;
    s_alarm_phase = 0U;
    s_alarm_tick  = HAL_GetTick();

    if (level == ALARM_NONE) {
        buzzer_drive(0U);
        red_led_set(0U);
        yellow_led_set(0U);
    } else if (level == ALARM_ENV_WARN) {
        red_led_set(0U);
        yellow_led_set(1U);
        buzzer_drive(2000U);
    } else {
        yellow_led_set(0U);
        red_led_set(1U);
        buzzer_drive(2500U);
    }
}

void BuzzerLed_SetLearnMode(uint8_t on)
{
    s_learn_mode = on;
    s_heart_tick = HAL_GetTick();
}

void BuzzerLed_SetStorageError(uint8_t err)
{
    s_storage_err = err;
}

void BuzzerLed_BeepOnce(void)
{
    buzzer_drive(2600U);
    HAL_Delay(60U);
    buzzer_drive(0U);
}

void BuzzerLed_BlinkSuccess3x(void)
{
    uint8_t i;
    buzzer_drive(2600U);
    HAL_Delay(60U);
    buzzer_drive(0U);
    for (i = 0U; i < 3U; i++) {
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
        HAL_Delay(80U);
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
        HAL_Delay(80U);
    }
}

/* 非阻塞刷新报警节拍与蓝灯心跳，在 loop() 中周期调用 */
void BuzzerLed_TaskTick(void)
{
    uint32_t now = HAL_GetTick();

    /* 1. 分级声光报警状态机 */
    if (s_alarm_level == ALARM_ENV_WARN) {
        /* 1 级预警: 黄灯慢闪，短响 120ms 停 1380ms */
        uint32_t wait_ms = (s_alarm_phase == 0U) ? 120U : 1380U;
        if ((now - s_alarm_tick) >= wait_ms) {
            s_alarm_tick = now;
            s_alarm_phase = (s_alarm_phase == 0U) ? 1U : 0U;
            if (s_alarm_phase == 0U) {
                yellow_led_set(1U);
                buzzer_drive(2000U);
            } else {
                yellow_led_set(0U);
                buzzer_drive(0U);
            }
        }
    } else if (s_alarm_level == ALARM_VITALS_CRIT) {
        /* 2 级危急: 红灯快闪 + 急促双音(滴滴—停) */
        uint32_t wait_ms = (s_alarm_phase == 3U) ? 360U : 90U;
        if ((now - s_alarm_tick) >= wait_ms) {
            s_alarm_tick = now;
            s_alarm_phase = (uint8_t)((s_alarm_phase + 1U) % 4U);
            if (s_alarm_phase == 0U) {
                red_led_set(1U);
                buzzer_drive(2500U);
            } else if (s_alarm_phase == 1U) {
                red_led_set(0U);
                buzzer_drive(0U);
            } else if (s_alarm_phase == 2U) {
                red_led_set(1U);
                buzzer_drive(3800U);
            } else {
                red_led_set(0U);
                buzzer_drive(0U);
            }
        }
    }

    /* 2. 板载蓝灯 PC13 心跳指示 */
    if (s_storage_err) {
        if ((now - s_heart_tick) >= 100U) {
            s_heart_tick = now;
            HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
        }
    } else if (s_learn_mode) {
        if ((now - s_heart_tick) >= 120U) {
            s_heart_tick = now;
            HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
        }
    } else {
        if ((now - s_heart_tick) >= 500U) {
            s_heart_tick = now;
            HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
        }
    }
}
