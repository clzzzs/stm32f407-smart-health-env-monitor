#include "buzzer_led.h"
#include "tim.h"    /* 引入 CubeMX 生成的 TIM4 句柄 (F407 底板 4kHz 贴片无源压电蜂鸣器 PB8=TIM4_CH3) */

/* =====================================================================
 * 模块内部状态变量 (static 仅本文件可见)
 * ===================================================================== */
static uint8_t  s_alarm_level = ALARM_NONE; /* 当前报警等级 (0/1/2) */
static uint8_t  s_alarm_phase = 0U;         /* 当前报警节拍进行到第几步 */
static uint32_t s_alarm_tick  = 0U;         /* 上一次切换报警灯/蜂鸣器的时间戳 (ms) */

static uint8_t  s_learn_mode  = 0U;         /* 1=正在等待红外学习, 0=正常运行 */
static uint32_t s_heart_tick  = 0U;         /* 上一次翻转板载蓝灯的时间戳 (ms) */

/* ---------------------------------------------------------------------
 * 底层驱动封装
 * --------------------------------------------------------------------- */

/* 变频驱动贴片无源 4kHz 压电蜂鸣器 (TIM4_CH3 / PB8, 定时器计数频率 1MHz)
 * 参数 freq_hz: 0 = 静音; >0 = 输出对应频率 50% 占空比方波 */
static void buzzer_tone(uint16_t freq_hz)
{
    if (freq_hz == 0U)
    {
        __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_3, 0U);
    }
    else
    {
        uint16_t arr = (uint16_t)((1000000UL / freq_hz) - 1UL);
        __HAL_TIM_SET_AUTORELOAD(&htim4, arr);
        __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_3, (uint16_t)(arr / 2U));
    }
}

/* 控制黄灯 (PB9: 高电平点亮, 低电平熄灭) */
static void yellow_led_set(uint8_t on)
{
    HAL_GPIO_WritePin(ALARM_YELLOW_GPIO_Port, ALARM_YELLOW_Pin,
                      (on == 1U) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* 控制红灯 (PB15: 高电平点亮, 低电平熄灭) */
static void red_led_set(uint8_t on)
{
    HAL_GPIO_WritePin(ALARM_RED_GPIO_Port, ALARM_RED_Pin,
                      (on == 1U) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* ---------------------------------------------------------------------
 * 对外接口函数
 * --------------------------------------------------------------------- */

/* 1. 初始化: 启动 TIM4_CH3 PWM, 上电全部关闭并记录初始时间戳 */
void BuzzerLed_Init(void)
{
    s_alarm_level = ALARM_NONE;
    s_alarm_phase = 0U;
    s_learn_mode  = 0U;

    HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_3);
    buzzer_tone(0U);
    yellow_led_set(0U);
    red_led_set(0U);
    HAL_GPIO_WritePin(RUN_LED_GPIO_Port, RUN_LED_Pin, GPIO_PIN_SET); /* 蓝灯低电平亮, 先熄灭 */

    s_alarm_tick = HAL_GetTick();
    s_heart_tick = HAL_GetTick();
}

/* 2. 切换报警等级: 切换瞬间立刻响应第 0 拍 */
void BuzzerLed_SetAlarm(uint8_t level)
{
    if (level == s_alarm_level)
    {
        return;
    }

    s_alarm_level = level;
    s_alarm_phase = 0U;
    s_alarm_tick  = HAL_GetTick();

    if (level == ALARM_NONE)
    {
        buzzer_tone(0U);
        yellow_led_set(0U);
        red_led_set(0U);
    }
    else if (level == ALARM_WARN)
    {
        /* 1 级预警第 0 拍: 灭红灯, 亮黄灯 + 3800Hz 清晰单响 (接近 4kHz 压电谐振点) */
        red_led_set(0U);
        yellow_led_set(1U);
        buzzer_tone(3800U);
    }
    else
    {
        /* 2 级危急第 0 拍: 灭黄灯, 亮红灯 + 3200Hz 急促警报 */
        yellow_led_set(0U);
        red_led_set(1U);
        buzzer_tone(3200U);
    }
}

/* 3. 设置红外学习提示状态 */
void BuzzerLed_SetLearnMode(uint8_t on)
{
    s_learn_mode = (on != 0U) ? 1U : 0U;
}

/* 4. 短响 60ms 4kHz 压电谐振点确认音 (清脆响亮, 非阻塞定时关闭) */
static uint32_t beep_until;   /* 按键提示音截止时间戳（ms，0 表示当前无单次提示音） */
void BuzzerLed_BeepOnce(void)
{
    if(s_alarm_level==0){ buzzer_tone(4000U); beep_until=HAL_GetTick()+60U; }
}

/* 5. 非阻塞状态机刷新函数 (在 control_task 10ms 周期中调用) */
void BuzzerLed_Tick(void)
{
    uint32_t now = HAL_GetTick();
    /* 采用有符号差值比较处理 32 位 HAL_GetTick() 回绕，到点静音提示音 */
    if(beep_until && (int32_t)(now-beep_until)>=0){beep_until=0; if(!s_alarm_level)buzzer_tone(0);}

    /* -------- 任务 A: 分级声光报警节拍机 -------- */
    if (s_alarm_level == ALARM_WARN)
    {
        /* 1 级预警 (2 拍循环, 总周期 1500ms):
         *   phase=0: 亮黄灯 + 3800Hz 单响 120ms (与危急双响区分节奏, 音量清晰有力)
         *   phase=1: 灭黄灯 + 静音 1380ms */
        uint32_t wait_ms = (s_alarm_phase == 0U) ? 120U : 1380U;

        if ((now - s_alarm_tick) >= wait_ms)
        {
            s_alarm_tick = now;

            if (s_alarm_phase == 0U)
            {
                s_alarm_phase = 1U;
                yellow_led_set(0U);
                buzzer_tone(0U);
            }
            else
            {
                s_alarm_phase = 0U;
                yellow_led_set(1U);
                buzzer_tone(3800U);
            }
        }
    }
    else if (s_alarm_level == ALARM_CRIT)
    {
        /* 2 级危急 (4 拍循环, 医院监护仪双音急促警报):
         *   phase=0: 亮红灯 + 3200Hz (90ms)
         *   phase=1: 灭红灯 + 静音   (90ms)
         *   phase=2: 亮红灯 + 4000Hz (90ms)
         *   phase=3: 灭红灯 + 静音   (360ms) */
        uint32_t wait_ms = (s_alarm_phase == 3U) ? 360U : 90U;

        if ((now - s_alarm_tick) >= wait_ms)
        {
            s_alarm_tick  = now;
            s_alarm_phase = (uint8_t)((s_alarm_phase + 1U) % 4U);

            if (s_alarm_phase == 0U)
            {
                red_led_set(1U);
                buzzer_tone(3200U);
            }
            else if (s_alarm_phase == 2U)
            {
                red_led_set(1U);
                buzzer_tone(4000U);
            }
            else
            {
                red_led_set(0U);
                buzzer_tone(0U);
            }
        }
    }

    /* -------- 任务 B: 板载蓝灯 PC13 系统心跳 -------- */
    uint32_t heart_period = (s_learn_mode == 1U) ? 120U : 500U;
    if ((now - s_heart_tick) >= heart_period)
    {
        s_heart_tick = now;
        HAL_GPIO_TogglePin(RUN_LED_GPIO_Port, RUN_LED_Pin);
    }
}
