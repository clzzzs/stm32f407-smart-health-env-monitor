#ifndef __MY_MAIN_H
#define __MY_MAIN_H

#include "main.h"
#include "gpio.h"
#include "spi.h"
#include "i2c.h"
#include "tim.h"
#include "usart.h"
#include "app_types.h"
#include "w25q64.h"
#include "storage.h"
#include "buzzer_led.h"
#include "bh1750.h"
#include "ir_rx.h"
#include "ir_tx.h"
#include "control.h"

void setup(void);
void loop(void);

#endif /* __MY_MAIN_H */
