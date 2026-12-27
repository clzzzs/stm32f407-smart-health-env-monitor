#ifndef ALG_FILTER_H
#define ALG_FILTER_H
#include <stdint.h>
#include <stdbool.h>
#define PPG_HZ 100u
#define BASELINE_LEN PPG_HZ
#define SMOOTH_LEN 5u
typedef struct {
    uint32_t dc_ring[BASELINE_LEN], sum;
    float median_ring[5], avg_ring[SMOOTH_LEN], avg_sum, dc;
    uint16_t cursor, count, med_idx, avg_idx;
} FilterState;
float filter_push(FilterState *s, uint32_t raw);
float env_smooth(float previous, float current, bool initialized);
bool env_is_night(uint8_t hour, float lux);
#endif
