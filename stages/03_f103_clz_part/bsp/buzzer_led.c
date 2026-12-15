#include "buzzer_led.h"

/* =====================================================================
 * 模块内部状态变量 (static 仅本文件可见)
 * ===================================================================== */
static uint8_t  s_alarm_level = ALARM_NONE; /* 当前报警等级 (0/1/2) */
static uint8_t  s_alarm_phase = 0U;         /* 当前报警节拍进行到第几步 */
static uint32_t s_alarm_tick  = 0U;         /* 上一次切换报警灯/蜂鸣器的时间戳 (ms) */

static uint8_t  s_learn_mode  = 0U;         /* 1=正在等待红外学习, 0=正常运行 */
static uint32_t s_heart_tick  = 0U;         /* 上一次翻转板载蓝灯的时间戳 (ms) */

/* ---------------------------------------------------------------------
 * 底层引脚封装 (把"高电平亮还是低电平亮"藏在最底层, 上层逻辑全用 1=开 / 0=关)
 * --------------------------------------------------------------------- */

/* 控制有源蜂鸣器 (PB8: 低电平触发发声, 高电平静音) */
static void buzzer_set(uint8_t on)
{
    if (on == 1U)
        HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_RESET); /* 拉低发声 */
    else
        HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_SET);   /* 拉高静音 */
}

/* 控制黄灯 (PB9: 高电平点亮, 低电平熄灭) */
static void yellow_led_set(uint8_t on)
{
    HAL_GPIO_WritePin(LED_YELLOW_GPIO_Port, LED_YELLOW_Pin,(on == 1U) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* 控制红灯 (PB15: 高电平点亮, 低电平熄灭) */
static void red_led_set(uint8_t on)
{
    HAL_GPIO_WritePin(LED_RED_GPIO_Port, LED_RED_Pin,(on == 1U) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* ---------------------------------------------------------------------
 * 对外接口函数
 * --------------------------------------------------------------------- */

/* 1. 初始化: 上电全部关闭, 并记下当前毫秒时间戳 */
void BuzzerLed_Init(void)
{
    s_alarm_level = ALARM_NONE;
    s_alarm_phase = 0U;
    s_learn_mode  = 0U;

    buzzer_set(0U);
    yellow_led_set(0U);
    red_led_set(0U);
    HAL_GPIO_WritePin(LED_BLUE_GPIO_Port, LED_BLUE_Pin, GPIO_PIN_SET); /* 蓝灯低电平亮, 先熄灭 */

    s_alarm_tick = HAL_GetTick();
    s_heart_tick = HAL_GetTick();
}

/* 2. 切换报警等级: 切换瞬间立刻响应第 0 拍, 不让用户干等 */
void BuzzerLed_SetAlarm(uint8_t level)
{
    /* 如果等级没变, 就不重置节拍, 防止主循环反复调用把节奏打乱 */
    if (level == s_alarm_level)
    {
        return;
    }

    s_alarm_level = level;
    s_alarm_phase = 0U;
    s_alarm_tick  = HAL_GetTick();

    if (level == ALARM_NONE)
    {
        /* 立刻关闭全部报警灯和声音 */
        buzzer_set(0U);
        yellow_led_set(0U);
        red_led_set(0U);
    }
    else if (level == ALARM_WARN)
    {
        /* 1 级预警第 0 拍: 灭红灯, 亮黄灯 + 响一声 */
        red_led_set(0U);
        yellow_led_set(1U);
        buzzer_set(1U);
    }
    else
    {
        /* 2 级危急第 0 拍: 灭黄灯, 亮红灯 + 响一声 */
        yellow_led_set(0U);
        red_led_set(1U);
        buzzer_set(1U);
    }
}

/* 3. 设置红外学习提示状态 */
void BuzzerLed_SetLearnMode(uint8_t on)
{
    s_learn_mode = (on != 0U) ? 1U : 0U;
}

/* 4. 短响 60ms 确认音 (如录码成功、配置保存成功时调用) */
void BuzzerLed_BeepOnce(void)
{
    buzzer_set(1U);
    HAL_Delay(60);
    buzzer_set(0U);
}

/* 5. 非阻塞状态机刷新函数 (在 loop() 中每次循环都调一次, 耗时不足 1 微秒!) */
void BuzzerLed_Tick(void)
{
    /* 取出系统开机以来经过的毫秒数 (由硬件 SysTick 中断每 1ms 自动加 1) */
    uint32_t now = HAL_GetTick();

    /* -------- 任务 A: 分级声光报警节拍机 -------- */
    if (s_alarm_level == ALARM_WARN)
    {
        /* 1 级预警 (2 拍循环, 总周期 1500ms):
         *   phase=0: 亮黄灯 + 响 120ms
         *   phase=1: 灭黄灯 + 停 1380ms */
        uint32_t wait_ms = (s_alarm_phase == 0U) ? 120U : 1380U;

        /* 无符号减法 (now - s_alarm_tick) 即使 49.7 天溢出回绕也依然精准成立! */
        if ((now - s_alarm_tick) >= wait_ms)
        {
            s_alarm_tick = now;     /* 更新时间锚点 */

            if (s_alarm_phase == 0U)
            {
                s_alarm_phase = 1U;
                yellow_led_set(0U);
                buzzer_set(0U);
            }
            else
            {
                s_alarm_phase = 0U;
                yellow_led_set(1U);
                buzzer_set(1U);
            }
        }
    }
    else if (s_alarm_level == ALARM_CRIT)
    {
        /* 2 级危急 (4 拍循环, 模拟医院监护仪"滴滴—停"急促警报):
         *   phase=0: 亮红灯 + 第1声响 (90ms)
         *   phase=1: 灭红灯 + 短停    (90ms)
         *   phase=2: 亮红灯 + 第2声响 (90ms)
         *   phase=3: 灭红灯 + 长停    (360ms) */
        uint32_t wait_ms = (s_alarm_phase == 3U) ? 360U : 90U;

        if ((now - s_alarm_tick) >= wait_ms)
        {
            s_alarm_tick  = now;
            s_alarm_phase = (uint8_t)((s_alarm_phase + 1U) % 4U); /* 0->1->2->3->0 循环 */

            if (s_alarm_phase == 0U || s_alarm_phase == 2U)
            {
                red_led_set(1U);
                buzzer_set(1U);
            }
            else
            {
                red_led_set(0U);
                buzzer_set(0U);
            }
        }
    }

    /* -------- 任务 B: 板载蓝灯 PC13 系统心跳 -------- */
    /* 正常模式 500ms 翻转一次(1Hz 慢闪); 红外学习模式 120ms 翻转一次(快闪提示) */
    uint32_t heart_period = (s_learn_mode == 1U) ? 120U : 500U;
    if ((now - s_heart_tick) >= heart_period)
    {
        s_heart_tick = now;
        HAL_GPIO_TogglePin(LED_BLUE_GPIO_Port, LED_BLUE_Pin);
    }
}
