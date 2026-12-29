/**
 * @file    ui_oled.c
 * @brief   OLED 四界面本地交互状态机（主监护 / 空调遥控 / 系统设置 / 红外学习弹窗）
 *          与四按键配合实现页面切换、基准温度掉电保存、4 档品牌切换、
 *          连续调温 500 ms 停手防抖合并发码以及槽位有效状态位图提示。
 */
#include "ui_oled.h"
#include "oled.h"
#include "key.h"
#include "buzzer_led.h"
#include "hub.h"
#include "ir_rx.h"
#include "ir_tx.h"
#include <stdio.h>

/* =====================================================================
 * 内部 UI 状态变量
 * ===================================================================== */
static uint8_t  s_view              = UI_PAGE_MONITOR;  /* 当前所在页面: 0~2 */
static uint8_t  s_remote_mode       = AC_STATE_HEAT;    /* 遥控器当前模式: 制热/制冷/关机 */
static uint8_t  s_remote_temp       = 26U;              /* 遥控器当前温度: 16~30℃ */

static uint8_t  s_ir_pending        = 0U;               /* 1=正在等待停手 500ms 后发红外 */
static uint32_t s_ir_pending_tick   = 0U;               /* 延时发码时间戳 */

static uint8_t  s_learn_slot        = 0U;               /* 0=未学习, 1~8=等待录码的目标槽位 */
static uint8_t  s_learn_saved_popup = 0U;               /* 1=正在显示 "SAVED!" 成功弹窗 */
static uint8_t  s_learn_saved_slot  = 1U;               /* 刚存成功的槽位号 */
static uint16_t s_learn_saved_cnt   = 0U;               /* 刚存成功的脉宽数量 */
static uint32_t s_learn_msg_tick    = 0U;               /* 成功弹窗计时锚点 */

static uint32_t s_refresh_tick      = 0U;               /* OLED 常态刷新计时锚点 */
static uint8_t  s_dirty             = 1U;               /* 1=需要立即重绘当前页 */
static uint8_t  s_slot_mask         = 0U;               /* bit0..7 分别表示 Slot 1..8 是否已存有效波形 */

/* ---------------------------------------------------------------------
 * 内部辅助函数: 状态/槽位转短标签
 * --------------------------------------------------------------------- */
static const char *ac_mode_str(uint8_t mode)
{
    if (mode == AC_STATE_COOL) { return "COOL"; }
    if (mode == AC_STATE_HEAT) { return "HEAT"; }
    return "OFF ";
}

static const char *slot_name_str(uint8_t slot)
{
    switch (slot)
    {
        case 1U: return "L1-COOL";
        case 2U: return "L1-HEAT";
        case 3U: return "L1-OFF ";
        case 4U: return "L2-COOL";
        case 5U: return "L2-HEAT";
        case 6U: return "L2-OFF ";
        case 7U: return "USER-7 ";
        case 8U: return "USER-8 ";
        default: return "UNKNOWN";
    }
}

static uint8_t is_learned_brand(uint8_t brand)
{
    return ((brand == AC_BRAND_LRN1) || (brand == AC_BRAND_LRN2)) ? 1U : 0U;
}

/* ---------------------------------------------------------------------
 * 内部渲染函数: 每一行严格使用 Panel_Line() 满 16 字符覆盖, 零闪烁!
 * --------------------------------------------------------------------- */
static void render_learn_screen(void)
{
    char line[36];

    Panel_Line(1, "=== IR LEARN ===");

    if (s_learn_saved_popup == 1U)
    {
        snprintf(line, sizeof(line), "Slot [%u] %s", s_learn_saved_slot, s_learn_saved_cnt?"SAVED!":"FAILED");
        Panel_Line(2, line);

        snprintf(line, sizeof(line), "Pulses: %-4u    ", s_learn_saved_cnt);
        Panel_Line(3, line);

        Panel_Line(4, s_learn_saved_cnt ? "Stored in Flash " : "FLASH ERROR");
    }
    else
    {
        uint8_t ok = (uint8_t)((s_slot_mask & (1U << (s_learn_slot - 1U))) != 0U);
        snprintf(line, sizeof(line), "S%u:%s [%s]",
                 s_learn_slot, slot_name_str(s_learn_slot), ok ? "OK" : "--");
        Panel_Line(2, line);

        Panel_Line(3, "Aim remote->PA0 ");
        Panel_Line(4, "+/-Slot MENU:Out");
    }
}

