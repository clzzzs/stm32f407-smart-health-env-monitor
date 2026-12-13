#include "storage.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* 大缓存放在静态全局区，不占用栈空间 */
static IrSlotData_t s_ir_slot_buf;
static uint8_t      s_jedec_id[3]     = {0};
static uint32_t     s_log_write_idx   = 0U;
static uint32_t     s_log_last_seq    = 0U;
static uint32_t     s_log_valid_count = 0U;
static uint32_t     s_log_unuploaded  = 0U;
static uint8_t      s_storage_ready   = 0U;

static uint32_t sector_addr(uint32_t sector)
{
    return sector * W25Q64_SECTOR_SIZE;
}

/* 简单 16 位累加和校验（直观易懂） */
uint16_t Storage_CalcChecksum(const uint8_t buf[], uint32_t len)
{
    uint32_t sum = 0U;
    uint32_t i;

    for (i = 0U; i < len; i++) {
        sum += buf[i];
    }
    return (uint16_t)(sum & 0xFFFFU);
}

/* 计算日志校验和（跳过 uploaded 字段，确保原地改写为 0x00 后仍有效） */
static uint16_t calc_log_checksum(const LogRecord_t *rec)
{
    uint8_t buf[20];
    memcpy(&buf[0], rec, 15U);
    memcpy(&buf[15], &rec->seq, 4U);
    buf[19] = (uint8_t)(rec->magic & 0xFFU);
    return Storage_CalcChecksum(buf, sizeof(buf));
}

static bool is_valid_log(const LogRecord_t *rec)
{
    if (rec->magic != LOG_RECORD_MAGIC || rec->seq == 0xFFFFFFFFU || rec->seq == 0U) {
        return false;
    }
    return (rec->checksum == calc_log_checksum(rec));
}

static void set_default_config(SysConfig_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->magic       = SYS_CONFIG_MAGIC;
    cfg->t_base      = 25.0f;
    cfg->hr_high_th  = 110U;
    cfg->hr_low_th   = 50U;
    cfg->spo2_low_th = 93U;
    cfg->ctrl_mode   = 0U;
    cfg->checksum    = Storage_CalcChecksum((const uint8_t *)cfg, offsetof(SysConfig_t, checksum));
}

void Storage_GetJEDECID(uint8_t id[3])
{
    id[0] = s_jedec_id[0];
    id[1] = s_jedec_id[1];
    id[2] = s_jedec_id[2];
}

int Storage_LoadConfig(SysConfig_t *cfg)
{
    SysConfig_t tmp;
    uint16_t sum;

    W25Q64_ReadData(sector_addr(STORAGE_CFG_SECTOR), (uint8_t *)&tmp, sizeof(tmp));
    if (tmp.magic != SYS_CONFIG_MAGIC) {
        return -1;
    }
    sum = Storage_CalcChecksum((const uint8_t *)&tmp, offsetof(SysConfig_t, checksum));
    if (sum != tmp.checksum) {
        return -1;
    }
    *cfg = tmp;
    return 0;
}

int Storage_SaveConfig(const SysConfig_t *cfg)
{
    SysConfig_t tmp = *cfg;

    if (!s_storage_ready) {
        return -1;
    }
    tmp.magic    = SYS_CONFIG_MAGIC;
    tmp.reserved = 0U;
    tmp.checksum = Storage_CalcChecksum((const uint8_t *)&tmp, offsetof(SysConfig_t, checksum));

    if (W25Q64_SectorErase4K(sector_addr(STORAGE_CFG_SECTOR)) != 0) {
        return -1;
    }
    return W25Q64_WriteData(sector_addr(STORAGE_CFG_SECTOR), (const uint8_t *)&tmp, sizeof(tmp));
}

int Storage_Init(SysConfig_t *out_cfg)
{
    uint8_t sr1;
    uint32_t sec;
    LogRecord_t rec;

    s_storage_ready   = 0U;
    s_log_write_idx   = 0U;
    s_log_last_seq    = 0U;
    s_log_valid_count = 0U;
    s_log_unuploaded  = 0U;

    W25Q64_ReadJEDECID(s_jedec_id);
    if (s_jedec_id[0] == 0x00U || s_jedec_id[0] == 0xFFU || s_jedec_id[2] != 0x17U) {
        set_default_config(out_cfg);
        return -1;
    }

    sr1 = W25Q64_ReadSR1();
    if ((sr1 & 0x1CU) != 0U) {
        if (W25Q64_UnlockBlockProtect() != 0) {
            set_default_config(out_cfg);
            return -1;
        }
    }
    s_storage_ready = 1U;

    /* 恢复扇区 0 配置，初次使用则写入默认配置 */
    if (Storage_LoadConfig(out_cfg) != 0) {
        set_default_config(out_cfg);
        (void)Storage_SaveConfig(out_cfg);
    }

    /* 扫描日志扇区恢复断电前的写指针与统计信息 */
    for (sec = 0U; sec < STORAGE_LOG_SECTOR_COUNT; sec++) {
        uint32_t addr = sector_addr(STORAGE_LOG_SECTOR_START + sec);
        uint32_t slot;
        W25Q64_ReadData(addr, (uint8_t *)&rec, sizeof(rec));
        if (!is_valid_log(&rec)) {
            continue;
        }
        for (slot = 0U; slot < STORAGE_LOG_PER_SECTOR; slot++) {
            W25Q64_ReadData(addr + slot * sizeof(LogRecord_t), (uint8_t *)&rec, sizeof(rec));
            if (!is_valid_log(&rec)) {
                break;
            }
            s_log_valid_count++;
            if (rec.uploaded == 0xFFU) {
                s_log_unuploaded++;
            }
            if (rec.seq >= s_log_last_seq) {
                s_log_last_seq  = rec.seq;
                s_log_write_idx = (sec * STORAGE_LOG_PER_SECTOR + slot + 1U) % STORAGE_LOG_TOTAL_SLOTS;
            }
        }
    }
    return 0;
}

