/**
 * @file    key.c
 * @brief   四独立按键非阻塞状态机驱动（SW1=MENU, SW2=PLUS, SW3=MINUS, SW4=OK）
 *          基于 HAL_GetTick() 真实毫秒时间戳：10 ms 周期采样、20 ms 消抖确认、
 *          800 ms 触发长按事件，并通过 long_fired 标志杜绝长按松手后误触发短按。
 */
#include "key.h"

/* 全局按键状态数组 (下标 1~4 分别对应 KEY1~KEY4) */
Key_t g_keys[5];

/* 上次执行扫描的时间戳 (ms) */
static uint32_t s_scan_tick = 0U;

/* ---------------------------------------------------------------------
 * 内部函数: 读取当前哪个按键处于低电平按下状态
 * 注: 对应 CubeMX 生成的 KEY_MENU_GPIO_Port/Pin ~ KEY_OK_GPIO_Port/Pin 宏
 * --------------------------------------------------------------------- */
static uint8_t key_read_raw(void)
{
    if (HAL_GPIO_ReadPin(KEY_MENU_GPIO_Port, KEY_MENU_Pin) == GPIO_PIN_RESET)      { return KEY_MENU;  }
    else if (HAL_GPIO_ReadPin(KEY_PLUS_GPIO_Port, KEY_PLUS_Pin) == GPIO_PIN_RESET) { return KEY_PLUS;  }
    else if (HAL_GPIO_ReadPin(KEY_MINUS_GPIO_Port, KEY_MINUS_Pin) == GPIO_PIN_RESET) { return KEY_MINUS; }
    else if (HAL_GPIO_ReadPin(KEY_OK_GPIO_Port, KEY_OK_Pin) == GPIO_PIN_RESET) { return KEY_OK;    }
    return KEY_NONE;
}

/* =====================================================================
 * 对外接口实现
 * ===================================================================== */

void Key_Init(void)
{
    uint8_t i;

    for (i = 0U; i < 5U; i++)
    {
        g_keys[i].down       = 0U;
        g_keys[i].press      = 0U;
        g_keys[i].press_tick = 0U;
        g_keys[i].short_flag = 0U;
        g_keys[i].long_flag  = 0U;
        g_keys[i].long_fired = 0U;
    }
    s_scan_tick = HAL_GetTick();
}

/* 基于真实毫秒时间戳的 10ms 非阻塞按键状态机:
 *   1) 首次检测到低电平时记录 press_tick = HAL_GetTick()
 *   2) 持续低电平 >= 20ms  -> 确认 press = 1 (消抖)
 *   3) 持续低电平 >= 800ms -> 按住瞬间立即置 long_flag = 1 且 long_fired = 1
 *                             (即使 I2C/Flash 等操作偶发耗时, 时间依然精准!)
 *   4) 松手时若 press == 1 且 !long_fired -> 置 short_flag = 1
 *   5) 松手清空 down / press / long_fired, 准备下一次按压 */
void Key_Tick(void)
{
    uint32_t now = HAL_GetTick();
    uint32_t held_ms;
    uint8_t  key_sta;
    uint8_t  i;

    /* 每 10ms 才执行一次采样, 绝不占用多余 CPU 时间 */
    if ((now - s_scan_tick) < KEY_SCAN_PERIOD_MS)
    {
        return;
    }
    s_scan_tick = now;

    key_sta = key_read_raw();
    if (key_sta != KEY_NONE)
    {
        /* 若某键正在被按住, 其余键自动复位防切键串扰 */
        for (i = 1U; i <= KEY_COUNT; i++)
        {
            if (i != key_sta)
            {
                g_keys[i].down       = 0U;
                g_keys[i].press      = 0U;
                g_keys[i].long_fired = 0U;
            }
        }

        if (g_keys[key_sta].down == 0U)
        {
            g_keys[key_sta].down       = 1U;
            g_keys[key_sta].press_tick = now;
        }

        held_ms = now - g_keys[key_sta].press_tick;

        if (held_ms >= KEY_DEBOUNCE_MS)
        {
            g_keys[key_sta].press = 1U;
        }
        if ((held_ms >= KEY_LONG_MS) && (g_keys[key_sta].long_fired == 0U))
        {
            g_keys[key_sta].long_flag  = 1U;
            g_keys[key_sta].long_fired = 1U;
        }
    }
    else
    {
        /* 全部松手: 未触发过长按但已完成消抖的按键, 在松手瞬间上报一次短按 */
        for (i = 1U; i <= KEY_COUNT; i++)
        {
            if ((g_keys[i].press == 1U) && (g_keys[i].long_fired == 0U))
            {
                g_keys[i].short_flag = 1U;
            }
            g_keys[i].down       = 0U;
            g_keys[i].press      = 0U;
            g_keys[i].long_fired = 0U;
        }
    }
}

uint8_t Key_GetShort(uint8_t id)
{
    if (id >= 1U && id <= KEY_COUNT)
    {
        if (g_keys[id].short_flag == 1U)
        {
            g_keys[id].short_flag = 0U;     /* 读取后自动清零, 防重复触发 */
            return 1U;
        }
    }
    return 0U;
}

uint8_t Key_GetLong(uint8_t id)
{
    if (id >= 1U && id <= KEY_COUNT)
    {
        if (g_keys[id].long_flag == 1U)
        {
            g_keys[id].long_flag = 0U;      /* 读取后自动清零, 防重复触发 */
            return 1U;
        }
    }
    return 0U;
}
