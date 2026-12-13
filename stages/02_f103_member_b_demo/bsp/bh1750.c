#include "bh1750.h"

#define BH1750_CMD_POWER_ON         0x01U
#define BH1750_CMD_CONT_H_RES_MODE  0x10U

int BH1750_Init(void)
{
    uint8_t cmd;

    cmd = BH1750_CMD_POWER_ON;
    if (HAL_I2C_Master_Transmit(&hi2c2, BH1750_I2C_ADDR, &cmd, 1U, 50U) != HAL_OK) {
        return -1;
    }

    cmd = BH1750_CMD_CONT_H_RES_MODE;
    if (HAL_I2C_Master_Transmit(&hi2c2, BH1750_I2C_ADDR, &cmd, 1U, 50U) != HAL_OK) {
        return -1;
    }
    return 0;
}

int BH1750_ReadLux(uint16_t *lux_out)
{
    uint8_t raw_buf[2] = {0};
    uint16_t raw;

    if (HAL_I2C_Master_Receive(&hi2c2, BH1750_I2C_ADDR, raw_buf, 2U, 50U) != HAL_OK) {
        return -1;
    }

    raw = (uint16_t)(((uint16_t)raw_buf[0] << 8) | raw_buf[1]);
    *lux_out = (uint16_t)(((uint32_t)raw * 10U + 6U) / 12U);
    return 0;
}
