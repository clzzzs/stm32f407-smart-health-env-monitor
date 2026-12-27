#ifndef __W25Q64_H
#define __W25Q64_H

#include "main.h"   /* 包含 HAL 库基础类型(uint8_t/uint32_t等)和引脚宏定义 */

/* =====================================================================
 * W25Q64 常用 SPI 指令码 (严格对照 Winbond W25Q64 数据手册 Table 1)
 * ===================================================================== */
#define W25Q_CMD_WRITE_ENABLE   0x06    /* 写使能: 每次擦除/写入前必须先发此指令 */
#define W25Q_CMD_READ_SR1       0x05    /* 读状态寄存器1: Bit0(BUSY)=1 表示正在擦/写 */
#define W25Q_CMD_READ_DATA      0x03    /* 读数据: 后面跟 24 位地址, 可连续读任意字节 */
#define W25Q_CMD_PAGE_PROGRAM   0x02    /* 页编程(写): 后面跟 24 位地址 + 1~256 字节 */
#define W25Q_CMD_SECTOR_ERASE   0x20    /* 4KB 扇区擦除: 后面跟 24 位地址, 擦完变全 0xFF */
#define W25Q_CMD_READ_JEDEC_ID  0x9F    /* 读 3 字节 JEDEC ID: 华邦 W25Q64 返回 EF 40 17 */

/* =====================================================================
 * 对外提供的 4 个底层驱动函数 (供上层 storage.c 调用)
 * ===================================================================== */

/* 读取 3 字节芯片 ID, 依次存入 id[0](厂商), id[1](类型), id[2](容量) */
int W25Q64_Ready(void);
void W25Q64_ReadID(uint8_t id[3]);

/* 擦除 addr 所在的整个 4KB 扇区 (addr 建议为 4096 的整数倍) */
void W25Q64_EraseSector(uint32_t addr);

/* 从 addr 地址开始, 连续读取 len 个字节到 buf 数组 */
void W25Q64_ReadData(uint32_t addr, uint8_t *buf, uint32_t len);

/* 从 addr 地址开始, 写入 buf 数组中的 len 个字节 (内部自动处理跨 256 字节页) */
void W25Q64_WriteData(uint32_t addr, uint8_t *buf, uint32_t len);

#endif
