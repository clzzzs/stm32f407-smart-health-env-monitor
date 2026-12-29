/**
 * @file    w25q64.c
 * @brief   W25Q64（8 MB = 64 Mbit）SPI NOR Flash 底层驱动（FreeRTOS 线程安全版）
 *          硬件连接：SPI1 Mode 0（CPOL=0, CPHA=0），分频后速率 10.5 MHz，PB0 软件片选。
 *          物理特性：按 4 KB 扇区擦除为全 0xFF，单页编程最大 256 字节且严禁跨页回卷，
 *                    所有写操作仅能将位从 1 改为 0；并发访问由 Mutex_SPI1 互斥保护。
 */
#include "w25q64.h"
#include "app.h"
#include "spi.h"
#include <string.h>

#define LIMIT 0x800000u   /* 芯片总容量上限：8 MB（0x000000 ~ 0x7FFFFF） */
static int online;        /* 器件在线与健康状态标志（1=正常，0=离线或通信异常） */

/* 软件片选控制：on=1 拉低选中芯片，on=0 拉高释放总线并触发擦写内部执行 */
static void cs(int on){HAL_GPIO_WritePin(FLASH_CS_GPIO_Port,FLASH_CS_Pin,on?GPIO_PIN_RESET:GPIO_PIN_SET);}

/**
 * @brief  通用 SPI 指令帧收发封装
 * @param  cmd  操作码（如 0x9F/0x06/0x05/0x03/0x02/0x20）
 * @param  addr 24 位字节地址；传入 LIMIT 表示该指令无地址阶段（仅发 1 字节命令）
 * @param  tx   可选发送数据缓冲区指针（NULL 表示无写数据）
 * @param  rx   可选接收数据缓冲区指针（NULL 表示无读数据）
 * @param  n    读写字节长度
 * @retval 1 成功，0 HAL_SPI 传输超时或错误
 */
static int op(uint8_t cmd,uint32_t addr,uint8_t *tx,uint8_t *rx,uint16_t n)
{
    uint8_t h[4]={cmd,(uint8_t)(addr>>16),(uint8_t)(addr>>8),(uint8_t)addr};
    int ok;
    cs(1);
    ok=HAL_SPI_Transmit(&hspi1,h,addr==LIMIT?1:4,10)==HAL_OK;
    if(ok&&rx)ok=HAL_SPI_Receive(&hspi1,rx,n,20)==HAL_OK;
    if(ok&&tx)ok=HAL_SPI_Transmit(&hspi1,tx,n,20)==HAL_OK;
    cs(0);
    return ok;
}

/**
 * @brief  执行修改类指令（页编程 0x02 / 扇区擦除 0x20）并等待内部操作完成
 * @param  cmd  写指令操作码（0x02 或 0x20）
 * @param  addr 24 位目标地址
 * @param  tx   待写入数据指针（擦除时传 NULL）
 * @param  n    待写入字节数（擦除时传 0）
 * @retval 1 擦写成功完成，0 写使能校验失败或超过 1000 ms 仍处于 BUSY 状态
 */
static int modify(uint8_t cmd,uint32_t addr,uint8_t *tx,uint16_t n)
{
    uint8_t sr;
    uint32_t start=HAL_GetTick();
    /* 每次擦除/编程前必须重发 0x06 写使能，并读取 SR1(0x05) 校验 WEL(bit1)=1 且 BUSY(bit0)=0 */
    if(!op(6,LIMIT,0,0,0)||!op(5,LIMIT,0,&sr,1)||(sr&3)!=2||!op(cmd,addr,tx,0,n))return 0;
    /* 轮询 SR1.BUSY 位；等待期间调用 vTaskDelay(1) 让出 CPU 给高优先级 RTOS 任务 */
    do{
        if(!op(5,LIMIT,0,&sr,1))return 0;
        if(!(sr&1))return 1;
        vTaskDelay(1);
    }while(HAL_GetTick()-start<1000);
    return 0;
}

/** @brief 查询 W25Q64 是否在线且上一笔 SPI 事务正常 */
int W25Q64_Ready(void){return online;}

/**
 * @brief  读取 3 字节 JEDEC ID（0x9F）并校验是否为华邦 64 Mbit 器件
 *         正常返回：厂商 0xEF（Winbond），类型 0x40（JV/FV/BV）或 0x60，容量 0x17（8 MB）。
 */
void W25Q64_ReadID(uint8_t id[3])
{
    xSemaphoreTake(Mutex_SPI1,portMAX_DELAY);
    cs(0);
    online=op(0x9f,LIMIT,0,id,3)&&id[0]==0xef&&(id[1]==0x40||id[1]==0x60)&&id[2]==0x17;
    xSemaphoreGive(Mutex_SPI1);
}

/**
 * @brief  连续读取任意长度数据（0x03），单次上限 4 KB，无页边界限制
 * @param  a 24 位起始字节地址
 * @param  b 目标接收缓冲区（先预置 0xFF 便于故障识别）
 * @param  n 读取字节数
 */
void W25Q64_ReadData(uint32_t a,uint8_t *b,uint32_t n)
{
    memset(b,0xff,n);
    xSemaphoreTake(Mutex_SPI1,portMAX_DELAY);
    if(online&&a<LIMIT&&n<=LIMIT-a&&n<=4096)online=op(3,a,0,b,(uint16_t)n);
    xSemaphoreGive(Mutex_SPI1);
}

/**
 * @brief  擦除指定 4 KB 扇区（0x20），擦除后整块字节全部恢复为 0xFF
 * @param  a 必须 4096 字节对齐的扇区首地址
 */
void W25Q64_EraseSector(uint32_t a)
{
    xSemaphoreTake(Mutex_SPI1,portMAX_DELAY);
    if(online&&a<LIMIT&&!(a&4095))online=modify(0x20,a,0,0);
    xSemaphoreGive(Mutex_SPI1);
}

/**
 * @brief  带自动跨页切片的连续写入函数（0x02）
 *         计算当前页剩余空间 len = 256 - (a % 256)，按段拆分写入以避免页内回卷覆盖。
 * @param  a 24 位起始字节地址
 * @param  b 待写入数据首地址
 * @param  n 待写入总字节数
 */
void W25Q64_WriteData(uint32_t a,uint8_t *b,uint32_t n)
{
    if(a>=LIMIT||n>LIMIT-a)return;
    xSemaphoreTake(Mutex_SPI1,portMAX_DELAY);
    while(online&&n){
        /* 关键切片逻辑：单次编程字节数不得越过 256 字节页边界 */
        uint16_t len=256-(a&255);
        if(n<len)len=(uint16_t)n;
        online=modify(2,a,b,len);
        a+=len;b+=len;n-=len;
    }
    xSemaphoreGive(Mutex_SPI1);
}
