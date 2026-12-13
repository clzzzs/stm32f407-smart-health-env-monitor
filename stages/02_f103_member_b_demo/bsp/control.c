#include "control.h"
#include <stdio.h>
#include <string.h>

ControlState_t g_ctrl_state;

static uint32_t s_hold_last_tick = 0U;
static uint16_t s_ir_tx_buf[IR_MAX_PULSES];

/* 根据当前空调动作发送红外码（优先使用 W25Q64 自学习槽位 1=制冷/2=制热/3=关机，否则发标准协议） */
static void dispatch_ac_ir(uint8_t ac_action, uint8_t target_temp)
{
    uint8_t slot = 0U;
    uint16_t cnt = 0U;
    char msg[96];

    if (ac_action == AC_STATE_COOL) {
        slot = 1U;
    } else if (ac_action == AC_STATE_HEAT) {
        slot = 2U;
    } else {
        slot = 3U;
    }

    if (Storage_LoadIrSlot(slot, s_ir_tx_buf, IR_MAX_PULSES, &cnt) == 0) {
        snprintf(msg, sizeof(msg),
                 "[IR CTRL] Replay W25Q64 Learned Slot %u (%u pulses)\r\n",
                 (unsigned)slot, (unsigned)cnt);
        Uart_Print(msg);
        IR_Tx_SendRaw(s_ir_tx_buf, cnt);
        return;
    }

    if (g_ctrl_state.brand == BRAND_MIDEA) {
        if (ac_action == AC_STATE_COOL) {
            snprintf(msg, sizeof(msg), "[IR CTRL] Send Standard MIDEA COOL %u C\r\n", (unsigned)target_temp);
            Uart_Print(msg);
            IR_Tx_SendMidea(1U, MIDEA_MODE_COOL, target_temp);
        } else if (ac_action == AC_STATE_HEAT) {
            snprintf(msg, sizeof(msg), "[IR CTRL] Send Standard MIDEA HEAT %u C\r\n", (unsigned)target_temp);
            Uart_Print(msg);
            IR_Tx_SendMidea(1U, MIDEA_MODE_HEAT, target_temp);
        } else {
            Uart_Print("[IR CTRL] Send Standard MIDEA OFF\r\n");
            IR_Tx_SendMidea(0U, MIDEA_MODE_COOL, target_temp);
        }
    } else {
        if (ac_action == AC_STATE_COOL) {
            snprintf(msg, sizeof(msg), "[IR CTRL] Send Standard GREE COOL %u C\r\n", (unsigned)target_temp);
            Uart_Print(msg);
            IR_Tx_SendGree(1U, GREE_MODE_COOL, target_temp);
        } else if (ac_action == AC_STATE_HEAT) {
            snprintf(msg, sizeof(msg), "[IR CTRL] Send Standard GREE HEAT %u C\r\n", (unsigned)target_temp);
            Uart_Print(msg);
            IR_Tx_SendGree(1U, GREE_MODE_HEAT, target_temp);
        } else {
            Uart_Print("[IR CTRL] Send Standard GREE OFF\r\n");
            IR_Tx_SendGree(0U, GREE_MODE_COOL, target_temp);
        }
    }
}

static void log_control_event(const EnvData_t *env, const VitalsData_t *vitals, uint8_t ir_action)
{
    LogRecord_t rec;
    memset(&rec, 0, sizeof(rec));
    rec.timestamp = HAL_GetTick() / 1000U;
    rec.temp_x10  = (int16_t)(env->temperature * 10.0f + 0.5f);
    rec.humi_x10  = (uint16_t)(env->humidity * 10.0f + 0.5f);
    rec.lux       = env->lux;
    rec.hr        = vitals->finger_on ? vitals->heart_rate : 0U;
    rec.spo2      = vitals->finger_on ? vitals->spo2 : 0U;
    rec.alarm_lvl = g_ctrl_state.alarm_lvl;
    rec.ir_action = ir_action;
    (void)Storage_AppendLog(&rec);
}

void Control_Init(void)
{
    memset(&g_ctrl_state, 0, sizeof(g_ctrl_state));
    g_ctrl_state.scene_id  = 1U;
    g_ctrl_state.t_set_x10 = 250;
    g_ctrl_state.ac_state  = AC_STATE_OFF;
    g_ctrl_state.alarm_lvl = ALARM_NONE;
    g_ctrl_state.brand     = BRAND_GREE;
    s_hold_last_tick       = HAL_GetTick();
}

void Control_SetBrand(uint8_t brand)
{
    g_ctrl_state.brand = (brand == BRAND_MIDEA) ? BRAND_MIDEA : BRAND_GREE;
}

/**
  * @brief  执行一次 6 场景闭环联合决策（体征 + 环境 + 昼夜 + 人工接管）。
  */
