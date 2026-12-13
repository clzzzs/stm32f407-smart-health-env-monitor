#ifndef __IR_RX_H
#define __IR_RX_H

#include "app_types.h"
#include "tim.h"

void IR_Rx_Start(void);
bool IR_Rx_IsReady(void);
uint16_t IR_Rx_Fetch(uint16_t out_buf[], uint16_t max_len);
bool IR_TryDecodeNEC(const uint16_t pulses[], uint16_t count, uint8_t *addr, uint8_t *cmd);

#endif /* __IR_RX_H */