static void render_page_monitor(SysConfig_t *cfg, EnvInput_t *env, VitalsInput_t *vitals)
{
    char line[36];
    int16_t t_abs;
    int16_t set_abs;
    const char *status_tag;

    /* 第 1 行: 心率与血氧 (未佩戴手指时显示 --- 避免假数据误导) */
    char hr[5]="---",o2[5]="---";
    if(vitals->finger_on && vitals->hr)snprintf(hr,sizeof(hr),"%03u",vitals->hr);
    if(vitals->finger_on && vitals->spo2)snprintf(o2,sizeof(o2),"%03u",vitals->spo2);
    snprintf(line,sizeof(line),"HR:%s O2:%s%%",hr,o2);
    Panel_Line(1, line);

    /* 第 2 行: 实时温湿度 (来自 DHT20, 离线时明确显示 --.-) */
    if (env->valid == 1U)
    {
        t_abs = (env->temp_x10 >= 0) ? env->temp_x10 : (int16_t)(-env->temp_x10);
        snprintf(line, sizeof(line), "T:%s%2d.%dC H:%2u.%u%%",
                 (env->temp_x10 < 0) ? "-" : "",
                 t_abs / 10, t_abs % 10,
                 env->humi_x10 / 10U, env->humi_x10 % 10U);
    }
    else
    {
        snprintf(line, sizeof(line), "T:--.-C  H:--.-%%");
    }
    Panel_Line(2, line);

    /* 第 3 行: 目标温度与昼夜标志 (来自 BH1750) */
    set_abs = (g_ctrl.t_set_x10 >= 0) ? g_ctrl.t_set_x10 : (int16_t)(-g_ctrl.t_set_x10);
    snprintf(line, sizeof(line), "Set:%2d.%dC  %s",
             set_abs / 10, set_abs % 10,
             (!env->time_valid || !env->lux_valid)?"--":(env->is_night ? "NIGHT" : "DAY  "));
    Panel_Line(3, line);

    /* 第 4 行: 场景号 + 空调当前状态 + 报警/手动状态标签 */
    if (cfg->ctrl_mode == 1U)
    {
        status_tag = "MAN ";
    }
    else if (g_ctrl.alarm_lvl == ALARM_CRIT)
    {
        status_tag = "CRIT";
    }
    else if (g_ctrl.alarm_lvl == ALARM_WARN)
    {
        status_tag = "WARN";
    }
    else
    {
        status_tag = "OK  ";
    }
    snprintf(line, sizeof(line), "S%u AC:%s  %s",
             g_ctrl.scene_id, ac_mode_str(g_ctrl.ac_state), status_tag);
    Panel_Line(4, line);
}

static void render_page_remote(SysConfig_t *cfg)
{
    char line[36];
    const char *on_tag = (s_remote_mode == AC_STATE_OFF) ? "[OFF]" : "[ON ]";

    /* 第 1 行: 页面标题 + 当前空调品牌/自学习模式 */
    snprintf(line, sizeof(line), "[REMOTE]   %-5s",
             Control_GetBrandName(cfg->ac_brand));
    Panel_Line(1, line);

    /* 第 2 行: 当前模式与开关状态 */
    snprintf(line, sizeof(line), "Mode:%s  %s",
             ac_mode_str(s_remote_mode), on_tag);
    Panel_Line(2, line);

    /* 第 3 行: 标准协议显示目标温度; LRN1/LRN2 模式显示对应槽位与是否已录防呆提示 */
    if (is_learned_brand(cfg->ac_brand) == 1U)
    {
        uint8_t slot  = Control_GetLearnedSlot(cfg->ac_brand, s_remote_mode);
        uint8_t valid = (uint8_t)((s_slot_mask & (1U << (slot - 1U))) != 0U);
        snprintf(line, sizeof(line), "Slot:S%u [%s",
                 slot, (valid != 0U) ? "OK]   " : "EMPTY]");
    }
    else
    {
        snprintf(line, sizeof(line), "Temp:   %2u C  %c ",
                 s_remote_temp, (s_ir_pending == 1U) ? '*' : ' ');
    }
    Panel_Line(3, line);

    /* 第 4 行: 自动/手动接管状态 */
    snprintf(line, sizeof(line), "Ctrl:%-11s",
             (cfg->ctrl_mode == 1U) ? "MANUAL" : (Hub_AutoEnabled()?"AUTO":"IR LOCK"));
    Panel_Line(4, line);
}

