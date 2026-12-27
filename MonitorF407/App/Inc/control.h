#ifndef __CONTROL_H
#define __CONTROL_H

#include "main.h"
#include "storage.h"    /* 引入 SysConfig_t 和 LogRecord_t */

/* =====================================================================
 * 空调运行状态与红外发码模式宏定义
 * ===================================================================== */
#define AC_STATE_OFF        0U      /* 空调关闭 */
#define AC_STATE_COOL       1U      /* 空调制冷中 */
#define AC_STATE_HEAT       2U      /* 空调制热中 */

#define AC_BRAND_GREE       0U      /* 标准协议: 格力 (279脉冲双子帧) */
#define AC_BRAND_MIDEA      1U      /* 标准协议: 美的 (R05D) */
#define AC_BRAND_LRN1       2U      /* 自学习品牌组 1: 映射 W25Q64 Slot 1(冷)/2(热)/3(关) */
#define AC_BRAND_LRN2       3U      /* 自学习品牌组 2: 映射 W25Q64 Slot 4(冷)/5(热)/6(关) */
#define AC_BRAND_LEARN      AC_BRAND_LRN1   /* 兼容旧宏名 */

#define CTRL_HOLD_OFF_SEC   60U     /* 温度达标后连续保持 60 秒再发关机, 防频繁启停 */

/* =====================================================================
 * 输入数据结构 (以后第 15 周与成员 A 合体时, 直接由 A 填充这两个结构体!)
 * ===================================================================== */

/* 微环境输入 (温湿度将来由成员 A 的 DHT20 填入, 光照由你自己的 BH1750 实时填入!) */
typedef struct
{
    int16_t  temp_x10;      /* 当前室温×10 (如 245 = 24.5℃) */
    uint16_t humi_x10;      /* 当前湿度×10 (如 550 = 55.0%) */
    uint16_t lux;           /* 当前光照强度 (lx, 来自你的 BH1750) */
    uint8_t  valid, lux_valid, time_valid;
    uint8_t  is_night;      /* 昼夜标志: 1=夜间关灯(<15 lx), 0=白天 */
} EnvInput_t;

/* 生命体征输入 (将来由成员 A 的 MAX30102 滤波后填入, 单测时可模拟输入) */
typedef struct
{
    uint8_t  finger_on;     /* 手指在位标志: 1=已佩戴, 0=未佩戴(防假警!) */
    uint8_t  hr;            /* 心率 (bpm) */
    uint8_t  spo2;          /* 血氧 (%) */
} VitalsInput_t;

/* 闭环大脑当前运行状态 (方便 OLED 显示、串口打印和 OneNET 上报) */
typedef struct
{
    uint8_t  scene_id;      /* 当前命中的联动场景编号: 1 ~ 6 */
    int16_t  t_set_x10;     /* 动态计算出的目标温度×10 (如 265 = 26.5℃) */
    uint8_t  ac_state;      /* 当前空调状态: AC_STATE_OFF / COOL / HEAT */
    uint8_t  alarm_lvl;     /* 当前报警等级: ALARM_NONE / WARN / CRIT */
    uint8_t  cool_locked;   /* 低血氧锁死禁止强冷标志: 1=锁定禁止制冷, 0=解锁 */
    uint8_t  hold_sec;      /* 达标保持防抖已累计秒数 (0~60) */
    uint8_t  use_learned;   /* 红外引擎选择: 0=优先标准协议动态发温, 1=优先W25Q64自学习槽位1~3 */
} ControlState_t;

/* 全局状态变量, 方便主程序和其他模块直接查看 */
extern ControlState_t g_ctrl;

/* 初始化闭环大脑状态 */
void Control_Init(void);

/* 切换红外模式 (0=标准协议动态控温, 1=优先自学习槽位1/2/3) */
void Control_SetUseLearned(uint8_t enable);

/* 获取空调品牌/模式显示名称 ("GREE" / "MIDEA" / "LRN1" / "LRN2") */
const char *Control_GetBrandName(uint8_t brand);

/* 计算指定自学习品牌组与空调动作对应的 W25Q64 槽位号 (1~6) */
uint8_t Control_GetLearnedSlot(uint8_t brand, uint8_t ac_action);

/* 按 GREE -> MIDEA -> LRN1 -> LRN2 -> GREE 顺序循环切换品牌并保存到 W25Q64 扇区 0 */
void Control_NextBrand(SysConfig_t *cfg);

/* 执行一次 6 场景闭环决策 (建议每 1~2 秒调用一次, 或串口发 SIM 指令时立即调用) */
void Control_Step(SysConfig_t *cfg, EnvInput_t *env, VitalsInput_t *vitals);

/* 手动/远程直接下发空调指令 (场景 6 人工接管时调用) */
void Control_ManualAction(SysConfig_t *cfg, uint8_t ac_action, uint8_t target_temp);

#endif
