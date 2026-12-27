#ifndef __KEY_H
#define __KEY_H

#include "main.h"

/* =====================================================================
 * 4 个独立按键编号 (低电平有效, 内部已开上拉, 与 PCB 丝印一一对应)
 *   - KEY1 / PB12 : SW1 MENU  (切换页面)
 *   - KEY2 / PB13 : SW2 PLUS  (短按+ / 长按进入红外学习)
 *   - KEY3 / PB14 : SW3 MINUS (短按-)
 *   - KEY4 / PD8  : SW4 OK    (短按确认或切模式 / 长按返回主页并恢复自动)
 * ===================================================================== */
#define KEY_NONE            0U
#define KEY_MENU            1U      /* KEY1: PB12 */
#define KEY_PLUS            2U      /* KEY2: PB13 */
#define KEY_MINUS           3U      /* KEY3: PB14 */
#define KEY_OK              4U      /* KEY4: PD8  */
#define KEY_COUNT           4U

/* 扫描与判定节拍参数 (全部基于 HAL_GetTick() 真实毫秒计时, 即使主循环偶发耗时也不漂移!) */
#define KEY_SCAN_PERIOD_MS  10U     /* 每 10ms 采样一次按键引脚 */
#define KEY_DEBOUNCE_MS     20U     /* 持续低电平 >= 20ms 确认为有效按下 */
#define KEY_LONG_MS         800U    /* 持续低电平 >= 800ms (0.8s) 触发一次长按事件 */

/* 单个按键的状态结构体 (真实时间戳计时, 并带 long_fired 防松手误触短按) */
typedef struct
{
    uint8_t  down;          /* 当前是否处于低电平按压态 (1=已检测到按下) */
    uint8_t  press;         /* 消抖(>=20ms)后确认有效按下 (1=已确认) */
    uint32_t press_tick;    /* 首次检测到按下的 HAL_GetTick() 时间戳 (ms) */
    uint8_t  short_flag;    /* 短按事件锁存标志 (1=待处理, 读取后自动清零) */
    uint8_t  long_flag;     /* 长按事件锁存标志 (1=待处理, 读取后自动清零) */
    uint8_t  long_fired;    /* 本次按压是否已触发过长按 (防止松手再触发短按!) */
} Key_t;

/* 全局按键状态数组 (下标 1~4 对应 KEY_MENU~KEY_OK, 下标 0 不用) */
extern Key_t g_keys[5];

/* 初始化按键状态与节拍锚点 */
void Key_Init(void);

/* 非阻塞 10ms 扫描函数: 在 loop() 中高频调用即可 */
void Key_Tick(void);

/* 读取并自动清零短按/长按事件 (返回 1=有事件, 0=无事件) */
uint8_t Key_GetShort(uint8_t id);
uint8_t Key_GetLong(uint8_t id);

#endif
