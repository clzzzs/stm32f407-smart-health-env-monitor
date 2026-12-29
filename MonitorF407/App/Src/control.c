/**
 * @file    control.c
 * @brief   六场景闭环控温决策大脑与红外双引擎分发模块
 *          按“S6人工接管 > S5未佩戴 > S4体征危急锁冷 > S3闷热预警 > S2夜间 > S1日间”优先级仲裁，
 *          叠加不对称迟滞死区（+0.5℃ 制冷 / -1.5℃ 制热）与 60 s 达标保持防抖，
 *          驱动分级声光报警、异步红外发码及关键事件日志写入。
 */
#include "hub.h"
#include "buzzer_led.h"
#include "ir_tx.h"
#include "ir_rx.h"
#include <stdio.h>
#include <string.h>

/* 全局闭环控制状态 */
ControlState_t g_ctrl;

/* 内部静态变量: 60 秒达标防抖计时锚点 + 800 字节红外回放缓存(不占栈) */
static uint32_t s_hold_tick = 0U;
static uint16_t s_ir_buf[IR_MAX_PULSES];

/* ---------------------------------------------------------------------
 * 内部函数 1: 红外双引擎分发器
 *   - 若品牌处于 LRN1/LRN2 或启用自学习优先 -> 读取对应 W25Q64 槽位 1:1 回放
 *     （LRN1/LRN2 槽位为空时执行防串台保护，绝不回退发送格力码）
 *   - 否则 -> 调用标准格力（279 脉冲双子帧）或美的（R05D）协议按目标温度动态发码
 *   - 全程经 IR_Tx_Begin() / IR_Tx_Commit() 提交至 TIM3 中断异步输出
 * --------------------------------------------------------------------- */
static void send_ac_command(SysConfig_t *cfg, uint8_t ac_action, uint8_t target_temp)
{
    uint8_t  slot;
    uint16_t cnt;

    /* 发红外前先暂停接收头, 防止自己收自己的回声 */
    if (IR_Tx_Busy()) return;
    IR_Rx_Pause();
    IR_Tx_Begin();

    /* 模式 A: 若品牌设为 LRN1/LRN2 或临时启用了自学习优先, 查对应 3 槽位组 */
    if ((cfg->ac_brand == AC_BRAND_LRN1) || (cfg->ac_brand == AC_BRAND_LRN2) || (g_ctrl.use_learned == 1U))
    {
        slot = Control_GetLearnedSlot(cfg->ac_brand, ac_action);
        cnt  = Storage_LoadIrSlot(slot, s_ir_buf, IR_MAX_PULSES);
        if (cnt >= 20U)
        {
            (void)0;
            IR_Tx_SendRaw(s_ir_buf, cnt);
            IR_Tx_Commit();
            return;
        }
        /* 防串台保护: 若明确处于 LRN1/LRN2 模式但槽位为空, 绝不偷偷回退发格力码! */
        if ((cfg->ac_brand == AC_BRAND_LRN1) || (cfg->ac_brand == AC_BRAND_LRN2))
        {
            (void)0;
            IR_Tx_Commit();
            return;
        }
        (void)0;
    }

    /* 模式 B: 标准协议动态发码 (能按 T_set 精确下发任意目标温度!) */
    if (cfg->ac_brand == AC_BRAND_MIDEA)
    {
        if (ac_action == AC_STATE_COOL)
        {
            (void)0;
            IR_Tx_SendMidea(1U, IR_MIDEA_MODE_COOL, target_temp);
        }
        else if (ac_action == AC_STATE_HEAT)
        {
            (void)0;
            IR_Tx_SendMidea(1U, IR_MIDEA_MODE_HEAT, target_temp);
        }
        else
        {
            (void)0;
            IR_Tx_SendMidea(0U, IR_MIDEA_MODE_COOL, target_temp);
        }
    }
    else
    {
        if (ac_action == AC_STATE_COOL)
        {
            (void)0;
            IR_Tx_SendGree(1U, IR_GREE_MODE_COOL, target_temp);
        }
        else if (ac_action == AC_STATE_HEAT)
        {
            (void)0;
            IR_Tx_SendGree(1U, IR_GREE_MODE_HEAT, target_temp);
        }
        else
        {
            (void)0;
            IR_Tx_SendGree(0U, IR_GREE_MODE_HEAT, target_temp);
        }
    }

    /* 发完后重新开启红外接收 */
    IR_Tx_Commit();
}

