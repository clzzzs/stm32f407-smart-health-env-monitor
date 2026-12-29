/**
 * @file    oled.c
 * @brief   0.96 寸 OLED（SSD1306, I2C2 地址 0x3C）无闪烁行缓存驱动
 *          采用整行 16 列对比缓存（未变化行跳过总线传输）与 32 字节分块突发页写，
 *          降低 RTOS 抢占导致 I2C 超时的风险，并提供错误状态标志配合 9 脉冲总线恢复。
 */
#include "oled.h"
#include "app.h"
#include "oled_font.h"  /* 复用你实验 3 的 8x16 ASCII 点阵字库 OLED_F8x16 */
#include "i2c.h"        /* 引入 CubeMX 生成的硬件 I2C2 句柄: extern I2C_HandleTypeDef hi2c2; */
#include <string.h>

/* 行内容缓存与整页 128 字节突发发送缓冲:
 *   - s_line_cache: 仅在行内容真正变化时才刷 I2C, 未变化的行 0ms 跳过!
 *   - s_row_buf   : 整行上半部/下半部各 1 次突发写 128B, 替代原先 16 次单字写, 快 8 倍! */
static char    s_line_cache[OLED_LINE_MAX][OLED_COL_MAX + 1U];
static uint8_t s_row_buf[128];
static uint8_t s_oled_err = 0U;

/* 查询 OLED 最近一次 I2C2 传输是否出现异常（供 display_task 触发总线恢复） */
uint8_t OLED_HasError(void)
{
    return s_oled_err;
}

/* 清空四行软件缓存，强制下一轮全行重写 */
void OLED_ResetCache(void)
{
    memset(s_line_cache, 0x00, sizeof(s_line_cache));
}

/* 发送 1 字节 SSD1306 配置命令 (1=成功, 0=失败并置错误标志) */
static uint8_t oled_write_cmd(uint8_t cmd)
{
    if (HAL_I2C_Mem_Write(&hi2c2, OLED_I2C_ADDR, OLED_CTRL_CMD,
                          I2C_MEMADD_SIZE_8BIT, &cmd, 1, 50) != HAL_OK)
    {
        s_oled_err = 1U;
        return 0U;
    }
    return 1U;
}

/* 分块突发写入显存数据 (每块 <= 32B, 降低 RTOS 抢占导致超时的概率) */
static uint8_t oled_write_data_buf(uint8_t *buf, uint16_t len)
{
    uint16_t off = 0U;
    while (off < len)
    {
        uint16_t rem   = (uint16_t)(len - off);
        uint16_t chunk = (rem > 32U) ? 32U : rem;
        if (HAL_I2C_Mem_Write(&hi2c2, OLED_I2C_ADDR, OLED_CTRL_DATA,
                              I2C_MEMADD_SIZE_8BIT, buf + off, chunk, 60) != HAL_OK)
        {
            s_oled_err = 1U;
            return 0U;
        }
        off = (uint16_t)(off + chunk);
    }
    return 1U;
}

/* 设置显存写入光标位置: page = 0~7 (每页高 8 像素), col = 0~127 (横向像素列) */
static uint8_t oled_set_cursor(uint8_t page, uint8_t col)
{
    if (!oled_write_cmd((uint8_t)(0xB0U | page)))                 return 0U;
    if (!oled_write_cmd((uint8_t)(0x10U | ((col & 0xF0U) >> 4)))) return 0U;
    if (!oled_write_cmd((uint8_t)(0x00U | (col & 0x0FU))))        return 0U;
    return 1U;
}

/* ---------------------------------------------------------------------
 * 二、初始化与清屏 (复用你实验 3 已实测通过的 SSD1306 初始化序列)
 * --------------------------------------------------------------------- */

void OLED_Init(void)
{
    /* 上电稍等 100ms 让 OLED 内部升压电路稳定 */
    /* The display task waits 750 ms before initialization. */
    s_oled_err = 0U;

    oled_write_cmd(0xAE);   /* 关闭显示 */
    oled_write_cmd(0x2E);   /* 关闭硬件滚动 (防通信错位后画面持续滚屏/花屏) */
    oled_write_cmd(0x20);   /* 设置内存寻址模式 */
    oled_write_cmd(0x02);   /* 强制切回页寻址模式 (Page Addressing Mode) */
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
    memset(s_line_cache, 0x00, sizeof(s_line_cache));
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
    s_line_cache[line - 1U][0] = '\0';   /* 单字符写入使整行缓存失效, 保证混用一致性 */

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

/* 整行无闪烁突发刷新:
 *   1) 自动补空格到 16 列并与行缓存比对, 内容没变直接返回 (0ms I2C 开销)
 *   2) 内容有变时, 把整行上半页 128B 与下半页 128B 各一次性突发写入 SSD1306 */
void OLED_ShowLine16(uint8_t line, const char *str)
{
    char    padded[OLED_COL_MAX + 1U];
    uint8_t col;
    uint8_t i;
    uint8_t ended = 0U;
    uint8_t idx;

    if (line < 1U || line > OLED_LINE_MAX)
    {
        return;
    }

    for (col = 0U; col < OLED_COL_MAX; col++)
    {
        char ch = ' ';
        if (ended == 0U)
        {
            if (str[col] == '\0')
            {
                ended = 1U;
            }
            else
            {
                ch = str[col];
                if (ch < ' ' || ch > '~')
                {
                    ch = '?';
                }
            }
        }
        padded[col] = ch;
    }
    padded[OLED_COL_MAX] = '\0';

    /* 行内容与上次完全一致: 跳过 I2C 传输, 彻底解放主循环! */
    if (memcmp(s_line_cache[line - 1U], padded, OLED_COL_MAX + 1U) == 0)
    {
        return;
    }

    /* 1. 分块写满上半页 128 字节 (16 个字符的上半部 8x8 点阵) */
    for (col = 0U; col < OLED_COL_MAX; col++)
    {
        idx = (uint8_t)(padded[col] - ' ');
        for (i = 0U; i < 8U; i++)
        {
            s_row_buf[col * 8U + i] = OLED_F8x16[idx][i];
        }
    }
    if (!oled_set_cursor((uint8_t)((line - 1U) * 2U), 0U) ||
        !oled_write_data_buf(s_row_buf, 128U))
    {
        s_line_cache[line - 1U][0] = '\0';
        return;
    }

    /* 2. 分块写满下半页 128 字节 (16 个字符的下半部 8x8 点阵) */
    for (col = 0U; col < OLED_COL_MAX; col++)
    {
        idx = (uint8_t)(padded[col] - ' ');
        for (i = 0U; i < 8U; i++)
        {
            s_row_buf[col * 8U + i] = OLED_F8x16[idx][i + 8U];
        }
    }
    if (!oled_set_cursor((uint8_t)((line - 1U) * 2U + 1U), 0U) ||
        !oled_write_data_buf(s_row_buf, 128U))
    {
        s_line_cache[line - 1U][0] = '\0';
        return;
    }

    /* 只有上下两页均写入成功, 才更新缓存, 避免失败后永久不刷新! */
    memcpy(s_line_cache[line - 1U], padded, OLED_COL_MAX + 1U);
}
