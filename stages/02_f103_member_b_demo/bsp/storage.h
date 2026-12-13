#ifndef __STORAGE_H
#define __STORAGE_H

#include "app_types.h"
#include "w25q64.h"

/* W25Q64 (8MB = 2048 个 4KB 扇区) 分区定义 */
#define STORAGE_CFG_SECTOR          0U
#define STORAGE_IR_SLOT_START       1U
#define STORAGE_IR_SLOT_COUNT       8U      /* 槽位 1~8 对应扇区 1~8 */
#define STORAGE_LOG_SECTOR_START    16U
#define STORAGE_LOG_SECTOR_COUNT    2032U   /* 扇区 16~2047 环形日志区 */
#define STORAGE_LOG_PER_SECTOR      (W25Q64_SECTOR_SIZE / sizeof(LogRecord_t))
#define STORAGE_LOG_TOTAL_SLOTS     (STORAGE_LOG_SECTOR_COUNT * STORAGE_LOG_PER_SECTOR)

uint16_t Storage_CalcChecksum(const uint8_t buf[], uint32_t len);
int Storage_Init(SysConfig_t *out_cfg);
void Storage_GetJEDECID(uint8_t id[3]);

int Storage_SaveConfig(const SysConfig_t *cfg);
int Storage_LoadConfig(SysConfig_t *cfg);

int Storage_SaveIrSlot(uint8_t slot, const uint16_t pulses[], uint16_t count);
int Storage_LoadIrSlot(uint8_t slot, uint16_t pulses[], uint16_t max_count, uint16_t *out_count);
uint16_t Storage_GetIrSlotCount(uint8_t slot);

int Storage_AppendLog(LogRecord_t *rec);
int Storage_SyncUnuploaded(uint32_t *synced_count);
void Storage_DumpCsv(void);
int Storage_ClearLogs(void);
void Storage_GetStats(uint32_t *total_logs, uint32_t *unuploaded_logs, uint32_t *next_idx);

#endif /* __STORAGE_H */