int Storage_SaveIrSlot(uint8_t slot, const uint16_t pulses[], uint16_t count)
{
    uint32_t addr;

    if (!s_storage_ready || slot < 1U || slot > STORAGE_IR_SLOT_COUNT ||
        count == 0U || count > IR_MAX_PULSES) {
        return -1;
    }

    memset(&s_ir_slot_buf, 0xFF, sizeof(s_ir_slot_buf));
    s_ir_slot_buf.magic = IR_SLOT_MAGIC;
    s_ir_slot_buf.count = count;
    memcpy(s_ir_slot_buf.pulses, pulses, count * sizeof(uint16_t));
    s_ir_slot_buf.checksum = Storage_CalcChecksum((const uint8_t *)&s_ir_slot_buf,
                                                offsetof(IrSlotData_t, checksum));

    addr = sector_addr(STORAGE_IR_SLOT_START + (uint32_t)(slot - 1U));
    if (W25Q64_SectorErase4K(addr) != 0) {
        return -1;
    }
    return W25Q64_WriteData(addr, (const uint8_t *)&s_ir_slot_buf, sizeof(s_ir_slot_buf));
}

int Storage_LoadIrSlot(uint8_t slot, uint16_t pulses[], uint16_t max_count, uint16_t *out_count)
{
    uint32_t addr;
    uint16_t sum;
    uint16_t copy_n;

    if (!s_storage_ready || slot < 1U || slot > STORAGE_IR_SLOT_COUNT) {
        return -1;
    }

    addr = sector_addr(STORAGE_IR_SLOT_START + (uint32_t)(slot - 1U));
    W25Q64_ReadData(addr, (uint8_t *)&s_ir_slot_buf, sizeof(s_ir_slot_buf));

    if (s_ir_slot_buf.magic != IR_SLOT_MAGIC ||
        s_ir_slot_buf.count == 0U ||
        s_ir_slot_buf.count > IR_MAX_PULSES) {
        return -1;
    }

    sum = Storage_CalcChecksum((const uint8_t *)&s_ir_slot_buf, offsetof(IrSlotData_t, checksum));
    if (sum != s_ir_slot_buf.checksum) {
        return -1;
    }

    *out_count = s_ir_slot_buf.count;
    if (pulses != NULL && max_count > 0U) {
        copy_n = (s_ir_slot_buf.count < max_count) ? s_ir_slot_buf.count : max_count;
        memcpy(pulses, s_ir_slot_buf.pulses, copy_n * sizeof(uint16_t));
    }
    return 0;
}

uint16_t Storage_GetIrSlotCount(uint8_t slot)
{
    uint16_t cnt = 0U;
    if (Storage_LoadIrSlot(slot, NULL, 0U, &cnt) == 0) {
        return cnt;
    }
    return 0U;
}

int Storage_AppendLog(LogRecord_t *rec)
{
    uint32_t sec_offset  = s_log_write_idx / STORAGE_LOG_PER_SECTOR;
    uint32_t slot_in_sec = s_log_write_idx % STORAGE_LOG_PER_SECTOR;
    uint32_t sec_addr    = sector_addr(STORAGE_LOG_SECTOR_START + sec_offset);
    uint32_t rec_addr    = sec_addr + slot_in_sec * sizeof(LogRecord_t);

    if (!s_storage_ready) {
        return -1;
    }

    if (slot_in_sec == 0U) {
        if (W25Q64_SectorErase4K(sec_addr) != 0) {
            return -1;
        }
    }

    rec->uploaded = 0xFFU;
    rec->seq      = ++s_log_last_seq;
    rec->magic    = LOG_RECORD_MAGIC;
    memset(rec->reserved, 0xFF, sizeof(rec->reserved));
    rec->checksum = calc_log_checksum(rec);

    if (W25Q64_WriteData(rec_addr, (const uint8_t *)rec, sizeof(LogRecord_t)) != 0) {
        return -1;
    }

    s_log_write_idx = (s_log_write_idx + 1U) % STORAGE_LOG_TOTAL_SLOTS;
    if (s_log_valid_count < STORAGE_LOG_TOTAL_SLOTS) {
        s_log_valid_count++;
    }
    s_log_unuploaded++;
    return 0;
}

