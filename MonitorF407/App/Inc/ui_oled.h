#ifndef __UI_OLED_H
#define __UI_OLED_H

#include "main.h"
#include "storage.h"
#include "control.h"

/* =====================================================================
 * 3 页面 OLED 智能监控 + 实时空调遥控器界面编号
 * ===================================================================== */
#define UI_PAGE_MONITOR         0U      /* 第 0 页: 主监护仪表盘 (体征/温湿/光照/状态) */
#define UI_PAGE_REMOTE          1U      /* 第 1 页: 空调实时遥控器 (调温/切冷热关) */
#define UI_PAGE_SETTING         2U      /* 第 2 页: 系统与品牌设置 (品牌/基准温度/日志) */
#define UI_PAGE_COUNT           3U

/* 遥控页面连续调温防连发延时: 每次点按 +/- 立即刷屏, 停手 500ms 后只发 1 帧红外 */
#define UI_REMOTE_SETTLE_MS     500U
/* 红外学习成功弹窗持续显示时间 (ms) */
#define UI_LEARN_POPUP_MS       1200U
/* 常态数据刷新周期 (ms, 不调 OLED_Clear 全程无闪烁) */
#define UI_REFRESH_PERIOD_MS    250U

/* =====================================================================
 * 对外接口函数
 * ===================================================================== */

/* 上电初始化界面状态并绘制首帧 */
void UI_Init(SysConfig_t *cfg);

/* 外部(如串口命令 PAGE <0-2>)切换显示页面 */
void UI_SetPage(uint8_t page);

/* 进入红外自学习弹窗模式 (slot: 1~8) */
void UI_StartLearn(uint8_t slot);

/* 红外自学习录码完成后调用: 弹出 1.2 秒 "SAVED!" 提示 */
void UI_FinishLearn(uint8_t slot, uint16_t pulses);

/* 查询当前是否正在等待红外学习 (返回 0=未在学习, 1~8=等待录入的目标槽位) */
uint8_t UI_GetLearnSlot(void);

/* 刷新 8 个红外槽位的已录/空位状态位图缓存 (在串口 CLEARIR / 上电 / 录码后调用) */
void UI_RefreshSlotCache(void);

/* 非阻塞主节拍: 处理 4 按键事件、遥控 500ms 延时发码、以及 OLED 无闪烁局部刷新 */
void UI_Tick(SysConfig_t *cfg, EnvInput_t *env, VitalsInput_t *vitals);

#endif
