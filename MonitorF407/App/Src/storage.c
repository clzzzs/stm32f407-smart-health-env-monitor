#include "hub.h"
#include "w25q64.h"
#include <stdio.h>
#include <string.h>

/* =====================================================================
 * 静态全局变量 (放在全局静态区, 不占函数栈空间, 防止栈溢出!)
 * ===================================================================== */
static IrSlot_t s_ir_buf;
static uint32_t cursor;               /* 806 字节红外读写中转缓存 */
static uint32_t s_log_write_idx  = 0;   /* 下一条日志要写到日志区的第几个槽位 */
static uint32_t s_log_last_seq   = 0;   /* 当前已保存的最大日志序号 */
static volatile uint32_t s_log_total      = 0;   /* 当前有效日志总条数 */
static volatile uint32_t s_log_unuploaded = 0;   /* 当前尚未上传(0xFF)的日志条数 */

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
        /* write only after an explicit change */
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
            if (rec.uploaded == 0xFFU && rec.reserved[7]==0xa3)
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
    /* 由最新写指针回退已保存条数，恢复断电前最老记录对应的环形读游标（模总容量回绕） */
    cursor=(s_log_write_idx+STORAGE_LOG_TOTAL_CAP-s_log_total)%STORAGE_LOG_TOTAL_CAP;
}

/* ---------------------------------------------------------------------
 * 四、扇区 16~2047: 环形日志追加、原地 0xFF->0x00 补传、CSV 导出
 * --------------------------------------------------------------------- */

/* 追加写入 1 条日志 */
static int recycle_sector(uint32_t addr);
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
        if (!recycle_sector(sec_addr)) return;
    }

    /* 写入前先读回目标 32 字节区域，确认 Flash 在线且目标槽位全部处于擦除态 0xFF */
    LogRecord_t check;
    unsigned j;
    W25Q64_ReadData(rec_addr,(uint8_t*)&check,sizeof(check));
    if(!W25Q64_Ready())return;
    for(j=0;j<sizeof(check);j++)if(((uint8_t*)&check)[j]!=0xff)return;
    s_log_last_seq++;
    rec->seq      = s_log_last_seq;
    rec->magic    = MAGIC_LOG_RECORD;
    /* 扩展字节 reserved[0..7] 由集成层填写（含状态位、场景号、目标温度及 0xA3 版本标记） */
    rec->checksum = calc_sum16((uint8_t *)rec, 28);
    rec->uploaded = 0xFFU;      /* 初始为 0xFF, 代表尚未上传云端 */
    rec->pad      = 0xFFU;

    /* 写入 32 字节到 Flash */
    W25Q64_WriteData(rec_addr, (uint8_t *)rec, sizeof(LogRecord_t));
		

    /* 写后立即回读校验：魔数、累加和及全部字节一致才推进环形写指针与计数，否则回滚序号 */
    W25Q64_ReadData(rec_addr,(uint8_t*)&check,sizeof(check));
    if(!is_valid_log(&check) || memcmp(&check,rec,sizeof(check))){rec->seq=0;--s_log_last_seq;return;}
    s_log_write_idx = (s_log_write_idx + 1U) % STORAGE_LOG_TOTAL_CAP;
    s_log_total++;
    s_log_unuploaded++;
}

/* ---------------------------------------------------------------------
 * 五、断网缓存查询、原地 0xFF->0x00 补传确认与扇区回收
 *     由单一存储任务独占维护环形索引；仅补传带 0xA3 新格式标记的记录，
 *     并在收到 MQTT PUBACK 与平台 code 200 双确认后才执行原地写零。
 * --------------------------------------------------------------------- */

/* 环形逻辑下标 pos (0 ~ STORAGE_LOG_TOTAL_CAP-1) 换算为 Flash 物理字节地址 */
static uint32_t log_addr(uint32_t pos)
{
    return sector_to_addr(STORAGE_LOG_START_SEC) + pos * sizeof(LogRecord_t);
}

/* 读取指定逻辑槽位并校验记录完整性（返回 1=有效，0=空白或损坏） */
static int read_pos(uint32_t pos, LogRecord_t *r)
{
    W25Q64_ReadData(log_addr(pos),(uint8_t*)r,sizeof(*r));
    return is_valid_log(r);
}

/* 查询当前有效日志总条数 */
uint32_t Storage_GetLogTotal(void){return s_log_total;}

/* 查询当前尚未收到云端确认的待补传日志条数 */
uint32_t Storage_GetLogUnuploaded(void){return s_log_unuploaded;}

/* 按“从最老到最新”的逻辑顺序读取第 idx 条日志（供 DUMP 导出 CSV 使用） */
int Storage_At(uint32_t idx, LogRecord_t *out)
{
    return idx<s_log_total && read_pos((s_log_write_idx+STORAGE_LOG_TOTAL_CAP-s_log_total+idx)%STORAGE_LOG_TOTAL_CAP,out);
}

/* 从当前读游标开始查找下一条待补传的新版记录（单次最多探测 128 条避免阻塞任务） */
int Storage_Peek(LogRecord_t *out)
{
    unsigned i;
    if(!s_log_unuploaded)return 0;
    for(i=0;i<128;i++){
        /* uploaded==0xFF 表示未上传，reserved[7]==0xA3 表示新版带有效标志记录 */
        if(read_pos(cursor,out)&&out->uploaded==0xff&&out->reserved[7]==0xa3)return 1;
        cursor=(cursor+1)%STORAGE_LOG_TOTAL_CAP;
    }
    return 0;
}

/* 云端确认回调：核对序号匹配后，原地向偏移 30 字节写入 0x00（免擦除 4 KB 扇区） */
void Storage_Ack(uint32_t seq)
{
    LogRecord_t r;
    uint8_t ok=0;
    if(!read_pos(cursor,&r)||r.seq!=seq||r.uploaded!=0xff)return;
    W25Q64_WriteData(log_addr(cursor)+30,&ok,1);
    /* 回读确认偏移 30 字节已成功翻转为 0x00，再推进游标并递减待传计数 */
    if(read_pos(cursor,&r)&&r.uploaded==0){
        cursor=(cursor+1)%STORAGE_LOG_TOTAL_CAP;
        if(s_log_unuploaded)s_log_unuploaded--;
    }
}

/* 4 KB 日志扇区回收：统计待覆盖扇区中的有效/待传条数，检查全空白或整扇区擦除并扣减统计 */
static int recycle_sector(uint32_t addr)
{
    LogRecord_t r;
    unsigned i,j,valid=0,pending=0;
    for(i=0;i<128;i++){
        W25Q64_ReadData(addr+i*sizeof(r),(uint8_t*)&r,sizeof(r));
        if(is_valid_log(&r)){
            ++valid;
            if(r.uploaded==0xff && r.reserved[7]==0xa3)++pending;
        }else{
            /* 若非有效记录区域含有非 0xFF 残缺字节，则中止回收防止误覆盖未知数据 */
            for(j=0;j<sizeof(r);j++)if(((uint8_t*)&r)[j]!=0xff)return 0;
        }
    }
    if(valid){
        if(valid>s_log_total || pending>s_log_unuploaded)return 0;
        W25Q64_EraseSector(addr);
        if(!W25Q64_Ready())return 0;
        s_log_total-=valid;
        s_log_unuploaded-=pending;
    }
    return W25Q64_Ready();
}
