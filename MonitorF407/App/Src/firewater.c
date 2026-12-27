#include "firewater.h"
#include <string.h>

/* Integer-only decimal formatter. No heap, locale or printf float support needed. */
static unsigned append(char *dst, unsigned pos, int32_t n, unsigned decimals, char end)
{
    char digits[12];
    unsigned used = 0;
    uint32_t value = n < 0 ? 0u - (uint32_t)n : (uint32_t)n;
    do {
        digits[used++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value || used <= decimals);
    if (pos + used + 3u >= FRAME_CAP) return FRAME_CAP;
    if (n < 0) dst[pos++] = '-';
    while (used) {
        if (used == decimals) dst[pos++] = '.';
        dst[pos++] = digits[--used];
    }
    dst[pos++] = end;
    return pos;
}

static int32_t nearest(float v)
{
    return (int32_t)(v + (v < 0 ? -0.5f : 0.5f));
}

unsigned firewater_encode(char out[FRAME_CAP], const PulseSnapshot *p, const EnvSnapshot *e, uint16_t seq)
{
    unsigned f = p->flags | e->flags;
#ifdef MONITOR_DEMO
    f |= STATUS_SIM;
#endif
    const bool time_and_lux = (f & (STATUS_CLOCK|STATUS_LUX)) == (STATUS_CLOCK|STATUS_LUX);
    const int32_t values[] = {
        (int32_t)p->raw.ir, nearest(p->ac_ir), (int32_t)p->raw.red, nearest(p->ac_red),
        f & STATUS_HR ? (int)p->data.heart_rate : -1,
        f & STATUS_SPO2 ? (int)p->data.spo2 : -1,
        f & STATUS_DHT ? nearest(e->data.temperature*100) : -99900,
        f & STATUS_DHT ? nearest(e->data.humidity*100) : -100,
        f & STATUS_LUX ? nearest(e->data.lux*10) : -10,
        p->data.finger_on ? 1 : 0,
        time_and_lux ? (int)e->data.is_night : -1, f, seq
    };
    unsigned n = 0;
    for (unsigned j = 0; j < 13; ++j)
        n = append(out,n,values[j], (j==6 || j==7) ? 2u : j==8 ? 1u : 0u, j==12 ? '\n' : ',');
    if (n >= FRAME_CAP) return 0;
    out[n] = 0;
    return n;
}

bool parse_time(const char *line, uint8_t hms[3])
{
    if (strlen(line) != 13 || strncmp(line,"TIME ",5) || line[7]!=':' || line[10]!=':') return false;
    for (unsigned j = 0; j < 3; ++j) {
        unsigned i = 5 + j*3;
        if (line[i]<'0' || line[i]>'9' || line[i+1]<'0' || line[i+1]>'9') return false;
        hms[j] = (uint8_t)((line[i]-'0')*10 + line[i+1]-'0');
        if (hms[j] >= (j ? 60 : 24)) return false;
    }
    return true;
}
