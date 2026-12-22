#include "storage.h"
#include "w25q64.h"
#include <stdio.h>
#include <string.h>

/* =====================================================================
 * 静态全局变量 (放在全局静态区, 不占函数栈空间, 防止栈溢出!)
 * ===================================================================== */
static IrSlot_t s_ir_buf;               /* 806 字节红外读写中转缓存 */
static uint32_t s_log_write_idx  = 0;   /* 下一条日志要写到日志区的第几个槽位 */
static uint32_t s_log_last_seq   = 0;   /* 当前已保存的最大日志序号 */
static uint32_t s_log_total      = 0;   /* 当前有效日志总条数 */
static uint32_t s_log_unuploaded = 0;   /* 当前尚未上传(0xFF)的日志条数 */

/* ---------------------------------------------------------------------
 * 内部辅助函数
 * --------------------------------------------------------------------- */

/* 扇区号 -> 字节首地址 (每个扇区 4096 字节) */
static uint32_t sector_to_addr(uint32_t sector)
{
    return sector * W25Q_SECTOR_SIZE;
}


/* 简单 16 位累加和校验: 把 buf 里的每个字节加起来, 取低 16 位
 * 优点: 逻辑一眼看懂, 算得极快, 足以发现断电残缺或空白 0xFF 数据 */
static uint16_t calc_sum16(uint8_t *buf, uint32_t len)
{
    uint32_t sum = 0;
    uint32_t i;
    for (i = 0; i < len; i++)
    {
        sum += buf[i];
    }
    return (uint16_t)(sum & 0xFFFFU);
}

/* 判断一条 32 字节日志是不是有效记录 (1=有效, 0=空白或损坏) */
static uint8_t is_valid_log(LogRecord_t *rec)
{
    uint16_t sum;
    if (rec->magic != MAGIC_LOG_RECORD || rec->seq == 0 || rec->seq == 0xFFFFFFFFU)
    {
        return 0;
    }
    /* 只校验前 28 字节 (0..27), 不包含偏移 30 的 uploaded 字节! */
    sum = calc_sum16((uint8_t *)rec, 28);
    return (sum == rec->checksum) ? 1 : 0;
}

/* 填入出厂默认配置参数 */
static void fill_default_config(SysConfig_t *cfg)
{
    memset(cfg, 0, sizeof(SysConfig_t));
    cfg->magic      = MAGIC_SYS_CONFIG;
    cfg->t_base_x10 = 250;  /* 默认基准温度 25.0℃ */
    cfg->hr_high    = 110;  /* 心率上限 110 bpm */
    cfg->hr_low     = 50;   /* 心率下限 50 bpm */
    cfg->spo2_low   = 93;   /* 血氧下限 93 % */
    cfg->ac_brand   = 0;    /* 默认格力协议 */
    cfg->ctrl_mode  = 0;    /* 默认自动闭环模式 */
}

/* ---------------------------------------------------------------------
 * 一、扇区 0: 系统配置存取
 * --------------------------------------------------------------------- */

/* 保存配置到扇区 0: 算校验和 -> 擦除扇区0 -> 写入 16 字节 */
void Storage_SaveConfig(SysConfig_t *cfg)
{
    cfg->magic    = MAGIC_SYS_CONFIG;
    /* SysConfig_t 共 16 字节, 前 14 字节是数据, 最后 2 字节是 checksum */
    cfg->checksum = calc_sum16((uint8_t *)cfg, 14);

    W25Q64_EraseSector(sector_to_addr(STORAGE_CFG_SECTOR));
    W25Q64_WriteData(sector_to_addr(STORAGE_CFG_SECTOR), (uint8_t *)cfg, sizeof(SysConfig_t));
}

/* 从扇区 0 读取配置并验证魔数与校验和 (返回 1=有效, 0=无效) */
uint8_t Storage_LoadConfig(SysConfig_t *cfg)
{
    SysConfig_t tmp;
    uint16_t sum;

    W25Q64_ReadData(sector_to_addr(STORAGE_CFG_SECTOR), (uint8_t *)&tmp, sizeof(SysConfig_t));

    if (tmp.magic != MAGIC_SYS_CONFIG)
    {
        return 0;
    }
    sum = calc_sum16((uint8_t *)&tmp, 14);
    if (sum != tmp.checksum)
    {
        return 0;
    }

    *cfg = tmp;
    return 1;
}

