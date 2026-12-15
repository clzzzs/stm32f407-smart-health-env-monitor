#ifndef __IR_TX_H
#define __IR_TX_H

#include "main.h"

/* =====================================================================
 * TIM1 38kHz 载波占空比宏定义 (72MHz, PSC=0, ARR=1894, 周期=1895)
 *   33% 占空比 = 1895 / 3 ≈ 631  -> 打开 38kHz 红外载波 (Mark)
 *    0% 占空比 = 0               -> 关闭载波, PA8 保持低电平 (Space)
 * ===================================================================== */
#define IR_PWM_DUTY_ON      631U
#define IR_PWM_DUTY_OFF     0U

/* =====================================================================
 * 格力 / 美的标准协议模式码定义 (来自空调红外协议规范)
 * ===================================================================== */
#define IR_GREE_MODE_COOL   1U      /* 格力制冷模式 = 二进制 001 */
#define IR_GREE_MODE_HEAT   4U      /* 格力制热模式 = 二进制 100 */

#define IR_MIDEA_MODE_COOL  0U      /* 美的制冷模式 = 二进制 00 */
#define IR_MIDEA_MODE_HEAT  3U      /* 美的制热模式 = 二进制 11 */

/* =====================================================================
 * 一、底层载波与原始脉宽回放接口 (第 7 步已验证)
 * ===================================================================== */
void IR_Tx_Init(void);
void IR_Tx_DelayUs(uint32_t us);
void IR_Tx_Mark(uint32_t us);
void IR_Tx_Space(uint32_t us);
void IR_Tx_SendRaw(uint16_t pulses[], uint16_t count);

/* =====================================================================
 * 二、格力 / 美的标准空调红外协议发码接口 (第 8 步新增)
 * ===================================================================== */

/* 发送格力 (YAN1F1) 67 位空调指令 (双帧连发, 提高命中率)
 * 参数: power (1=开机, 0=关机), mode (IR_GREE_MODE_COOL/HEAT), temp (16~30℃) */
void IR_Tx_SendGree(uint8_t power, uint8_t mode, uint8_t temp);

/* 发送美的 (R05D) 48 位空调指令 (双帧连发)
 * 参数: power (1=开机, 0=关机), mode (IR_MIDEA_MODE_COOL/HEAT), temp (17~30℃) */
void IR_Tx_SendMidea(uint8_t power, uint8_t mode, uint8_t temp);

#endif
