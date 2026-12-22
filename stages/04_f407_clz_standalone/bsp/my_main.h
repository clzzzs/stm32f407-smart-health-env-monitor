#ifndef __MY_MAIN_H
#define __MY_MAIN_H

#include "main.h"
#include "usart.h"
#include "gpio.h"
#include <stdio.h>
#include "w25q64.h"
#include <string.h>
#include "storage.h"
#include "bh1750.h"
#include "buzzer_led.h"
#include "ir_tx.h"
#include "ir_rx.h"
#include "control.h"
#include "oled.h"
#include "dht20.h"
#include "key.h"
#include "ui_oled.h"

void setup(void);
void loop(void);
void MyMain_UartRxISR(void);

#endif
