#ifndef __IR_RX_H
#define __IR_RX_H

#include "main.h"
#include "storage.h"    /* 引入 IR_MAX_PULSES (400) */

/* =====================================================================
 * 红外接收抗干扰与补偿参数 (来自实测排坑经验)
 * ===================================================================== */
#define IR_RX_MIN_PULSES        20U     /* 有效遥控器帧至少 20 个跳变, 过滤零星噪声 */
#define IR_RX_MIN_HDR_US        1500U   /* 引导码至少 >= 1500us, 彻底滤掉顶灯 480us 频闪! */
#define IR_RX_STRETCH_COMP_US   200U    /* 红外接收头近距脉宽展宽补偿值 (Mark-200, Space+200) */

/* 初始化 TIM2_CH1 输入捕获与 50ms 帧结束超时中断 */
void IR_Rx_Init(void);

/* 暂停/恢复红外接收 (发射红外码前先暂停, 防止自己收自己的回声) */
void IR_Rx_Pause(void);
void IR_Rx_Restart(void);

/* 供 main.c 的 HAL_TIM_PeriodElapsedCallback 在 TIM2 溢出时调用 (避免与 TIM6 时基冲突) */
void IR_Rx_OnTim2Overflow(void);

/* 查询是否捕获到一整帧有效红外信号 (1=已收到完整一帧, 0=还没收到) */
uint8_t IR_Rx_IsReady(void);

/* 获取刚刚捕获到的脉宽个数, 并把脉宽(已自动做200us展宽补偿)拷入 out_buf */
uint16_t IR_Rx_GetFrame(uint16_t out_buf[], uint16_t max_len);

/* 调试透视工具: 如果捕获到的脉宽符合格力 67 位协议, 直接解码打印真实 8 字节 b[0..7] */
void IR_Rx_PrintGreeDecode(uint16_t pulses[], uint16_t count);

#endif
