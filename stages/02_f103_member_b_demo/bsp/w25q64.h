#ifndef __W25Q64_H
#define __W25Q64_H

#include "main.h"
#include "spi.h"

#define W25Q64_CS_LOW()     HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_RESET)
#define W25Q64_CS_HIGH()    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_SET)

#define W25Q64_SECTOR_SIZE  4096U
#define W25Q64_PAGE_SIZE    256U

void W25Q64_ReadJEDECID(uint8_t id[3]);
uint8_t W25Q64_ReadSR1(void);
void W25Q64_WriteEnable(void);
int W25Q64_WaitBusy(uint32_t timeout_ms);
int W25Q64_UnlockBlockProtect(void);
int W25Q64_SectorErase4K(uint32_t addr);
int W25Q64_PageProgram(uint32_t addr, const uint8_t *buf, uint16_t len);
int W25Q64_WriteData(uint32_t addr, const uint8_t *buf, uint32_t len);
int W25Q64_WriteByte(uint32_t addr, uint8_t val);
void W25Q64_ReadData(uint32_t addr, uint8_t *buf, uint16_t len);

#endif /* __W25Q64_H */
