#include "drv_w25q64.h"

#define W25Q_CMD_WRITE_ENABLE    0x06U
#define W25Q_CMD_WRITE_SR1       0x01U
#define W25Q_CMD_READ_SR1        0x05U
#define W25Q_CMD_READ_DATA       0x03U
#define W25Q_CMD_PAGE_PROGRAM    0x02U
#define W25Q_CMD_SECTOR_ERASE    0x20U
#define W25Q_CMD_JEDEC_ID        0x9FU

static void W25Q64_SendAddr24(uint8_t cmd, uint32_t addr)
{
    uint8_t frame[4];
    frame[0] = cmd;
    frame[1] = (uint8_t)((addr >> 16) & 0xFFU);
    frame[2] = (uint8_t)((addr >> 8) & 0xFFU);
    frame[3] = (uint8_t)(addr & 0xFFU);
    HAL_SPI_Transmit(&hspi1, frame, 4U, 100U);
}

void W25Q64_ReadJEDECID(uint8_t id[3])
{
    uint8_t cmd = W25Q_CMD_JEDEC_ID;
    W25Q64_CS_LOW();
    HAL_SPI_Transmit(&hspi1, &cmd, 1U, 100U);
    HAL_SPI_Receive(&hspi1, id, 3U, 100U);
    W25Q64_CS_HIGH();
}

uint8_t W25Q64_ReadSR1(void)
{
    uint8_t cmd = W25Q_CMD_READ_SR1;
    uint8_t sr1 = 0U;
    W25Q64_CS_LOW();
    HAL_SPI_Transmit(&hspi1, &cmd, 1U, 100U);
    HAL_SPI_Receive(&hspi1, &sr1, 1U, 100U);
    W25Q64_CS_HIGH();
    return sr1;
}

void W25Q64_WriteEnable(void)
{
    uint8_t cmd = W25Q_CMD_WRITE_ENABLE;
    W25Q64_CS_LOW();
    HAL_SPI_Transmit(&hspi1, &cmd, 1U, 100U);
    W25Q64_CS_HIGH();
}

int W25Q64_WaitBusy(uint32_t timeout_ms)
{
    uint32_t t0 = HAL_GetTick();
    while ((W25Q64_ReadSR1() & 0x01U) != 0U) {
        if ((HAL_GetTick() - t0) >= timeout_ms) {
            return -1;
        }
    }
    return 0;
}

int W25Q64_UnlockBlockProtect(void)
{
    uint8_t cmd[2] = {W25Q_CMD_WRITE_SR1, 0x00U};
    W25Q64_WriteEnable();
    W25Q64_CS_LOW();
    HAL_SPI_Transmit(&hspi1, cmd, 2U, 100U);
    W25Q64_CS_HIGH();
    return W25Q64_WaitBusy(500U);
}

int W25Q64_SectorErase4K(uint32_t addr)
{
    W25Q64_WriteEnable();
    W25Q64_CS_LOW();
    W25Q64_SendAddr24(W25Q_CMD_SECTOR_ERASE, addr);
    W25Q64_CS_HIGH();
    return W25Q64_WaitBusy(1000U);
}

int W25Q64_PageProgram(uint32_t addr, const uint8_t *buf, uint16_t len)
{
    if (len == 0U || len > 256U) {
        return -1;
    }
    W25Q64_WriteEnable();
    W25Q64_CS_LOW();
    W25Q64_SendAddr24(W25Q_CMD_PAGE_PROGRAM, addr);
    HAL_SPI_Transmit(&hspi1, (uint8_t *)buf, len, 200U);
    W25Q64_CS_HIGH();
    return W25Q64_WaitBusy(500U);
}

void W25Q64_ReadData(uint32_t addr, uint8_t *buf, uint16_t len)
{
    W25Q64_CS_LOW();
    W25Q64_SendAddr24(W25Q_CMD_READ_DATA, addr);
    HAL_SPI_Receive(&hspi1, buf, len, 200U);
    W25Q64_CS_HIGH();
}
