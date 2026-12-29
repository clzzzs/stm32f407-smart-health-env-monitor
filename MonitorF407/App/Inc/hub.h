#pragma once
#include "app.h"
#include "control.h"
typedef struct {
    uint32_t ms, flags, finger, hr, o2, temp10, rh10, lux, quality_hr, samples;
    uint32_t oled, jedec, flash, logs, backlog, scene, alarm, target10, ir_tx, learned;
    uint32_t at, wifi, tcp, mqtt, sent, acknowledged, reply, accepted, stage, reconnects;
    uint32_t rx_bytes, join_error, connack, suback, heap_min, stack_control, stack_cloud, stack_store, stack_display, raw_ir;
    uint32_t raw_red, serial_errors, time_cmd, store_error, uart_rx, last_id, data_reply_id, ir_auto, minutes, rtc;
} LiveDiag;
extern volatile LiveDiag live_diag;
extern QueueHandle_t net_out,net_ack;
extern volatile int vofa_on;
void Console_Line(const char *s);
void Hub_Init(void);
void Hub_Event(void);
int Hub_AutoEnabled(void);
int Hub_AlarmOverride(void);
void Hub_ApplySim(PulseSnapshot *p,EnvSnapshot *e);
void Hub_Command(const char *s);
void Panel_Clear(void);
void Panel_Line(uint8_t line,const char *s);
void Task_Cloud(void *arg);
