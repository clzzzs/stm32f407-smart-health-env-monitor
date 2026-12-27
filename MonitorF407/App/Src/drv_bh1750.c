#include "drv_bh1750.h"
#include "sensor_bus.h"

bool bh1750_start(void)
{
    const uint8_t power = 0x01, continuous_hr = 0x10;
    if (!sensor_write(BUS_ENV,BH_ADDR,&power,1) ||
        !sensor_write(BUS_ENV,BH_ADDR,&continuous_hr,1)) return false;
    sensor_wait(185);
    return true;
}

bool bh1750_read(float *lux)
{
    uint8_t data[2];
    if (!sensor_read(BUS_ENV,BH_ADDR,data,2)) return false;
    uint16_t raw = (uint16_t)((data[0]<<8) | data[1]);
    if (raw == 0xffffu) return false;  /* clipped */
    *lux = (float)raw / 1.2f;
    return true;
}