void Control_Step(const SysConfig_t *cfg, const EnvData_t *env, const VitalsData_t *vitals)
{
    int16_t t_base_x10   = (int16_t)(cfg->t_base * 10.0f + 0.5f);
    int16_t t_cur_x10    = (int16_t)(env->temperature * 10.0f + 0.5f);
    int16_t dt_night_x10 = 0;
    int16_t dt_vital_x10 = 0;
    uint8_t next_ac      = g_ctrl_state.ac_state;
    uint8_t target_temp;
    char msg[128];

    g_ctrl_state.alarm_lvl   = ALARM_NONE;
    g_ctrl_state.cool_locked = false;

    /* 第 1 步: 判断当前命中的联动场景与温度修正值 */
    if (cfg->ctrl_mode == 1U) {
        /* 场景 6: 人工/远程手动接管 */
        g_ctrl_state.scene_id = 6U;
    } else if (!vitals->finger_on) {
        /* 场景 5: 未佩戴手指 -> 屏蔽体征修正与报警，退回纯温湿度控温 */
        g_ctrl_state.scene_id = 5U;
        if (env->is_night) {
            dt_night_x10 = 15;
        }
    } else if (vitals->spo2 < cfg->spo2_low_th ||
               vitals->heart_rate > cfg->hr_high_th ||
               vitals->heart_rate < cfg->hr_low_th) {
        /* 场景 4: 低血氧/体征危急 -> 红灯双音急促报警 + 锁死禁止强冷 */
        g_ctrl_state.scene_id    = 4U;
        g_ctrl_state.alarm_lvl   = ALARM_VITALS_CRIT;
        g_ctrl_state.cool_locked = true;
        if (t_cur_x10 < 220) {
            dt_vital_x10 = 20;      /* 室温偏低时 +2.0℃ 制热保暖 */
        }
    } else if (vitals->heart_rate > 100U && t_cur_x10 > 260) {
        /* 场景 3: 闷热诱发心率偏快 -> 目标温度 -1.5℃ 提前降温 + 黄灯轻提示 */
        g_ctrl_state.scene_id  = 3U;
        g_ctrl_state.alarm_lvl = ALARM_ENV_WARN;
        dt_vital_x10 = -15;
        if (env->is_night) {
            dt_night_x10 = 15;
        }
    } else if (env->is_night) {
        /* 场景 2: 夜间关灯睡眠 -> +1.5℃ 防着凉 */
        g_ctrl_state.scene_id = 2U;
        dt_night_x10 = 15;
    } else {
        /* 场景 1: 日间正常佩戴 */
        g_ctrl_state.scene_id = 1U;
    }

    g_ctrl_state.t_set_x10 = t_base_x10 + dt_night_x10 + dt_vital_x10;
    target_temp = (uint8_t)(g_ctrl_state.t_set_x10 / 10);

    /* 第 2 步: 迟滞防抖与低血氧锁死仲裁 */
    if (cfg->ctrl_mode == 0U) {
        if (g_ctrl_state.cool_locked) {
            g_ctrl_state.hold_timer_s = 0U;
            if (t_cur_x10 < 220) {
                next_ac = AC_STATE_HEAT;
            } else if (g_ctrl_state.ac_state == AC_STATE_COOL) {
                next_ac = AC_STATE_OFF;
            }
        } else {
            if (t_cur_x10 >= g_ctrl_state.t_set_x10 + 5) {
                next_ac = AC_STATE_COOL;
                g_ctrl_state.hold_timer_s = 0U;
            } else if (t_cur_x10 <= g_ctrl_state.t_set_x10 - 15) {
                next_ac = AC_STATE_HEAT;
                g_ctrl_state.hold_timer_s = 0U;
            } else if (g_ctrl_state.ac_state == AC_STATE_COOL && t_cur_x10 <= g_ctrl_state.t_set_x10) {
                /* 制冷达标，计时 60 秒后关机 */
                if ((HAL_GetTick() - s_hold_last_tick) >= 1000U) {
                    s_hold_last_tick = HAL_GetTick();
                    g_ctrl_state.hold_timer_s++;
                }
                if (g_ctrl_state.hold_timer_s >= HOLD_OFF_SECONDS) {
                    next_ac = AC_STATE_OFF;
                    g_ctrl_state.hold_timer_s = 0U;
                }
            } else if (g_ctrl_state.ac_state == AC_STATE_HEAT && t_cur_x10 >= g_ctrl_state.t_set_x10) {
                /* 制热达标，计时 60 秒后关机 */
                if ((HAL_GetTick() - s_hold_last_tick) >= 1000U) {
                    s_hold_last_tick = HAL_GetTick();
                    g_ctrl_state.hold_timer_s++;
                }
                if (g_ctrl_state.hold_timer_s >= HOLD_OFF_SECONDS) {
                    next_ac = AC_STATE_OFF;
                    g_ctrl_state.hold_timer_s = 0U;
                }
            } else {
                g_ctrl_state.hold_timer_s = 0U;
                s_hold_last_tick = HAL_GetTick();
            }
        }
    }

    /* 第 3 步: 更新声光报警并打印决策详情 */
    BuzzerLed_SetAlarm(g_ctrl_state.alarm_lvl);

    snprintf(msg, sizeof(msg),
             "[CTRL] Scene=%u | T_cur=%d.%dC -> T_set=%d.%dC | AC=%s | Alarm=%u | CoolLock=%u\r\n",
             (unsigned)g_ctrl_state.scene_id,
             t_cur_x10 / 10, t_cur_x10 % 10,
             g_ctrl_state.t_set_x10 / 10, g_ctrl_state.t_set_x10 % 10,
             (next_ac == AC_STATE_COOL) ? "COOL" : ((next_ac == AC_STATE_HEAT) ? "HEAT" : "OFF"),
             (unsigned)g_ctrl_state.alarm_lvl,
             g_ctrl_state.cool_locked ? 1U : 0U);
    Uart_Print(msg);

    /* 第 4 步: 若空调状态发生切换，立即发红外码并记录日志 */
    if (next_ac != g_ctrl_state.ac_state) {
        g_ctrl_state.ac_state = next_ac;
        dispatch_ac_ir(next_ac, target_temp);
        log_control_event(env, vitals, next_ac);
    }
}

void Control_ManualAction(uint8_t ac_action, uint8_t target_temp)
{
    g_ctrl_state.ac_state = ac_action;
    BuzzerLed_BeepOnce();
    dispatch_ac_ir(ac_action, target_temp);
}
