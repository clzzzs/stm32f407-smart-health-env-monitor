#ifndef __IR_TX_H
#define __IR_TX_H

#include "app_types.h"
#include "tim.h"

/* 格力空调模式定义 */
#define GREE_MODE_AUTO      0U
#define GREE_MODE_COOL      1U
#define GREE_MODE_DRY       2U
#define GREE_MODE_FAN       3U
#define GREE_MODE_HEAT      4U

/* 美的空调模式定义 */
#define MIDEA_MODE_COOL     0U
#define MIDEA_MODE_DRY      1U
#define MIDEA_MODE_AUTO     2U
#define MIDEA_MODE_HEAT     3U

void IR_Tx_Init(void);
void IR_DelayUs(uint32_t us);
void IR_Tx_SendRaw(const uint16_t pulses[], uint16_t count);
void IR_Tx_SendNEC(uint8_t addr, uint8_t cmd);
void IR_Tx_SendGree(uint8_t power, uint8_t mode, uint8_t temp);
void IR_Tx_SendMidea(uint8_t power, uint8_t mode, uint8_t temp);

#endif /* __IR_TX_H */
