#include "w25q64.h"
#include "spi.h"    /* 引入 CubeMX 生成的 SPI1 句柄: extern SPI_HandleTypeDef hspi1; */

/* ---------------------------------------------------------------------
 * 一、底层基础小工具函数 (带 static 表示只在 w25q64.c 内部用, 不暴露给外面)
 * --------------------------------------------------------------------- */

/* 拉低片选引脚 PB0: 告诉 W25Q64 "我要开始跟你通信了, 请听我的指令" */
static void cs_low(void)
{
    HAL_GPIO_WritePin(W25Q64_CS_GPIO_Port, W25Q64_CS_Pin, GPIO_PIN_RESET);
}

/* 拉高片选引脚 PB0: 告诉 W25Q64 "本条指令结束"
 * (注意: 擦除/写入指令是在 CS 拉高的那一瞬间, 芯片内部才真正开始干活!) */
static void cs_high(void)
{
    HAL_GPIO_WritePin(W25Q64_CS_GPIO_Port, W25Q64_CS_Pin, GPIO_PIN_SET);
}

/* SPI 收发 1 个字节 (全双工交换)
 * 原理: SPI 是同步时钟总线, 主机每输出 8 个时钟脉冲:
 *       - 通过 MOSI(PA7) 发出 tx 的 8 位
 *       - 同时通过 MISO(PA6) 读回 rx 的 8 位
 * 参数 tx: 要发给 W25Q64 的字节; 如果只想读数据, 传 0xFF(哑元字节) 来提供时钟即可
 * 返回值 : 同时从 W25Q64 读回来的 1 个字节 */
static uint8_t spi_swap_byte(uint8_t tx)
{
    uint8_t rx = 0xFF;
    /* 参数说明: SPI1句柄, 发送变量地址, 接收变量地址, 长度1字节, 超时100ms */
    HAL_SPI_TransmitReceive(&hspi1, &tx, &rx, 1, 100);
    return rx;
}

/* 发送 24 位 Flash 地址 (高位字节先发 MSB First)
 * 举例: 如果 addr = 0x7FF000 (第 2047 扇区首地址):
 *   第 1 字节: (0x7FF000 >> 16) = 0x7F  (最高 8 位 A23..A16)
 *   第 2 字节: (0x7FF000 >> 8)  = 0xF0  (中间 8 位 A15..A8, 强转 uint8_t 自动截掉高位)
 *   第 3 字节: (0x7FF000)       = 0x00  (最低 8 位 A7..A0) */
static void send_addr24(uint32_t addr)
{
    spi_swap_byte((uint8_t)(addr >> 16));
    spi_swap_byte((uint8_t)(addr >> 8));
    spi_swap_byte((uint8_t)(addr));
}

/* 发送"写使能"指令 0x06
 * 手册规定: W25Q64 每次擦除或写入完成后会自动把写保护锁上(WEL=0),
 *          所以下一次擦除或写入之前, 必须重新发一次 0x06 解锁! */
static void write_enable(void)
{
    cs_low();
    spi_swap_byte(W25Q_CMD_WRITE_ENABLE);
    cs_high();
}

/* 死等芯片内部擦除/写入操作完成
 * 原理: 擦除扇区需要 45~400ms, 写一页需要 0.7~3ms;
 *       期间芯片状态寄存器 SR1 的最低位 Bit0 (BUSY) 会保持为 1,
 *       此时发任何其他读写指令芯片都不会理你, 必须不断读 SR1 直到 Bit0 变为 0 */
static void wait_busy(void)
{
    uint8_t sr1 = 0x01;                     /* 先假设芯片正忙 */

    cs_low();                               /* 选中芯片 */
    spi_swap_byte(W25Q_CMD_READ_SR1);       /* 发 0x05 指令: 我要读状态寄存器 1 */

    /* (sr1 & 0x01) 只取出最低位 Bit0:
     * 只要 Bit0 不等于 0, 就说明芯片还在忙, 继续发 0xFF 读最新状态 */
    while ((sr1 & 0x01) != 0)
    {
        sr1 = spi_swap_byte(0xFF);          /* 发哑元 0xFF 换回当前 SR1 值 目的是让 STM32 打出 8 个时钟脉冲，芯片借
			                                        着这 8 个时钟把当前 SR1 的值从 MISO 一位一位移出来，spi_swap_byte 的返回
			                                        值就是最新的 SR1，存回 sr1 供下一轮判断。*/
    }

    cs_high();                              /* Bit0 变 0 说明干完活了, 释放片选 */
}

/* ---------------------------------------------------------------------
 * 二、对外提供的 4 个核心驱动函数
 * --------------------------------------------------------------------- */

/* 1. 读取 3 字节 JEDEC ID
 * 时序: 拉低CS -> 发 0x9F -> 连续发 3 次 0xFF 读回 3 字节 -> 拉高CS
 * 正常华邦 W25Q64 返回: id[0]=0xEF(华邦), id[1]=0x40(SPI Flash), id[2]=0x17(64Mbit=8MB) */