/* ---------------------------------------------------------------------
 * 内部函数说明: 关键调温与危急报警事件通过 Hub_Event() 通知存储任务写入 W25Q64
 * --------------------------------------------------------------------- */
void Control_Init(void)
{
    memset(&g_ctrl, 0, sizeof(ControlState_t));
    g_ctrl.scene_id    = 1U;
    g_ctrl.t_set_x10   = 250;           /* 初始目标温度 25.0℃ */
    g_ctrl.ac_state    = AC_STATE_OFF;
    g_ctrl.alarm_lvl   = ALARM_NONE;
    g_ctrl.cool_locked = 0U;
    g_ctrl.hold_sec    = 0U;
    g_ctrl.use_learned = 0U;            /* 默认使用标准协议动态发温 */
    s_hold_tick        = HAL_GetTick();
}

void Control_SetUseLearned(uint8_t enable)
{
    g_ctrl.use_learned = (enable != 0U) ? 1U : 0U;
}

const char *Control_GetBrandName(uint8_t brand)
{
    if (brand == AC_BRAND_MIDEA) { return "MIDEA"; }
    if (brand == AC_BRAND_LRN1)  { return "LRN1";  }
    if (brand == AC_BRAND_LRN2)  { return "LRN2";  }
    return "GREE";
}

uint8_t Control_GetLearnedSlot(uint8_t brand, uint8_t ac_action)
{
    uint8_t base   = (brand == AC_BRAND_LRN2) ? 4U : 1U;
    uint8_t offset = (ac_action == AC_STATE_COOL) ? 0U :
                     ((ac_action == AC_STATE_HEAT) ? 1U : 2U);
    return (uint8_t)(base + offset);
}

void Control_NextBrand(SysConfig_t *cfg)
{
    cfg->ac_brand = (uint8_t)((cfg->ac_brand + 1U) % 4U);
    Storage_SaveConfig(cfg);
    BuzzerLed_BeepOnce();
    (void)0;
}

