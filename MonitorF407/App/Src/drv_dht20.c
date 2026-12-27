#include "drv_dht20.h"
#include "sensor_bus.h"

uint8_t dht20_crc(const uint8_t *bytes, unsigned len)
{
    uint8_t crc = 0xffu;
    while (len--) {
        crc ^= *bytes++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (uint8_t)((crc << 1) ^ ((crc & 0x80u) ? 0x31u : 0u));
    }
    return crc;
}

DhtResult dht20_decode(const uint8_t b[7], float *t, float *rh)
{
    if (b[0] & 0x80u) return DHT_BUSY;
    if (dht20_crc(b,6) != b[6]) return DHT_CRC;
    if (!(b[0] & 8u)) return DHT_UNCAL;
    uint32_t h = ((uint32_t)b[1]<<12) | ((uint32_t)b[2]<<4) | (b[3]>>4);
    uint32_t c = ((uint32_t)(b[3]&15u)<<16) | ((uint32_t)b[4]<<8) | b[5];
    *rh = (float)h * (100.0f / 1048576.0f);
    *t  = (float)c * (200.0f / 1048576.0f) - 50.0f;
    return DHT_OK;
}

DhtResult dht20_init(void)
{
    const uint8_t regs[] = {0x1b,0x1c,0x1e};
    uint8_t status;
    if (!sensor_read(BUS_ENV,DHT_ADDR,&status,1)) return DHT_IO;
    if (status & 0x80u) return DHT_BUSY;
    if ((status & 0x18u) == 0x18u) return DHT_OK;
    for (unsigned i = 0; i < sizeof(regs); ++i) {
        uint8_t b[3] = {regs[i],0,0};
        if (!sensor_write(BUS_ENV,DHT_ADDR,b,3)) return DHT_IO;
        sensor_wait(5);
        if (!sensor_read(BUS_ENV,DHT_ADDR,b,3)) return DHT_IO;
        sensor_wait(10);
        b[0] = (uint8_t)(0xb0u | regs[i]);
        if (!sensor_write(BUS_ENV,DHT_ADDR,b,3)) return DHT_IO;
        sensor_wait(5);
    }
    if (!sensor_read(BUS_ENV,DHT_ADDR,&status,1)) return DHT_IO;
    return ((status & 0x18u) == 0x18u) ? DHT_OK : DHT_UNCAL;
}

DhtResult dht20_measure(float *t, float *rh)
{
    const uint8_t trigger[] = {0xac,0x33,0x00};
    uint8_t b[7];
    if (!sensor_write(BUS_ENV,DHT_ADDR,trigger,3)) return DHT_IO;
    sensor_wait(80);  /* No I2C mutex held during conversion. */
    for (unsigned j = 0; j < 5; ++j) {
        if (!sensor_read(BUS_ENV,DHT_ADDR,b,7)) return DHT_IO;
        DhtResult result = dht20_decode(b,t,rh);
        if (result != DHT_BUSY) return result;
        sensor_wait(5);
    }
    return DHT_BUSY;
}
