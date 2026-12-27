#ifndef __BUZZER_LED_H
#define __BUZZER_LED_H

#include "main.h"

/* =====================================================================
 * 报警等级宏定义 (与后续 control.c 闭环大脑、storage.c 日志字段完全一致)
 * ===================================================================== */
#define ALARM_NONE      0U      /* 0 级: 正常无报警 (红/黄灯全灭, 蜂鸣器静音) */
#define ALARM_WARN      1U      /* 1 级: 环境预警 (黄灯慢闪 + 缓节奏单响提示) */
#define ALARM_CRIT      2U      /* 2 级: 体征危急 (红灯快闪 + 急促"滴滴-停"双短响) */

/* 初始化声光报警模块: 关闭红黄灯与蜂鸣器, 记录初始时间戳 */
void BuzzerLed_Init(void);

/* 设置当前报警等级 (传入 ALARM_NONE / ALARM_WARN / ALARM_CRIT) */
void BuzzerLed_SetAlarm(uint8_t level);

/* 设置是否处于"红外自学习等待态" (1=蓝灯快速闪烁提示等待按遥控器, 0=恢复正常慢闪) */
void BuzzerLed_SetLearnMode(uint8_t on);

/* 发出一声 60ms 极短提示音 (用于按键/录码成功反馈) */
void BuzzerLed_BeepOnce(void);

/* 非阻塞节拍刷新函数: 必须在 loop() 里高频调用, 绝不使用 HAL_Delay 卡死 CPU */
void BuzzerLed_Tick(void);

#endif