static void render_page_setting(SysConfig_t *cfg, EnvInput_t *env)
{
    char line[36];
    char lux_disp[7]="---";
    if(env->lux_valid)snprintf(lux_disp,sizeof(lux_disp),"%u",env->lux);
    char brand_tag[10];

    /* 第 1 行: 设置页标题 */
    Panel_Line(1, live_diag.mqtt&&live_diag.reply==200 ? "OneNET OK   CFG" : (live_diag.mqtt?"MQTT OK     CFG":"LOCAL       CFG"));

    /* 第 2 行: 当前空调品牌 (OK 键循环切换 GREE/MIDEA/LEARN) */
    snprintf(brand_tag, sizeof(brand_tag), ">%s<",
             Control_GetBrandName(cfg->ac_brand));
    snprintf(line, sizeof(line), "Brand: %-9s", brand_tag);
    Panel_Line(2, line);

    /* 第 3 行: 基准温度 + 实时光照强度 (lx) */
    snprintf(line, sizeof(line), "B:%2d.%d L:%s",
             cfg->t_base_x10 / 10, cfg->t_base_x10 % 10, lux_disp);
    Panel_Line(3, line);

    /* 第 4 行: W25Q64 日志总条数 / 未上传条数 */
    snprintf(line, sizeof(line), "Log:%04lu  Un:%03lu",
             (unsigned long)Storage_GetLogTotal(),
             (unsigned long)Storage_GetLogUnuploaded());
    Panel_Line(4, line);
}

/* ---------------------------------------------------------------------
 * 内部函数: 处理 4 个独立按键的短按与长按事件
 * --------------------------------------------------------------------- */
