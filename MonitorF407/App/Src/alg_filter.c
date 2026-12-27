#include "alg_filter.h"

static float median5(const float *v)
{
    float a[5];
    for (int i = 0; i < 5; ++i) {
        int j = i;
        while (j && a[j-1] > v[i]) {
            a[j] = a[j-1];
            --j;
        }
        a[j] = v[i];
    }
    return a[2];
}

float filter_push(FilterState *s, uint32_t raw)
{
    /* Even at 18-bit full scale the 1 s running sum fits in 32 bits. */
    s->sum -= s->dc_ring[s->cursor];
    s->sum += raw;
    s->dc_ring[s->cursor] = raw;
    s->cursor = (s->cursor + 1u) % BASELINE_LEN;
    if (s->count < BASELINE_LEN) ++s->count;
    s->dc = (float)s->sum / s->count;

    s->median_ring[s->med_idx] = (float)raw - s->dc;
    s->med_idx = (s->med_idx + 1u) % 5u;
    float clean = median5(s->median_ring);
    s->avg_sum += clean - s->avg_ring[s->avg_idx];
    s->avg_ring[s->avg_idx] = clean;
    s->avg_idx = (s->avg_idx + 1u) % SMOOTH_LEN;
    return s->avg_sum / SMOOTH_LEN;
}

float env_smooth(float previous, float current, bool initialized)
{
    return initialized ? previous + 0.35f * (current - previous) : current;
}

bool env_is_night(uint8_t hour, float lux)
{
    return hour < 24 && (hour >= 22 || hour < 7) && lux >= 0.0f && lux < 15.0f;
}
