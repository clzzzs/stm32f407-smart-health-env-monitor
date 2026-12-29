#ifndef __OLED_H
#define __OLED_H

#include "main.h"   /* 不写死 stm32f1xx_hal.h, 以后迁 F407VET6 一行不用改! */

/* =====================================================================
 * 0.96 寸 SSD1306 OLED (128x64) 硬件 I2C2 驱动参数
 *   - 7 位器件地址 = 0x3C, HAL 库要求左移 1 位传入 8 位地址 = 0x78
 *   - 与 BH1750 (0x46) 和队友 A 的 DHT20 (0x70) 共用 PB10(SCL)/PB11(SDA)
 * ===================================================================== */
#define OLED_I2C_ADDR       (0x3CU << 1)    /* 即 0x78 */

/* SSD1306 控制字节 (数据手册规定紧跟在器件地址后面):
 *   0x00 = 后面发的是"配置命令" (如清屏、设光标、开关显示)
 *   0x40 = 后面发的是"显存像素数据" (点亮屏幕的 8x16 点阵) */
#define OLED_CTRL_CMD       0x00U
#define OLED_CTRL_DATA      0x40U

/* 8x16 字符布局: 竖向 64 像素 / 16 = 4 行 (Line 1~4), 横向 128 像素 / 8 = 16 列 (Col 1~16) */
#define OLED_LINE_MAX       4U
#define OLED_COL_MAX        16U

/* =====================================================================
 * 对外提供的 4 个清爽接口
 * ===================================================================== */

/* 上电初始化 SSD1306 并清屏 */
void OLED_Init(void);

/* 整屏清黑 (提示: 平时局部刷新尽量不要调清屏, 用 16 字符整行覆盖才不闪烁!) */
void OLED_Clear(void);

/* 在指定行 (1~4) 和列 (1~16) 显示 1 个 8x16 ASCII 字符 */
void OLED_ShowChar(uint8_t line, uint8_t col, char ch);

/* 在指定行 (1~4) 和列 (1~16) 显示字符串 (超出第 16 列自动截断防错行) */
void OLED_ShowString(uint8_t line, uint8_t col, const char *str);

/* 整行无闪烁刷新: 自动用空格补齐到刚好 16 字符覆盖旧内容, 绝不残留旧尾巴! */
void OLED_ShowLine16(uint8_t line, const char *str);

/* 查询上次 I2C2 传输是否出错 (1=出错需恢复重初始化) / 清空行缓存强制重绘 */
uint8_t OLED_HasError(void);
void OLED_ResetCache(void);

#endif