static void handle_keys(SysConfig_t *cfg)
{
    /* 1. SW1 (MENU) 短按: 学习态退出学习, 正常态循环切换 3 个页面 */
    if (Key_GetShort(KEY_MENU) == 1U)
    {
        if ((s_learn_slot != 0U) || (s_learn_saved_popup == 1U))
        {
            s_learn_slot        = 0U;
            s_learn_saved_popup = 0U;
            BuzzerLed_SetLearnMode(0U);
            Panel_Clear();
            BuzzerLed_BeepOnce();
            (void)0;
        }
        else
        {
            s_ir_pending=0;
            s_view = (uint8_t)((s_view + 1U) % UI_PAGE_COUNT);
            Panel_Clear();
            BuzzerLed_BeepOnce();
        }
        s_dirty = 1U;
    }

    /* 2. SW2 (PLUS) 长按: 全局进入红外自学习模式 (按当前品牌自动定位 LRN1->S1 / LRN2->S4) */
    if (Key_GetLong(KEY_PLUS) == 1U)
    {
        uint8_t default_slot = (cfg->ac_brand == AC_BRAND_LRN2) ? 4U : 1U;
        UI_StartLearn((s_learn_slot >= 1U && s_learn_slot <= STORAGE_IR_SLOT_MAX) ? s_learn_slot : default_slot);
        BuzzerLed_BeepOnce();
        s_dirty = 1U;
    }

    /* 3. SW4 (OK) 长按: 返回主页并恢复自动闭环模式 (丝印 SW4 HOLD: BACK) */
    if (Key_GetLong(KEY_OK) == 1U)
    {
        if ((s_learn_slot != 0U) || (s_learn_saved_popup == 1U))
        {
            s_learn_slot        = 0U;
            s_learn_saved_popup = 0U;
            BuzzerLed_SetLearnMode(0U);
            (void)0;
        }
        else
        {
            cfg->ctrl_mode = 0U;
            s_ir_pending   = 0U;
            Storage_SaveConfig(cfg);
            (void)0;
        }
        s_view = UI_PAGE_MONITOR;
        s_ir_pending = 0;
        Panel_Clear();
        BuzzerLed_BeepOnce();
        s_dirty = 1U;
    }

    /* 4. SW2 (PLUS) 短按 */
    if (Key_GetShort(KEY_PLUS) == 1U)
    {
        if (s_learn_slot != 0U)
        {
            s_learn_slot = (uint8_t)((s_learn_slot % STORAGE_IR_SLOT_MAX) + 1U);
            BuzzerLed_BeepOnce();
        }
        else if (s_view == UI_PAGE_REMOTE)
        {
            if (is_learned_brand(cfg->ac_brand) == 1U)
            {
                /* LRN1/LRN2 回放的是固定录码波形, 提示音反馈, 用 OK 键切换冷/热/关 */
                BuzzerLed_BeepOnce();
            }
            else
            {
                if (s_remote_temp < 30U) { s_remote_temp++; }
                if (s_remote_mode == AC_STATE_OFF) { s_remote_mode = AC_STATE_HEAT; }
                cfg->ctrl_mode    = 1U;
                s_ir_pending      = 1U;
                s_ir_pending_tick = HAL_GetTick();
                BuzzerLed_BeepOnce();
            }
        }
        else
        {
            if (cfg->t_base_x10 < 320)
            {
                cfg->t_base_x10 += 10;
                Storage_SaveConfig(cfg);
            }
            BuzzerLed_BeepOnce();
        }
        s_dirty = 1U;
    }

    /* 5. SW3 (MINUS) 短按 */
    if (Key_GetShort(KEY_MINUS) == 1U)
    {
        if (s_learn_slot != 0U)
        {
            s_learn_slot = (s_learn_slot <= 1U) ? STORAGE_IR_SLOT_MAX : (uint8_t)(s_learn_slot - 1U);
            BuzzerLed_BeepOnce();
        }
        else if (s_view == UI_PAGE_REMOTE)
        {
            if (is_learned_brand(cfg->ac_brand) == 1U)
            {
                BuzzerLed_BeepOnce();
            }
            else
            {
                if (s_remote_temp > 16U) { s_remote_temp--; }
                if (s_remote_mode == AC_STATE_OFF) { s_remote_mode = AC_STATE_HEAT; }
                cfg->ctrl_mode    = 1U;
                s_ir_pending      = 1U;
                s_ir_pending_tick = HAL_GetTick();
                BuzzerLed_BeepOnce();
            }
        }
        else
        {
            if (cfg->t_base_x10 > 160)
            {
                cfg->t_base_x10 -= 10;
                Storage_SaveConfig(cfg);
            }
            BuzzerLed_BeepOnce();
        }
        s_dirty = 1U;
    }

    /* 6. SW4 (OK) 短按 */
    if (Key_GetShort(KEY_OK) == 1U)
    {
        if (s_learn_slot != 0U)
        {
            BuzzerLed_BeepOnce();
        }
        else if (s_view == UI_PAGE_REMOTE)
        {
            /* 遥控页短按 OK: 循环切换 HEAT -> COOL -> OFF -> HEAT 并立即发红外! */
            if (s_remote_mode == AC_STATE_HEAT)      { s_remote_mode = AC_STATE_COOL; }
            else if (s_remote_mode == AC_STATE_COOL) { s_remote_mode = AC_STATE_OFF;  }
            else                                     { s_remote_mode = AC_STATE_HEAT; }

            cfg->ctrl_mode = 1U;
            s_ir_pending   = 0U;
            Control_ManualAction(cfg, s_remote_mode, s_remote_temp);
        }
        else if (s_view == UI_PAGE_SETTING)
        {
            /* 设置页短按 OK: 循环切换品牌 GREE -> MIDEA -> LEARN 并掉电保存 */
            Control_NextBrand(cfg);
        }
        else
        {
            /* 主页短按 OK: 轻响提示并立即刷新 */
            BuzzerLed_BeepOnce();
        }
        s_dirty = 1U;
    }
}

/* =====================================================================
 * 对外接口实现
 * ===================================================================== */

