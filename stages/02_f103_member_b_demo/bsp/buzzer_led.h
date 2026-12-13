#ifndef __BUZZER_LED_H
#define __BUZZER_LED_H

#include "main.h"
#include "tim.h"

/* 1 = 有源低电平触发蜂鸣器模块 (PB8 GPIO); 0 = 无源蜂鸣器 (TIM4_CH3 PWM 变调) */
#define BUZZER_IS_ACTIVE    1

#define ALARM_NONE          0U
#define ALARM_ENV_WARN      1U
#define ALARM_VITALS_CRIT   2U

void BuzzerLed_Init(void);
void BuzzerLed_SetAlarm(uint8_t level);
void BuzzerLed_SetLearnMode(uint8_t on);
void BuzzerLed_SetStorageError(uint8_t err);
void BuzzerLed_BeepOnce(void);
void BuzzerLed_BlinkSuccess3x(void);
void BuzzerLed_TaskTick(void);

#endif /* __BUZZER_LED_H */