/* 核心函数: 6 场景闭环联合决策 (体征 + 微环境 + 昼夜光照 + 迟滞防抖) */
void Control_Step(SysConfig_t *cfg, EnvInput_t *env, VitalsInput_t *vitals)
{
    int16_t dt_night_x10 = 0;           /* 夜间睡眠温度修正量 (×10) */
    int16_t dt_vital_x10 = 0;           /* 生命体征温度修正量 (×10) */
    uint8_t next_ac      = g_ctrl.ac_state;
    uint8_t prev_alarm   = g_ctrl.alarm_lvl;
    uint8_t target_temp;

    /* 每次决策先复位当次报警与锁冷标志, 按优先级重新评判 */
    g_ctrl.alarm_lvl   = ALARM_NONE;
    g_ctrl.cool_locked = 0U;

    /* ==================== 第 1 步: 6 场景优先级仲裁 ==================== */
    if (cfg->ctrl_mode == 1U)
    {
        /* 【场景 6】最高优先级: 人工按键或 OneNET 远程接管 */
        g_ctrl.scene_id = 6U;
    }
    else if (!vitals->finger_on || (!vitals->hr && !vitals->spo2))
    {
        /* 【场景 5】未佩戴手指: 屏蔽体征修正与体征报警(绝不误报), 退回纯环境+昼夜控温 */
        g_ctrl.scene_id = 5U;
        if (env->is_night == 1U)
        {
            dt_night_x10 = 15;          /* +1.5℃ */
        }
    }
    else if ((vitals->spo2 && vitals->spo2 < cfg->spo2_low) ||
             vitals->hr   > cfg->hr_high  ||
             (vitals->hr && vitals->hr < cfg->hr_low))
    {
        /* 【场景 4】低血氧或心率危急越限: 红灯急促双响 + 锁死禁止强冷! */
        g_ctrl.scene_id    = 4U;
        g_ctrl.alarm_lvl   = ALARM_CRIT;
        g_ctrl.cool_locked = 1U;

        /* 若室温同时偏低 (< 22.0℃), 主动抬高目标温度 +2.0℃ 制热防受凉 */
        if (env->valid && env->temp_x10 < 220)
        {
            dt_vital_x10 = 20;          /* +2.0℃ */
        }
    }
    else if (env->valid && vitals->hr > 100U && env->temp_x10 > 260)
    {
        /* 【场景 3】闷热诱发心率偏快 (室温>26℃ 且 HR>100): 下调 1.5℃ 提前降温 + 黄灯轻提示 */
        g_ctrl.scene_id  = 3U;
        g_ctrl.alarm_lvl = ALARM_WARN;
        dt_vital_x10     = -15;         /* -1.5℃ */
        if (env->is_night == 1U)
        {
            dt_night_x10 = 15;
        }
    }
    else if (env->is_night == 1U)
    {
        /* 【场景 2】夜间关灯睡眠 (真 BH1750 < 15 lx): +1.5℃ 防着凉, 保持安静 */
        g_ctrl.scene_id = 2U;
        dt_night_x10    = 15;           /* +1.5℃ */
    }
    else
    {
        /* 【场景 1】日间正常佩戴: 按基准温度正常控温 */
        g_ctrl.scene_id = 1U;
    }

    /* 计算最终动态目标温度: T_set = T_base + ΔT_night + ΔT_vitals */
    g_ctrl.t_set_x10 = cfg->t_base_x10 + dt_night_x10 + dt_vital_x10;
    target_temp      = (uint8_t)(g_ctrl.t_set_x10 / 10);

    /* ==================== 第 2 步: 迟滞防抖 & 低血氧锁冷仲裁 ==================== */
    if (cfg->ctrl_mode == 0U && env->valid && Hub_AutoEnabled())
    {
        if (g_ctrl.cool_locked == 1U)
        {
            /* 低血氧锁冷生效: 绝对不允许制冷! */
            g_ctrl.hold_sec = 0U;
            if (env->valid && env->temp_x10 < 220)
            {
                next_ac = AC_STATE_HEAT;            /* 室温太冷 -> 主动制热保暖 */
            }
            else if (g_ctrl.ac_state == AC_STATE_COOL)
            {
                next_ac = AC_STATE_OFF;             /* 原先在吹冷风 -> 立刻停冷! */
            }
        }
        else
        {
            if (env->temp_x10 >= (g_ctrl.t_set_x10 + 5))
            {
                /* 室温高于目标 +0.5℃ -> 开启制冷 */
                next_ac         = AC_STATE_COOL;
                g_ctrl.hold_sec = 0U;
            }
            else if (env->temp_x10 <= (g_ctrl.t_set_x10 - 15))
            {
                /* 室温低于目标 -1.5℃ -> 开启制热 */
                next_ac         = AC_STATE_HEAT;
                g_ctrl.hold_sec = 0U;
            }
            else if ((g_ctrl.ac_state == AC_STATE_COOL && env->temp_x10 <= g_ctrl.t_set_x10) ||
                     (g_ctrl.ac_state == AC_STATE_HEAT && env->temp_x10 >= g_ctrl.t_set_x10))
            {
                /* 刚刚达标: 不立刻停机, 连续达标累计满 60 秒才发关机防压缩机频繁启停 */
                if ((HAL_GetTick() - s_hold_tick) >= 1000U)
                {
                    s_hold_tick = HAL_GetTick();
                    g_ctrl.hold_sec++;
                }
                if (g_ctrl.hold_sec >= CTRL_HOLD_OFF_SEC)
                {
                    next_ac         = AC_STATE_OFF;
                    g_ctrl.hold_sec = 0U;
                }
            }
            else
            {
                /* 处于舒适死区内, 维持现状并清零保持计时器 */
                g_ctrl.hold_sec = 0U;
                s_hold_tick     = HAL_GetTick();
            }
        }
    }

    /* ==================== 第 3 步: 驱动声光报警 & 串口打印决策面板 ==================== */
    {
        int ov = Hub_AlarmOverride();
        BuzzerLed_SetAlarm((ov >= 0) ? (uint8_t)ov : g_ctrl.alarm_lvl);
    }

    (void)0;

    /* ==================== 第 4 步: 状态变化时发红外控空调 & 写 W25Q64 日志 ==================== */
    if (next_ac != g_ctrl.ac_state && !IR_Tx_Busy())
    {
        g_ctrl.ac_state = next_ac;
        send_ac_command(cfg, next_ac, target_temp);
        Hub_Event();
    }
    else if (g_ctrl.alarm_lvl != prev_alarm && g_ctrl.alarm_lvl == ALARM_CRIT)
    {
        /* 即使空调没换挡, 刚触发危急报警瞬间也必须立刻存日志留证! */
        Hub_Event();
    }
}

/* 人工/远程接管动作 (场景 6) */
void Control_ManualAction(SysConfig_t *cfg, uint8_t ac_action, uint8_t target_temp)
{
    if (IR_Tx_Busy()) return;
    g_ctrl.ac_state = ac_action;
    BuzzerLed_BeepOnce();
    send_ac_command(cfg, ac_action, target_temp);
    Hub_Event();
}