/* ---------------------------------------------------------------------
 * 二、扇区 1~8: 8 个红外自学习槽位存取
 * --------------------------------------------------------------------- */

/* 保存红外脉宽数组到槽位 slot (1~8) */
void Storage_SaveIrSlot(uint8_t slot, uint16_t pulses[], uint16_t count)
{
    uint32_t addr;
    uint16_t i;

    if (slot < 1 || slot > STORAGE_IR_SLOT_MAX || count == 0 || count > IR_MAX_PULSES)
    {
        return;
    }

    /* 先把中转结构体清空为 0xFF, 再逐项填好数据 */
    memset(&s_ir_buf, 0xFF, sizeof(IrSlot_t));
    s_ir_buf.magic = MAGIC_IR_SLOT;
    s_ir_buf.count = count;
    for (i = 0; i < count; i++)
    {
        s_ir_buf.pulses[i] = pulses[i];
    }
    /* IrSlot_t 共 806 字节, 前 804 字节参与累加和校验 */
    s_ir_buf.checksum = calc_sum16((uint8_t *)&s_ir_buf, sizeof(IrSlot_t) - 2);

    /* 槽位 1 -> 扇区 1, 槽位 2 -> 扇区 2 ... 擦除对应扇区后写入 */
    addr = sector_to_addr(STORAGE_IR_START_SEC + (slot - 1));
    W25Q64_EraseSector(addr);
    W25Q64_WriteData(addr, (uint8_t *)&s_ir_buf, sizeof(IrSlot_t));
}

/* 读取红外槽位 slot (1~8), 返回实际点数 (0 表示该槽位未录码或数据损坏) */
uint16_t Storage_LoadIrSlot(uint8_t slot, uint16_t pulses[], uint16_t max_count)
{
    uint32_t addr;
    uint16_t sum;
    uint16_t i;
    uint16_t copy_n;

    if (slot < 1 || slot > STORAGE_IR_SLOT_MAX)
    {
        return 0;
    }

    addr = sector_to_addr(STORAGE_IR_START_SEC + (slot - 1));
    W25Q64_ReadData(addr, (uint8_t *)&s_ir_buf, sizeof(IrSlot_t));

    if (s_ir_buf.magic != MAGIC_IR_SLOT || s_ir_buf.count == 0 || s_ir_buf.count > IR_MAX_PULSES)
    {
        return 0;
    }
    sum = calc_sum16((uint8_t *)&s_ir_buf, sizeof(IrSlot_t) - 2);
    if (sum != s_ir_buf.checksum)
    {
        return 0;
    }

    /* 校验通过, 把脉宽拷给调用者 (如果调用者只想查点数传 max_count=0 则跳过拷贝) */
    copy_n = (s_ir_buf.count < max_count) ? s_ir_buf.count : max_count;
    for (i = 0; i < copy_n; i++)
    {
        pulses[i] = s_ir_buf.pulses[i];
    }
    return s_ir_buf.count;
}

void Storage_ClearIrSlot(uint8_t slot)
{
    if (slot < 1U || slot > STORAGE_IR_SLOT_MAX)
    {
        return;
    }
    W25Q64_EraseSector(sector_to_addr(STORAGE_IR_START_SEC + (uint32_t)(slot - 1U)));
}

uint8_t Storage_IsIrSlotValid(uint8_t slot)
{
    return (Storage_LoadIrSlot(slot, NULL, 0U) >= 20U) ? 1U : 0U;
}

/* ---------------------------------------------------------------------
 * 三、上电初始化: 恢复配置 + 快速扫描日志区找回断电前的续写位置
 * --------------------------------------------------------------------- */
