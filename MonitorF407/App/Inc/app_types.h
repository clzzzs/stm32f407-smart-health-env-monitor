#ifndef APP_TYPES_H
#define APP_TYPES_H
#include <stdint.h>
#include <stdbool.h>

/* Shared payloads. timestamp is uptime in ms for VitalsData_t, UNIX s in LogRecord_t.
 * Zero HR/SpO2 is an invalid estimate, not a physiological measurement. */
typedef struct {
    uint16_t heart_rate;
    uint8_t spo2;
    bool finger_on;
    uint32_t timestamp;
} VitalsData_t;

typedef struct {
    float temperature, humidity, lux;
    bool is_night;
} EnvData_t;

#include "storage.h"
typedef char LogRecord_size_check[(sizeof(LogRecord_t) == 32) ? 1 : -1];

enum {
    STATUS_MAX = 1u, STATUS_HR = 2u, STATUS_SPO2 = 4u,
    STATUS_DHT = 8u, STATUS_LUX = 16u, STATUS_CLOCK = 32u,
    STATUS_CRC_ERROR = 64u, STATUS_IRQ = 128u, STATUS_SIM = 256u
};
typedef struct {
    EnvData_t data;
    uint32_t timestamp;
    uint8_t flags;
} EnvSnapshot;
typedef struct {
    uint32_t red, ir;
} OpticalSample;
typedef struct {
    VitalsData_t data;
    OpticalSample raw;
    float ac_red, ac_ir;
    uint8_t flags;
} PulseSnapshot;
#endif
