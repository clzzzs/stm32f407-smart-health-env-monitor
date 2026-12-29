#include "app.h"
#include "i2c.h"
#include "sensor_bus.h"

#ifndef MONITOR_DEMO
static bool transact(SensorBus bus, uint8_t addr, int reg, bool tx, uint8_t *data, uint16_t n)
{
    I2C_HandleTypeDef *h = bus == BUS_PPG ? &hi2c1 : &hi2c2;
    if (bus == BUS_ENV && xSemaphoreTake(Mutex_I2C2,pdMS_TO_TICKS(250)) != pdTRUE) return false;
    uint16_t target = (uint16_t)addr << 1;
    HAL_StatusTypeDef result;
    if (tx) result = HAL_I2C_Master_Transmit(h,target,data,n,12);
    else if (reg < 0) result = HAL_I2C_Master_Receive(h,target,data,n,12);
    else result = HAL_I2C_Mem_Read(h,target,(uint16_t)reg,I2C_MEMADD_SIZE_8BIT,data,n,12);
    if (result == HAL_TIMEOUT || (result == HAL_BUSY && HAL_I2C_GetState(h)==HAL_I2C_STATE_READY)) {
        /* Restore the peripheral after a timeout. For I2C2 (shared with OLED/DHT20/BH1750),
         * clock out 9 SCL pulses + STOP to release any slave holding SDA low. */
        if (bus == BUS_ENV) {
            I2C2_RecoverBus();
        } else {
            (void)HAL_I2C_DeInit(h);
            (void)HAL_I2C_Init(h);
        }
    }
    if (bus == BUS_ENV) xSemaphoreGive(Mutex_I2C2);
    return result == HAL_OK;
}

bool sensor_write(SensorBus b, uint8_t a, const uint8_t *p, uint16_t n)
{
    return transact(b,a,-1,true,(uint8_t *)p,n);
}

bool sensor_read(SensorBus b, uint8_t a, uint8_t *p, uint16_t n)
{
    return transact(b,a,-1,false,p,n);
}

bool sensor_read_reg(SensorBus b, uint8_t a, uint8_t reg, uint8_t *p, uint16_t n)
{
    return transact(b,a,reg,false,p,n);
}

#endif

void sensor_wait(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms)+1);
}
