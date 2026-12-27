#pragma once
#include <stdint.h>
#define KEY_MENU_GPIO_Port 2
#define KEY_PLUS_GPIO_Port 2
#define KEY_MINUS_GPIO_Port 2
#define KEY_OK_GPIO_Port 4
#define KEY_MENU_Pin (1u<<12)
#define KEY_PLUS_Pin (1u<<13)
#define KEY_MINUS_Pin (1u<<14)
#define KEY_OK_Pin (1u<<8)
#define GPIO_PIN_RESET 0
int HAL_GPIO_ReadPin(unsigned port,unsigned pin);
uint32_t HAL_GetTick(void);

