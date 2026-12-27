#ifndef DRV_BH1750_H
#define DRV_BH1750_H
#include <stdbool.h>
#define BH_ADDR 0x23u
bool bh1750_start(void);
bool bh1750_read(float *lux);
#endif
