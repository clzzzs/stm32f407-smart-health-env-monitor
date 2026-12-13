#ifndef __BH1750_H
#define __BH1750_H

#include "main.h"
#include "i2c.h"

#define BH1750_I2C_ADDR     (0x23U << 1)

int BH1750_Init(void);
int BH1750_ReadLux(uint16_t *lux_out);

#endif /* __BH1750_H */
