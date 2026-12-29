/**
 * @file    drv_bh1750.c
 * @brief   BH1750（GY-302）环境光照传感器底层驱动
 *          挂载于 I2C2 总线，ADDR 引脚接地时 7 位从机地址为 0x23。
 *          采用上电指令 0x01 与连续高分辨率测量模式 0x10（1 lx 分辨率，典型转换时间 120 ms，最大 180 ms）。
 */
#include "drv_bh1750.h"
#include "sensor_bus.h"

/**
 * @brief  启动 BH1750 连续高分辨率测量模式
 * @retval true  启动成功并完成首帧转换等待
 * @retval false I2C 通信失败
 */
bool bh1750_start(void)
{
    /* 0x01: 上电唤醒; 0x10: 连续高分辨率模式（1 lx 精度） */
    const uint8_t power = 0x01, continuous_hr = 0x10;
    if (!sensor_write(BUS_ENV,BH_ADDR,&power,1) ||
        !sensor_write(BUS_ENV,BH_ADDR,&continuous_hr,1)) return false;
    /* 留出大于 180 ms 的首帧积分等待时间，避免首次读取到未完成数据 */
    sensor_wait(185);
    return true;
}

/**
 * @brief  读取当前环境照度值（单位：lx）
 * @param  lux 输出照度指针
 * @retval true  读取有效
 * @retval false 通信失败或传感器饱和溢出（0xFFFF）
 */
bool bh1750_read(float *lux)
{
    uint8_t data[2];
    if (!sensor_read(BUS_ENV,BH_ADDR,data,2)) return false;
    /* 高字节在前（大端序）拼接为 16 位原始计数值 */
    uint16_t raw = (uint16_t)((data[0]<<8) | data[1]);
    if (raw == 0xffffu) return false;  /* 饱和溢出值丢弃，防止异常读数参与昼夜判定 */
    /* 数据手册规定换算公式：E(lx) = raw / 1.2 */
    *lux = (float)raw / 1.2f;
    return true;
}