void UI_Init(SysConfig_t *cfg)
{
    int16_t init_t = cfg->t_base_x10 / 10;

    if (init_t < 16) { init_t = 16; }
    if (init_t > 30) { init_t = 30; }

    s_view              = UI_PAGE_MONITOR;
    s_remote_mode       = AC_STATE_HEAT;
    s_remote_temp       = (uint8_t)init_t;
    s_ir_pending        = 0U;
    s_learn_slot        = 0U;
    s_learn_saved_popup = 0U;
    s_refresh_tick      = HAL_GetTick();
    s_dirty             = 1U;
    UI_RefreshSlotCache();
    Panel_Clear();
}

void UI_SetPage(uint8_t page)
{
    if (page < UI_PAGE_COUNT)
    {
        s_learn_slot        = 0U;
        s_learn_saved_popup = 0U;
        BuzzerLed_SetLearnMode(0U);
        s_view = page;
        Panel_Clear();
        s_dirty = 1U;
    }
}

void UI_StartLearn(uint8_t slot)
{
    if (slot < 1U || slot > STORAGE_IR_SLOT_MAX)
    {
        slot = 1U;
    }
    if(IR_Tx_Busy())return;
    s_learn_slot        = slot;
    s_learn_saved_popup = 0U;
    s_ir_pending        = 0U;
    BuzzerLed_SetLearnMode(1U);
    IR_Rx_Restart();
    Panel_Clear();
    s_dirty = 1U;
    (void)0;
}

void UI_FinishLearn(uint8_t slot, uint16_t pulses)
{
    s_learn_saved_slot  = slot;
    s_learn_saved_cnt   = pulses;
    s_learn_slot        = 0U;
    s_learn_saved_popup = 1U;
    s_learn_msg_tick    = HAL_GetTick();
    UI_RefreshSlotCache();
    BuzzerLed_SetLearnMode(0U);
    Panel_Clear();
    s_dirty = 1U;
}

uint8_t UI_GetLearnSlot(void)
{
    return s_learn_slot;
}

void UI_RefreshSlotCache(void)
{
    uint8_t slot;
    uint8_t mask = 0U;

    for (slot = 1U; slot <= STORAGE_IR_SLOT_MAX; slot++)
    {
        if (Storage_IsIrSlotValid(slot) == 1U)
        {
            mask |= (uint8_t)(1U << (slot - 1U));
        }
    }
    s_slot_mask = mask;
    s_dirty     = 1U;
}

/* UI 周期刷新入口（在 control_task 每 10 ms 调用一次，完全非阻塞） */
void UI_Tick(SysConfig_t *cfg, EnvInput_t *env, VitalsInput_t *vitals)
{
    uint32_t now = HAL_GetTick();

    /* 1. 扫描处理按键事件 */
    handle_keys(cfg);

    /* 2. 遥控页连续调温 500ms 停手防连发: 倒计时到点只发 1 帧红外 */
    if ((s_ir_pending == 1U) && ((HAL_GetTick() - s_ir_pending_tick) >= UI_REMOTE_SETTLE_MS))
    {
        s_ir_pending = 0U;
        Control_ManualAction(cfg, s_remote_mode, s_remote_temp);
        s_dirty = 1U;
    }

    /* 3. 学习成功弹窗满 1.2 秒后自动返回原页面 */
    if ((s_learn_saved_popup == 1U) && ((now - s_learn_msg_tick) >= UI_LEARN_POPUP_MS))
    {
        s_learn_saved_popup = 0U;
        Panel_Clear();
        s_dirty = 1U;
    }

    /* 4. 仅在有按键事件或达到 250ms 刷新周期时重绘 4 行 (全覆盖零闪烁) */
    if ((s_dirty == 1U) || ((now - s_refresh_tick) >= UI_REFRESH_PERIOD_MS))
    {
        s_dirty        = 0U;
        s_refresh_tick = now;

        if ((s_learn_slot != 0U) || (s_learn_saved_popup == 1U))
        {
            render_learn_screen();
        }
        else
        {
            switch (s_view)
            {
                case UI_PAGE_REMOTE:
                    render_page_remote(cfg);
                    break;
                case UI_PAGE_SETTING:
                    render_page_setting(cfg, env);
                    break;
                case UI_PAGE_MONITOR:
                default:
                    render_page_monitor(cfg, env, vitals);
                    break;
            }
        }
    }
}