int Storage_SyncUnuploaded(uint32_t *synced_count)
{
    uint32_t sec;
    uint32_t count = 0U;
    LogRecord_t rec;
    char msg[96];

    if (!s_storage_ready) {
        return -1;
    }

    for (sec = 0U; sec < STORAGE_LOG_SECTOR_COUNT; sec++) {
        uint32_t addr = sector_addr(STORAGE_LOG_SECTOR_START + sec);
        uint32_t slot;
        W25Q64_ReadData(addr, (uint8_t *)&rec, sizeof(rec));
        if (!is_valid_log(&rec)) {
            continue;
        }
        for (slot = 0U; slot < STORAGE_LOG_PER_SECTOR; slot++) {
            uint32_t rec_addr = addr + slot * sizeof(LogRecord_t);
            W25Q64_ReadData(rec_addr, (uint8_t *)&rec, sizeof(rec));
            if (!is_valid_log(&rec)) {
                break;
            }
            if (rec.uploaded == 0xFFU) {
                snprintf(msg, sizeof(msg),
                         "  -> Synced seq=%lu (temp=%d.%dC, lux=%u) marked 0xFF->0x00\r\n",
                         (unsigned long)rec.seq,
                         (int)(rec.temp_x10 / 10), (int)(rec.temp_x10 % 10),
                         (unsigned)rec.lux);
                Uart_Print(msg);
                if (W25Q64_WriteByte(rec_addr + offsetof(LogRecord_t, uploaded), 0x00U) != 0) {
                    return -1;
                }
                count++;
                if (s_log_unuploaded > 0U) {
                    s_log_unuploaded--;
                }
            }
        }
    }

    *synced_count = count;
    return 0;
}

void Storage_DumpCsv(void)
{
    uint32_t sec;
    LogRecord_t rec;
    char line[128];

    Uart_Print("seq,timestamp_s,temp_C,humi_pct,lux,hr_bpm,spo2_pct,alarm_lvl,ir_action,uploaded\r\n");

    for (sec = 0U; sec < STORAGE_LOG_SECTOR_COUNT; sec++) {
        uint32_t addr = sector_addr(STORAGE_LOG_SECTOR_START + sec);
        uint32_t slot;
        W25Q64_ReadData(addr, (uint8_t *)&rec, sizeof(rec));
        if (!is_valid_log(&rec)) {
            continue;
        }
        for (slot = 0U; slot < STORAGE_LOG_PER_SECTOR; slot++) {
            int16_t t_abs;
            W25Q64_ReadData(addr + slot * sizeof(LogRecord_t), (uint8_t *)&rec, sizeof(rec));
            if (!is_valid_log(&rec)) {
                break;
            }
            t_abs = (rec.temp_x10 < 0) ? (int16_t)(-rec.temp_x10) : rec.temp_x10;
            snprintf(line, sizeof(line),
                     "%lu,%lu,%s%d.%d,%u.%u,%u,%u,%u,%u,%u,%u\r\n",
                     (unsigned long)rec.seq,
                     (unsigned long)rec.timestamp,
                     (rec.temp_x10 < 0) ? "-" : "",
                     (int)(t_abs / 10), (int)(t_abs % 10),
                     (unsigned)(rec.humi_x10 / 10U), (unsigned)(rec.humi_x10 % 10U),
                     (unsigned)rec.lux,
                     (unsigned)rec.hr,
                     (unsigned)rec.spo2,
                     (unsigned)rec.alarm_lvl,
                     (unsigned)rec.ir_action,
                     (rec.uploaded == 0x00U) ? 1U : 0U);
            Uart_Print(line);
        }
    }
}

int Storage_ClearLogs(void)
{
    uint32_t sec;
    LogRecord_t rec;

    if (!s_storage_ready) {
        return -1;
    }

    for (sec = 0U; sec < STORAGE_LOG_SECTOR_COUNT; sec++) {
        uint32_t addr = sector_addr(STORAGE_LOG_SECTOR_START + sec);
        W25Q64_ReadData(addr, (uint8_t *)&rec, sizeof(rec));
        if (is_valid_log(&rec)) {
            if (W25Q64_SectorErase4K(addr) != 0) {
                return -1;
            }
        }
    }

    s_log_write_idx   = 0U;
    s_log_last_seq    = 0U;
    s_log_valid_count = 0U;
    s_log_unuploaded  = 0U;
    return 0;
}

void Storage_GetStats(uint32_t *total_logs, uint32_t *unuploaded_logs, uint32_t *next_idx)
{
    *total_logs      = s_log_valid_count;
    *unuploaded_logs = s_log_unuploaded;
    *next_idx        = s_log_write_idx;
}
