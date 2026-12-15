#include "oled.h"
#include "oled_font.h"  /* 复用你实验 3 的 8x16 ASCII 点阵字库 OLED_F8x16 */
#include "i2c.h"        /* 引入 CubeMX 生成的硬件 I2C2 句柄: extern I2C_HandleTypeDef hi2c2; */
#include <string.h>

/* ---------------------------------------------------------------------
 * 一、硬件 I2C2 底层发送函数 (彻底替代实验 3 的软件模拟 I2C!)
 *    原理: 使用 HAL_I2C_Mem_Write, STM32 硬件会自动发出:
 *          [START] -> [0x78地址] -> [0x00命令 或 0x40数据] -> [连续 N 字节] -> [STOP]
 *          一口气连续发 8 字节/128 字节, 比逐字节发快 3 倍且绝不跟 BH1750 抢引脚!
 * --------------------------------------------------------------------- */

/* 发送 1 字节 SSD1306 配置命令 */
static void oled_write_cmd(uint8_t cmd)
{
    HAL_I2C_Mem_Write(&hi2c2, OLED_I2C_ADDR, OLED_CTRL_CMD,
                      I2C_MEMADD_SIZE_8BIT, &cmd, 1, 20);
}

/* 连续突发写入 len 字节显存数据 (用来一次刷完半个字 8 字节, 或一整页 128 字节) */
static void oled_write_data_buf(uint8_t *buf, uint16_t len)
{
    HAL_I2C_Mem_Write(&hi2c2, OLED_I2C_ADDR, OLED_CTRL_DATA,
                      I2C_MEMADD_SIZE_8BIT, buf, len, 50);
}

/* 设置显存写入光标位置: page = 0~7 (每页高 8 像素), col = 0~127 (横向像素列) */
static void oled_set_cursor(uint8_t page, uint8_t col)
{
    oled_write_cmd((uint8_t)(0xB0U | page));                /* 设置页地址 (0~7) */
    oled_write_cmd((uint8_t)(0x10U | ((col & 0xF0U) >> 4)));/* 列地址高 4 位 */
    oled_write_cmd((uint8_t)(0x00U | (col & 0x0FU)));       /* 列地址低 4 位 */
}

/* ---------------------------------------------------------------------
 * 二、初始化与清屏 (复用你实验 3 已实测通过的 SSD1306 初始化序列)
 * --------------------------------------------------------------------- */

void OLED_Init(void)
{
    /* 上电稍等 100ms 让 OLED 内部升压电路稳定 */
    HAL_Delay(100);

    oled_write_cmd(0xAE);   /* 关闭显示 */
    oled_write_cmd(0xD5);   /* 设置显示时钟分频比 / 振荡器频率 */
    oled_write_cmd(0x80);
    oled_write_cmd(0xA8);   /* 设置多路复用率 = 64 */
    oled_write_cmd(0x3F);
    oled_write_cmd(0xD3);   /* 设置显示偏移 = 0 */
    oled_write_cmd(0x00);
    oled_write_cmd(0x40);   /* 设置显示起始行 = 0 */
    oled_write_cmd(0xA1);   /* 左右方向正常 (0xA0 左右镜像) */
    oled_write_cmd(0xC8);   /* 上下方向正常 (0xC0 上下倒置) */
    oled_write_cmd(0xDA);   /* COM 引脚硬件配置 */
    oled_write_cmd(0x12);
    oled_write_cmd(0x81);   /* 对比度设置 (0x00~0xFF) */
    oled_write_cmd(0xCF);
    oled_write_cmd(0xD9);   /* 预充电周期 */
    oled_write_cmd(0xF1);
    oled_write_cmd(0xDB);   /* VCOMH 取消选择级别 */
    oled_write_cmd(0x30);
    oled_write_cmd(0xA4);   /* 恢复全屏按显存显示 */
    oled_write_cmd(0xA6);   /* 正常黑底白字 (0xA7 为白底黑字反色) */
    oled_write_cmd(0x8D);   /* 开启内部电荷泵 (必须开, 否则黑屏!) */
    oled_write_cmd(0x14);
    oled_write_cmd(0xAF);   /* 开启显示 */

    OLED_Clear();
}

/* 整屏清黑: 每次直接突发发送 128 个 0x00 清一整页, 共 8 次 I2C 传输极快清完! */
void OLED_Clear(void)
{
    uint8_t zeros[128];
    uint8_t page;

    memset(zeros, 0x00, sizeof(zeros));
    for (page = 0; page < 8U; page++)
    {
        oled_set_cursor(page, 0U);
        oled_write_data_buf(zeros, 128U);
    }
}

/* ---------------------------------------------------------------------
 * 三、字符与整行无闪烁显示函数
 * --------------------------------------------------------------------- */

/* 在 (line=1..4, col=1..16) 显示 1 个 8x16 字符 */
void OLED_ShowChar(uint8_t line, uint8_t col, char ch)
{
    uint8_t buf[8];
    uint8_t i;
    uint8_t idx;

    if (line < 1U || line > OLED_LINE_MAX || col < 1U || col > OLED_COL_MAX)
    {
        return;
    }
    if (ch < ' ' || ch > '~')
    {
        ch = '?';   /* 防止非法字符数组越界 */
    }
    idx = (uint8_t)(ch - ' ');

    /* 1. 刷字符上半部 8x8 点阵: 一次突发写 8 字节 */
    oled_set_cursor((uint8_t)((line - 1U) * 2U), (uint8_t)((col - 1U) * 8U));
    for (i = 0; i < 8U; i++)
    {
        buf[i] = OLED_F8x16[idx][i];
    }
    oled_write_data_buf(buf, 8U);

    /* 2. 刷字符下半部 8x8 点阵: 一次突发写 8 字节 */
    oled_set_cursor((uint8_t)((line - 1U) * 2U + 1U), (uint8_t)((col - 1U) * 8U));
    for (i = 0; i < 8U; i++)
    {
        buf[i] = OLED_F8x16[idx][i + 8U];
    }
    oled_write_data_buf(buf, 8U);
}

/* 显示字符串 */
void OLED_ShowString(uint8_t line, uint8_t col, const char *str)
{
    while (*str != '\0' && col <= OLED_COL_MAX)
    {
        OLED_ShowChar(line, col, *str);
        col++;
        str++;
    }
}

/* 整行无闪烁刷新: 把 str 铺满整行 16 列, 不足 16 个字符的末尾自动补空格擦掉旧残影! */
void OLED_ShowLine16(uint8_t line, const char *str)
{
    uint8_t col;
    uint8_t ended = 0U;

    for (col = 1U; col <= OLED_COL_MAX; col++)
    {
        char ch = ' ';
        if (ended == 0U)
        {
            if (str[col - 1U] == '\0')
            {
                ended = 1U;
            }
            else
            {
                ch = str[col - 1U];
            }
        }
        OLED_ShowChar(line, col, ch);
    }
}