void Storage_Init(SysConfig_t *cfg)
{
    uint32_t sec;
    uint32_t slot;
    LogRecord_t rec;

    s_log_write_idx  = 0;
    s_log_last_seq   = 0;
    s_log_total      = 0;
    s_log_unuploaded = 0;

    /* 1. 读扇区 0 配置; 如果第一次用还没有效配置, 自动写入默认值 */
    if (Storage_LoadConfig(cfg) == 0)
    {
        fill_default_config(cfg);
        Storage_SaveConfig(cfg);
    }

    /* 2. 快速扫描扇区 16~2047:
     *    提速技巧: 先只读每个扇区的第 0 条记录!
     *    如果第 0 条都是无效(空白扇区), 直接跳过整个扇区(省掉 127 次读取),
     *    2032 个扇区扫完只需要约 30 毫秒! */
    for (sec = 0; sec < STORAGE_LOG_SEC_COUNT; sec++)
    {
        uint32_t sec_addr = sector_to_addr(STORAGE_LOG_START_SEC + sec);
        W25Q64_ReadData(sec_addr, (uint8_t *)&rec, sizeof(LogRecord_t));

        if (is_valid_log(&rec) == 0)
        {
            continue;   /* 本扇区为空, 直接跳过 */
        }

        /* 本扇区有日志, 逐条扫描里面的 128 个位置 */
        for (slot = 0; slot < STORAGE_LOG_PER_SEC; slot++)
        {
            W25Q64_ReadData(sec_addr + slot * sizeof(LogRecord_t), (uint8_t *)&rec, sizeof(LogRecord_t));
            if (is_valid_log(&rec) == 0)
            {
                break;  /* 遇到空白位置说明本扇区后面都没写过, 提前结束 */
            }

            s_log_total++;
            if (rec.uploaded == 0xFFU)
            {
                s_log_unuploaded++;
            }

            /* 记下序号最大的一条, 它的下一个位置就是下次追加写入的起点! */
            if (rec.seq >= s_log_last_seq)
            {
                s_log_last_seq  = rec.seq;
                s_log_write_idx = (sec * STORAGE_LOG_PER_SEC + slot + 1U) % STORAGE_LOG_TOTAL_CAP;
            }
        }
    }
}

/* ---------------------------------------------------------------------
 * 四、扇区 16~2047: 环形日志追加、原地 0xFF->0x00 补传、CSV 导出
 * --------------------------------------------------------------------- */

/* 追加写入 1 条日志 */
void Storage_AppendLog(LogRecord_t *rec)
{
    /* 算出要写到第几个日志扇区, 以及该扇区内的第几条 (0~127) */
    uint32_t sec_offset  = s_log_write_idx / STORAGE_LOG_PER_SEC;
    uint32_t slot_in_sec = s_log_write_idx % STORAGE_LOG_PER_SEC;
    uint32_t sec_addr    = sector_to_addr(STORAGE_LOG_START_SEC + sec_offset);
    uint32_t rec_addr    = sec_addr + slot_in_sec * sizeof(LogRecord_t);

    /* 如果是某个扇区的第 0 条, 先擦除整块 4KB 扇区!
     * (这样不管是首次写入, 还是 26 万条写满后环形回绕覆盖最老扇区, 都自动保持干净!) */
    if (slot_in_sec == 0)
    {
        W25Q64_EraseSector(sec_addr);
    }

    /* 自动补全序号、魔数、校验和、未上传标记 0xFF */
    s_log_last_seq++;
    rec->seq      = s_log_last_seq;
    rec->magic    = MAGIC_LOG_RECORD;
    memset(rec->reserved, 0, sizeof(rec->reserved));
    rec->checksum = calc_sum16((uint8_t *)rec, 28);
    rec->uploaded = 0xFFU;      /* 初始为 0xFF, 代表尚未上传云端 */
    rec->pad      = 0xFFU;

    /* 写入 32 字节到 Flash */
    W25Q64_WriteData(rec_addr, (uint8_t *)rec, sizeof(LogRecord_t));
		

    /* 更新统计量与环形写指针 */
    s_log_write_idx = (s_log_write_idx + 1U) % STORAGE_LOG_TOTAL_CAP;
    s_log_total++;
    s_log_unuploaded++;
}

