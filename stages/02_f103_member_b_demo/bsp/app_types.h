#ifndef __APP_TYPES_H
#define __APP_TYPES_H

#include <stdint.h>
#include <stdbool.h>

#define IR_MAX_PULSES       400U
#define SYS_CONFIG_MAGIC    0x5A5AU
#define IR_SLOT_MAGIC       0xA55AU
#define LOG_RECORD_MAGIC    0x5AA5U

/* 1. 生命体征数据 (第 15 周与成员 A 合体时接入) */
typedef struct {
    uint16_t heart_rate;     /* 心率 (bpm) */
    uint8_t  spo2;           /* 血氧 (%) */
    bool     finger_on;      /* 手指在位标志 */
    uint32_t timestamp;      /* 采样时间戳 */
} VitalsData_t;

/* 2. 微环境数据 */
typedef struct {
    float    temperature;    /* 室温 (℃) */
    float    humidity;       /* 湿度 (%RH) */
    uint16_t lux;            /* 光照强度 (Lux) */
    bool     is_night;       /* 夜间睡眠标志 */
} EnvData_t;

/* 3. 系统配置与掉电参数 (存 W25Q64 扇区 0) */
typedef struct {
    uint16_t magic;          /* 有效标志 SYS_CONFIG_MAGIC */
    uint16_t reserved;       /* 对齐填充 */
    float    t_base;         /* 基准目标温度 (默认 25.0℃) */
    uint16_t hr_high_th;     /* 心率上限报警阈值 (默认 110) */
    uint16_t hr_low_th;      /* 心率下限报警阈值 (默认 50) */
    uint8_t  spo2_low_th;    /* 血氧下限报警阈值 (默认 93%) */
    uint8_t  ctrl_mode;      /* 0:自动闭环模式, 1:手动远程模式 */
    uint16_t checksum;       /* 简单累加和校验 */
} SysConfig_t;

/* 4. 红外自学习槽位存储结构体 (存 W25Q64 扇区 1~8) */
typedef struct {
    uint16_t magic;                  /* 有效标志 IR_SLOT_MAGIC */
    uint16_t count;                  /* 脉宽采样点个数 (<= IR_MAX_PULSES) */
    uint16_t pulses[IR_MAX_PULSES];  /* 微秒级高低电平交替脉宽 */
    uint16_t checksum;               /* 简单累加和校验 */
} IrSlotData_t;

/* 5. 离线日志记录结构体 (严格 32 字节, 存 W25Q64 扇区 16~2047) */
typedef struct {
    uint32_t timestamp;      /* 0..3   (4B): 运行秒数 / RTC 时间戳 */
    int16_t  temp_x10;       /* 4..5   (2B): 温度 * 10 */
    uint16_t humi_x10;       /* 6..7   (2B): 湿度 * 10 */
    uint16_t lux;            /* 8..9   (2B): 光照 (Lux) */
    uint16_t hr;             /* 10..11 (2B): 心率 (bpm) */
    uint8_t  spo2;           /* 12     (1B): 血氧 (%) */
    uint8_t  alarm_lvl;      /* 13     (1B): 0正常 1环境预警 2体征危急 */
    uint8_t  ir_action;      /* 14     (1B): 触发的空调动作码 */
    uint8_t  uploaded;       /* 15     (1B): 0xFF未上传, 0x00已上传 (原地 1->0 改写) */
    uint32_t seq;            /* 16..19 (4B): 递增日志序号 */
    uint16_t magic;          /* 20..21 (2B): 有效日志魔数 LOG_RECORD_MAGIC */
    uint16_t checksum;       /* 22..23 (2B): 校验和 */
    uint8_t  reserved[8];    /* 24..31 (8B): 预留对齐至严格 32 字节 */
} LogRecord_t;

typedef char assert_log_record_size_32[(sizeof(LogRecord_t) == 32U) ? 1 : -1];

/* 6. 闭环控制状态结构体 */
typedef struct {
    uint8_t  scene_id;       /* 当前命中场景 1..6 */
    int16_t  t_set_x10;      /* 动态目标温度 * 10 */
    uint8_t  ac_state;       /* 0:关闭, 1:制冷, 2:制热 */
    uint8_t  alarm_lvl;      /* 0:无报警, 1:环境预警, 2:体征危急 */
    uint8_t  brand;          /* 0:格力标准协议, 1:美的标准协议 */
    uint8_t  hold_timer_s;   /* 温度达标后 60 秒关机防抖计时 */
    bool     cool_locked;    /* 低血氧锁死禁止强冷标志 */
} ControlState_t;

/* 串口打印统一接口（在 my_main.c 中实现） */
void Uart_Print(const char *str);

#endif /* __APP_TYPES_H */
