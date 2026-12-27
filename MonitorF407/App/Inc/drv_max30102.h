#ifndef DRV_MAX30102_H
#define DRV_MAX30102_H
#include "app_types.h"
#define MAX_BATCH 16u
#define MAX_ADDR 0x57u
typedef enum { MAX_OK, MAX_IO, MAX_ID, MAX_RESET, MAX_GAP } MaxResult;
MaxResult max30102_start(void);
MaxResult max30102_read(OpticalSample out[MAX_BATCH], uint8_t *count);
#endif
