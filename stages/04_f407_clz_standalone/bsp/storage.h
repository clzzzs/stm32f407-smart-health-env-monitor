#ifndef __STORAGE_H
#define __STORAGE_H

#include "main.h"

/* =====================================================================
 * 一、W25Q64 (8MB = 2048 个 4KB 扇区) 分区宏定义
 * ===================================================================== */
#define W25Q_SECTOR_SIZE        4096U   /* 每个扇区 4096 字节 (4KB) */

#define STORAGE_CFG_SECTOR      0U      /* 扇区 0: 存放系统配置 */
#define STORAGE_IR_START_SEC    1U      /* 扇区 1~8: 存放 8 个红外学习槽位 */
#define STORAGE_IR_SLOT_MAX     8U      /* 最多 8 个红外槽位 (编号 1~8) */
#define STORAGE_LOG_START_SEC   16U     /* 扇区 16~2047: 环形离线日志区 */
#define STORAGE_LOG_SEC_COUNT   2032U   /* 日志区总扇区数 (2048 - 16 = 2032) */

/* 每条日志固定 32 字节, 所以每个 4KB 扇区正好装 4096 / 32 = 128 条, 绝不跨扇区 */
#define STORAGE_LOG_PER_SEC     128U
/* 整个日志区总容量 = 2032 * 128 = 260,096 条 */
#define STORAGE_LOG_TOTAL_CAP   (STORAGE_LOG_SEC_COUNT * STORAGE_LOG_PER_SEC)

/* 有效数据"暗号"(魔数): 用来区分"我们存的有效数据"和"空白/损坏数据(0xFF)" */
#define MAGIC_SYS_CONFIG        0x5A5BU
#define MAGIC_IR_SLOT           0xA55AU
#define MAGIC_LOG_RECORD        0x55AAU

/* 单个红外槽位最多记录 400 个脉宽点 (格力空调约 139~279 个点, 400 绰绰有余) */
#define IR_MAX_PULSES           400U

/* =====================================================================
 * 二、3 个存储区对应的结构体 (全部按自然字节对齐设计, 没有任何隐藏填充缝隙)
 * ===================================================================== */

/* 1. 系统配置结构体 (总计 16 字节, 存于扇区 0) */
typedef struct
{
    uint16_t magic;         /* 偏移  0..1 : 魔数 0x5A5A */
    int16_t  t_base_x10;    /* 偏移  2..3 : 基准温度×10, 如 250 表示 25.0℃ (用整数省浮点) */
    uint8_t  hr_high;       /* 偏移  4    : 心率上限报警阈值 (默认 110 bpm) */
    uint8_t  hr_low;        /* 偏移  5    : 心率下限报警阈值 (默认 50 bpm) */
    uint8_t  spo2_low;      /* 偏移  6    : 血氧下限报警阈值 (默认 93 %) */
    uint8_t  ac_brand;      /* 偏移  7    : 标准空调协议品牌 (0=格力, 1=美的) */
    uint8_t  ctrl_mode;     /* 偏移  8    : 工作模式 (0=自动闭环, 1=手动接管) */
    uint8_t  reserved[5];   /* 偏移  9..13: 预留扩展字节, 补齐到 14 字节 */
    uint16_t checksum;      /* 偏移 14..15: 前 14 字节的 16 位累加和校验 */
} SysConfig_t;

/* 2. 红外自学习槽位结构体 (总计 806 字节, 存于扇区 1~8) */
typedef struct
{
    uint16_t magic;                 /* 偏移   0..1  : 魔数 0xA55A */
    uint16_t count;                 /* 偏移   2..3  : 实际录到的脉宽个数 */
    uint16_t pulses[IR_MAX_PULSES]; /* 偏移   4..803: 脉宽数组 (单位: 微秒 us) */
    uint16_t checksum;              /* 偏移 804..805: 前 804 字节的累加和校验 */
} IrSlot_t;

/* 3. 单条离线日志结构体 (严格固定 32 字节, 存于扇区 16~2047)
 * 关键巧思: uploaded 放在 checksum 后面!
 *          这样把 uploaded 从 0xFF 原地改写成 0x00 后, 前 28 字节的校验和依然有效! */
typedef struct
{
    uint32_t seq;           /* 偏移  0..3 : 递增日志序号 (1, 2, 3...) */
    uint32_t timestamp_s;   /* 偏移  4..7 : 开机运行秒数 / RTC 时间戳 */
    int16_t  temp_x10;      /* 偏移  8..9 : 室温×10 (如 280 表示 28.0℃) */
    uint16_t humi_x10;      /* 偏移 10..11: 湿度×10 (如 550 表示 55.0%) */
    uint16_t lux;           /* 偏移 12..13: 光照强度 (单位: lx) */
    uint16_t magic;         /* 偏移 14..15: 魔数 0x55AA */
    uint8_t  hr;            /* 偏移 16    : 心率 (bpm, 0 表示未佩戴) */
    uint8_t  spo2;          /* 偏移 17    : 血氧 (%, 0 表示未佩戴) */
    uint8_t  alarm_lvl;     /* 偏移 18    : 报警等级 (0=正常, 1=黄灯预警, 2=红灯危急) */
    uint8_t  ir_action;     /* 偏移 19    : 空调动作 (0=无, 1=制冷, 2=制热, 3=关机) */
    uint8_t  reserved[8];   /* 偏移 20..27: 预留字节 */
    uint16_t checksum;      /* 偏移 28..29: 前 28 字节(0..27)的累加和校验 */
    uint8_t  uploaded;      /* 偏移 30    : 上传标记: 0xFF=未上传, 0x00=已补传 */
    uint8_t  pad;           /* 偏移 31    : 凑齐 32 字节的对齐填充 (固定 0xFF) */
} LogRecord_t;

/* =====================================================================
 * 三、对外提供的分区存储接口函数
 * ===================================================================== */

/* 上电初始化: 加载扇区0配置(若无效则写默认值) + 快速扫描恢复断电前的日志位置 */
void Storage_Init(SysConfig_t *cfg);

/* 保存/读取 扇区0 系统配置 (Load 返回 1=成功, 0=无效) */
void    Storage_SaveConfig(SysConfig_t *cfg);
uint8_t Storage_LoadConfig(SysConfig_t *cfg);

/* 保存/读取 红外槽位 1~8 (Load 返回实际脉宽点数, 0 表示该槽位为空) */
void     Storage_SaveIrSlot(uint8_t slot, uint16_t pulses[], uint16_t count);
uint16_t Storage_LoadIrSlot(uint8_t slot, uint16_t pulses[], uint16_t max_count);

/* 擦除指定红外槽位 1~8 所在 4KB 扇区 / 查询槽位是否已存有效波形 (>=20 脉冲) */
void    Storage_ClearIrSlot(uint8_t slot);
uint8_t Storage_IsIrSlotValid(uint8_t slot);

/* 追加写入 1 条 32 字节日志到环形日志区 */
void Storage_AppendLog(LogRecord_t *rec);

/* 扫描所有未上传(0xFF)日志, 模拟补传并原地改写为 0x00, 返回本次补传条数 */
uint32_t Storage_SyncLogs(void);

/* 通过串口导出全部有效日志为标准 CSV 表格 */
void Storage_DumpCsv(void);

/* 清空所有已有日志的扇区 */
void Storage_ClearLogs(void);

/* 获取日志统计信息 (总条数、未上传条数、下一条写入位置) */
uint32_t Storage_GetLogTotal(void);
uint32_t Storage_GetLogUnuploaded(void);

#endif
