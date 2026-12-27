#ifndef SENSOR_BUS_H
#define SENSOR_BUS_H
#include <stdint.h>
#include <stdbool.h>
/* All public addresses are 7-bit. HAL shifting is confined to the adapter. */
typedef enum { BUS_PPG, BUS_ENV } SensorBus;
bool sensor_write(SensorBus bus, uint8_t addr, const uint8_t *p, uint16_t n);
bool sensor_read(SensorBus bus, uint8_t addr, uint8_t *p, uint16_t n);
bool sensor_read_reg(SensorBus bus, uint8_t addr, uint8_t reg, uint8_t *p, uint16_t n);
void sensor_wait(uint32_t ms);
#endif
