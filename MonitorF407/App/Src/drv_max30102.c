#include "drv_max30102.h"
#include "sensor_bus.h"

enum { INT1=0, ENABLE1=2, WR_PTR=4, FIFO=7, FIFO_CFG=8, MODE=9, SPO2_CFG=10,
       LED_RED=12, LED_IR=13, PART_ID=255 };

static bool write8(uint8_t reg, uint8_t value)
{
    const uint8_t tx[] = {reg,value};
    return sensor_write(BUS_PPG,MAX_ADDR,tx,2);
}

static bool read_reg(uint8_t reg, uint8_t *p, uint16_t n)
{
    return sensor_read_reg(BUS_PPG,MAX_ADDR,reg,p,n);
}

MaxResult max30102_start(void)
{
    uint8_t v, status[2];
    if (!read_reg(PART_ID,&v,1)) return MAX_IO;
    if (v != 0x15) return MAX_ID;
    if (!write8(MODE,0x40)) return MAX_IO;
    for (unsigned j = 0; j < 20; ++j) {
        sensor_wait(2);
        if (!read_reg(MODE,&v,1)) return MAX_IO;
        if (!(v & 0x40)) break;
    }
    if (v & 0x40) return MAX_RESET;
    /* 1 sample per FIFO slot, rollover off. 4096 nA, 100 sps, 411 us / 18 bits.
     * Start at ~7 mA on each LED. Tune on the actual optical assembly. */
    if (!write8(FIFO_CFG,0x0f) || !write8(SPO2_CFG,0x27) ||
        !write8(LED_RED,0x24) || !write8(LED_IR,0x24) ||
        !write8(WR_PTR,0) || !write8(5,0) || !write8(6,0) ||
        !read_reg(INT1,status,2) || !write8(ENABLE1,0x40) ||
        !write8(MODE,0x03)) return MAX_IO;
    return MAX_OK;
}

static uint32_t adc18(const uint8_t *b)
{
    return ((uint32_t)(b[0]&3u)<<16) | ((uint32_t)b[1]<<8) | b[2];
}

MaxResult max30102_read(OpticalSample out[MAX_BATCH], uint8_t *count)
{
    uint8_t irq[2], ptr[3], buf[6*MAX_BATCH];
    *count = 0;
    /* The status read releases INT. Read pointers even if PB5 is not wired. */
    if (!read_reg(INT1,irq,2) || !read_reg(WR_PTR,ptr,3)) return MAX_IO;
    uint8_t n = (uint8_t)((ptr[0]+32u-ptr[2]) & 31u);
    if ((ptr[1]&31u) || (irq[0]&0x21u) || (!n && (irq[0]&0x80u))) return MAX_GAP;
    if (!n) return MAX_OK;
    if (n > MAX_BATCH) n = MAX_BATCH;
    if (!read_reg(FIFO,buf,6u*n)) return MAX_IO;
    for (unsigned j = 0; j < n; ++j) {
        out[j].red = adc18(buf+6*j);
        out[j].ir = adc18(buf+6*j+3);
    }
    *count = n;
    return MAX_OK;
}
