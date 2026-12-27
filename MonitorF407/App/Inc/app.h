#ifndef MONITOR_APP_H
#define MONITOR_APP_H
#include "app_types.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
extern SemaphoreHandle_t Sem_MaxInt, Mutex_I2C2, Mutex_SysData, Mutex_SPI1;
extern QueueHandle_t Queue_Vitals;
typedef struct {
    uint32_t max_faults, fifo_gaps, dht_crc, dht_faults, lux_faults;
    uint32_t frames_dropped, uart_errors, exti_count, poll_wakes, samples;
    uint8_t last_max_error, last_dht_error;
} MonitorDiagnostics;
extern volatile MonitorDiagnostics monitor_diag;

void monitor_init(void);
void monitor_vitals(void);
void monitor_environment(void);
/* Consumers can take a coherent copy without consuming the control queue. */
void monitor_snapshot(PulseSnapshot *p, EnvSnapshot *e);
#endif