/* 断网续传补传: 找出所有 uploaded==0xFF 的记录, 原地改写成 0x00 (不擦除扇区!) */
uint32_t Storage_SyncLogs(void)
{
    uint32_t sec;
    uint32_t slot;
    uint32_t synced = 0;
    uint8_t  zero   = 0x00;
    LogRecord_t rec;

    for (sec = 0; sec < STORAGE_LOG_SEC_COUNT; sec++)
    {
        uint32_t sec_addr = sector_to_addr(STORAGE_LOG_START_SEC + sec);
        W25Q64_ReadData(sec_addr, (uint8_t *)&rec, sizeof(LogRecord_t));
        if (is_valid_log(&rec) == 0)
        {
            continue;
        }

        for (slot = 0; slot < STORAGE_LOG_PER_SEC; slot++)
        {
            uint32_t rec_addr = sec_addr + slot * sizeof(LogRecord_t);
            W25Q64_ReadData(rec_addr, (uint8_t *)&rec, sizeof(LogRecord_t));
            if (is_valid_log(&rec) == 0)
            {
                break;
            }

            if (rec.uploaded == 0xFFU)
            {
                /* 关键亮点: 只往偏移第 30 字节 (uploaded 字段) 写入 1 字节 0x00!
                 * 利用 Flash 1->0 特性, 无需擦除整个 4KB 扇区! */
                W25Q64_WriteData(rec_addr + 30U, &zero, 1);
                synced++;
                if (s_log_unuploaded > 0)
                {
                    s_log_unuploaded--;
                }
                printf("  -> Synced seq=%lu (T=%d.%dC, Lux=%u) marked 0xFF->0x00\r\n",
                       rec.seq, rec.temp_x10 / 10,
                       (rec.temp_x10 >= 0 ? rec.temp_x10 : -rec.temp_x10) % 10,
                       rec.lux);
            }
        }
    }
    return synced;
}

/* 通过串口一键导出标准 CSV 表格 (直接复制就能用 Excel 打开!)
 * 省栈技巧: 不用 printf("%f"), 把 280 拆成 280/10 和 280%10 打印成 28.0 */
void Storage_DumpCsv(void)
{
    uint32_t sec;
    uint32_t slot;
    LogRecord_t rec;

    printf("--- BEGIN CSV DUMP ---\r\n");
    printf("seq,time_s,temp_C,humi_pct,lux,hr,spo2,alarm,ir_act,uploaded\r\n");

    for (sec = 0; sec < STORAGE_LOG_SEC_COUNT; sec++)
    {
        uint32_t sec_addr = sector_to_addr(STORAGE_LOG_START_SEC + sec);
        W25Q64_ReadData(sec_addr, (uint8_t *)&rec, sizeof(LogRecord_t));
        if (is_valid_log(&rec) == 0)
        {
            continue;
        }

        for (slot = 0; slot < STORAGE_LOG_PER_SEC; slot++)
        {
            W25Q64_ReadData(sec_addr + slot * sizeof(LogRecord_t), (uint8_t *)&rec, sizeof(LogRecord_t));
            if (is_valid_log(&rec) == 0)
            {
                break;
            }

            printf("%lu,%lu,%d.%d,%u.%u,%u,%u,%u,%u,%u,%u\r\n",
                   rec.seq,
                   rec.timestamp_s,
                   rec.temp_x10 / 10,
                   (rec.temp_x10 >= 0 ? rec.temp_x10 : -rec.temp_x10) % 10,
                   rec.humi_x10 / 10,
                   rec.humi_x10 % 10,
                   rec.lux,
                   rec.hr,
                   rec.spo2,
                   rec.alarm_lvl,
                   rec.ir_action,
                   (rec.uploaded == 0x00U) ? 1U : 0U);
        }
    }
    printf("--- END CSV DUMP ---\r\n");
}

/* 快速清空日志: 只擦除实际存了日志的扇区 (秒级完成, 不傻擦 2032 个扇区) */
void Storage_ClearLogs(void)
{
    uint32_t sec;
    LogRecord_t rec;

    for (sec = 0; sec < STORAGE_LOG_SEC_COUNT; sec++)
    {
        uint32_t sec_addr = sector_to_addr(STORAGE_LOG_START_SEC + sec);
        W25Q64_ReadData(sec_addr, (uint8_t *)&rec, sizeof(LogRecord_t));
        if (is_valid_log(&rec) != 0)
        {
            W25Q64_EraseSector(sec_addr);
        }
    }

    s_log_write_idx  = 0;
    s_log_last_seq   = 0;
    s_log_total      = 0;
    s_log_unuploaded = 0;
}

uint32_t Storage_GetLogTotal(void)
{
    return s_log_total;
}

uint32_t Storage_GetLogUnuploaded(void)
{
    return s_log_unuploaded;
}