void W25Q64_ReadID(uint8_t id[3])
{
    cs_low();
    spi_swap_byte(W25Q_CMD_READ_JEDEC_ID);
    id[0] = spi_swap_byte(0xFF);            /* 厂商 ID (Manufacturer ID) */
    id[1] = spi_swap_byte(0xFF);            /* 存储器类型 (Memory Type) */
    id[2] = spi_swap_byte(0xFF);            /* 容量编码 (Capacity: 0x17=64Mb) */
    cs_high();
}

/* 2. 擦除 1 个 4KB 扇区
 * 时序: 写使能 -> 拉低CS -> 发 0x20 -> 发 24 位地址 -> 拉高CS启动擦除 -> 等 BUSY 清零 */
void W25Q64_EraseSector(uint32_t addr)
{
    write_enable();                         /* 第1步: 打开写使能开关 */
    cs_low();                               /* 第2步: 选中芯片 */
    spi_swap_byte(W25Q_CMD_SECTOR_ERASE);   /* 第3步: 发扇区擦除指令 0x20 */
    send_addr24(addr);                      /* 第4步: 发要擦除的扇区地址 */
    cs_high();                              /* 第5步: 拉高CS, 芯片内部开始执行擦除 */
    wait_busy();                            /* 第6步: 等待擦除完成(全部变成 0xFF) */
}

/* 3. 连续读取任意长度数据
 * 时序: 拉低CS -> 发 0x03 -> 发起始 24 位地址 -> 循环读 len 字节 -> 拉高CS
 * 优点: 读数据没有 256 字节页边界限制, 芯片内部地址会自动递增, 可以一口气读几千字节 */
void W25Q64_ReadData(uint32_t addr, uint8_t *buf, uint32_t len)
{
    uint32_t i;

    cs_low();
    spi_swap_byte(W25Q_CMD_READ_DATA);      /* 发读指令 0x03 */
    send_addr24(addr);                      /* 发起始 24 位地址 */
    for (i = 0; i < len; i++)
    {
        buf[i] = spi_swap_byte(0xFF);       /* 每发 1 个 0xFF, 就依次读回 1 个字节 */
    }
    cs_high();
}

/* 内部辅助函数: 单页编程(写入)
 * 限制: len 必须 <= 256, 且 [addr ~ addr+len-1] 必须在同一页(256字节)内, 不能跨页! */
static void write_page(uint32_t addr, uint8_t *buf, uint16_t len)
{
    uint16_t i;

    write_enable();                         /* 第1步: 每次写页前都必须重新开写使能 */
    cs_low();                               /* 第2步: 选中芯片 */
    spi_swap_byte(W25Q_CMD_PAGE_PROGRAM);   /* 第3步: 发页编程指令 0x02 */
    send_addr24(addr);                      /* 第4步: 发本页起始写入地址 */
    for (i = 0; i < len; i++)
    {
        spi_swap_byte(buf[i]);              /* 第5步: 依次发送要写入的数据字节 */
    }
    cs_high();                              /* 第6步: 拉高CS, 芯片内部开始烧写到 Flash */
    wait_busy();                            /* 第7步: 等本页烧写完成再返回 */
}

/* 4. 任意地址、任意长度写入 (自动按 256 字节页边界分段写入, 彻底防止跨页回卷!)
 * 举例说明计算过程:
 *   假设要在 addr = 250 的位置写入 len = 20 字节:
 *   - 第 1 轮循环:
 *       当前页内偏移 = 250 % 256 = 250
 *       当前页剩余空间 page_left = 256 - 250 = 6 字节
 *       因为 20 > 6, 本轮只写 chunk = 6 字节 (写满地址 250~255)
 *       更新: addr 变成 256(下一页开头), offset 变成 6, 剩余 len 变成 14
 *   - 第 2 轮循环:
 *       当前页内偏移 = 256 % 256 = 0, page_left = 256
 *       因为 14 < 256, 本轮写完剩下的 chunk = 14 字节 (地址 256~269)
 *       更新: 剩余 len 变成 0, 退出循环! */
void W25Q64_WriteData(uint32_t addr, uint8_t *buf, uint32_t len)
{
    uint32_t offset = 0;                    /* 记录 buf 数组已经写到第几个字节了 */

    while (len > 0)                         /* 只要还有数据没写完, 就继续按页切分 */
    {
        /* 计算当前地址所在页还剩多少字节空间 */
        uint16_t page_left = 256 - (uint16_t)(addr % 256);

        /* 本次实际写入长度: 如果剩余数据比当前页剩余空间小, 就全写完; 否则只写满当前页 */
        uint16_t chunk = (len < page_left) ? (uint16_t)len : page_left;

        /* 调用单页写入函数, 把 buf[offset] 开始的 chunk 个字节写进去 */
        write_page(addr, &buf[offset], chunk);

        /* 推进地址、数组下标和剩余长度 */
        addr   += chunk;
        offset += chunk;
        len    -= chunk;
    }
}

