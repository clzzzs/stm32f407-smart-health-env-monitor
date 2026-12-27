#ifndef ALG_PPG_H
#define ALG_PPG_H
#include "app_types.h"
#include "alg_filter.h"
#define FINGER_THRESHOLD 50000u
#define PPG_WINDOW (5u * PPG_HZ)

typedef struct {
    FilterState red, ir;
    float red_ac[PPG_WINDOW], ir_ac[PPG_WINDOW];
    uint16_t head, filled, step, hr;
    uint8_t spo2, contact_count;
    bool finger;
    uint16_t candidate;
    /* Scratch storage outside the sampling task stack. */
    struct {
        float bin[125], wave[107], edge[120];
        float ir_score[40], red_score[40];
        uint8_t count,peaks[16];
    } work;
} PpgState;

void ppg_reset(PpgState *s);
PulseSnapshot ppg_process(PpgState *s, OpticalSample sample, uint32_t ms);
#endif
