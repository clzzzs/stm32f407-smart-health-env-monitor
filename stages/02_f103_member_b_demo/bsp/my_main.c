#include "my_main.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SysConfig_t g_cfg;
static uint8_t     g_storage_ok = 0U;
static uint8_t     g_bh1750_ok  = 0U;
static uint16_t    g_last_lux   = 120U;
static uint8_t     g_learn_slot = 0U;

/* 静态红外脉宽缓存 */
static uint16_t    s_ir_work_buf[IR_MAX_PULSES];
static uint16_t    s_ir_verify_buf[IR_MAX_PULSES];

/* USART1 中断命令行接收缓存 */
static uint8_t          s_rx_byte = 0U;
static char             s_rx_line[64];
static volatile uint8_t s_rx_len   = 0U;
static volatile uint8_t s_rx_ready = 0U;

void Uart_Print(const char *str)
{
    HAL_UART_Transmit(&huart1, (uint8_t *)str, (uint16_t)strlen(str), 500U);
}

static void uart_start_rx_it(void)
{
    HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1U);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        if (!s_rx_ready) {
            if (s_rx_byte == '\r' || s_rx_byte == '\n') {
                if (s_rx_len > 0U) {
                    s_rx_line[s_rx_len] = '\0';
                    s_rx_ready = 1U;
                }
            } else if (s_rx_len < (sizeof(s_rx_line) - 1U)) {
                s_rx_line[s_rx_len++] = (char)s_rx_byte;
            }
        }
        uart_start_rx_it();
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        __HAL_UART_CLEAR_OREFLAG(huart);
        uart_start_rx_it();
    }
}

static void print_help(void)
{
    Uart_Print("\r\n--- Member B Full Demo Commands (115200 8N1, +Newline) ---\r\n");
    Uart_Print("  HELP                 : Show menu\r\n");
    Uart_Print("  STATUS               : Show Flash, Config, IR Slots, Logs & Lux\r\n");
    Uart_Print("  LUX                  : Read GY-302 (BH1750)\r\n");
    Uart_Print("  BRAND GREE / MIDEA   : Select standard AC protocol brand\r\n");
    Uart_Print("  GREE ON <16-30>      : Send Gree Cool (e.g. GREE ON 26)\r\n");
    Uart_Print("  GREE HEAT <16-30>    : Send Gree Heat\r\n");
    Uart_Print("  GREE OFF             : Send Gree Power OFF\r\n");
    Uart_Print("  MIDEA ON <17-30>     : Send Midea Cool (e.g. MIDEA ON 26)\r\n");
    Uart_Print("  MIDEA HEAT <17-30>   : Send Midea Heat\r\n");
    Uart_Print("  MIDEA OFF            : Send Midea Power OFF\r\n");
    Uart_Print("  NEC <addr> <cmd>     : Send NEC hex (e.g. NEC 00 45) for loopback\r\n");
    Uart_Print("  LEARN <1-8>          : Capture remote & save to W25Q64 Slot 1-8\r\n");
    Uart_Print("  SEND <1-8>           : Replay saved IR Slot 1-8 via PA8\r\n");
    Uart_Print("  SHOWIR <1-8>         : Print saved IR Slot 1-8 pulse widths\r\n");
    Uart_Print("  ALARM <0|1|2>        : Test alarm (0=Off, 1=Yellow, 2=RedCrit)\r\n");
    Uart_Print("  BEEP                 : Short confirm beep\r\n");
    Uart_Print("  SIM <T> <HR> <SpO2> <Night> : Run 6-scene closed-loop control\r\n");
    Uart_Print("    e.g. SIM 28 108 97 0 | SIM 21 80 91 0 | SIM 25 0 0 0\r\n");
    Uart_Print("  SET_T <16-32>        : Save t_base to Sector 0\r\n");
    Uart_Print("  LOG / SYNC / DUMP / CLEARLOG : Ring log operations\r\n");
    Uart_Print("-------------------------------------------------------------\r\n");
}

static void print_ir_frame(const uint16_t pulses[], uint16_t count, uint16_t max_show)
{
    uint8_t nec_addr = 0U, nec_cmd = 0U;
    char msg[96];
    uint16_t i;
    uint16_t show_n = (count < max_show) ? count : max_show;

    if (IR_TryDecodeNEC(pulses, count, &nec_addr, &nec_cmd)) {
        snprintf(msg, sizeof(msg), "  [NEC DECODED] Addr=0x%02X Cmd=0x%02X\r\n",
                 nec_addr, nec_cmd);
        Uart_Print(msg);
    } else {
        Uart_Print("  [RAW FRAME] Non-NEC / AC Remote Signal\r\n");
    }

    snprintf(msg, sizeof(msg), "  Pulses (total=%u, showing first %u, unit=us):\r\n  ",
             (unsigned)count, (unsigned)show_n);
    Uart_Print(msg);

    for (i = 0U; i < show_n; i++) {
        snprintf(msg, sizeof(msg), "%u%s",
                 (unsigned)pulses[i],
                 ((i + 1U) % 8U == 0U || (i + 1U) == show_n) ? "\r\n  " : ", ");
        Uart_Print(msg);
    }
    Uart_Print("\r\n");
}

static void cmd_read_lux(void)
{
    char msg[96];
    uint16_t lux = 0U;

    if (!g_bh1750_ok) {
        if (BH1750_Init() == 0) {
            g_bh1750_ok = 1U;
            HAL_Delay(180U);
        }
    }

    if (g_bh1750_ok && BH1750_ReadLux(&lux) == 0) {
        g_last_lux = lux;
        snprintf(msg, sizeof(msg), "[BH1750] Lux = %u lx (%s)\r\n",
                 (unsigned)lux, (lux < 15U) ? "NIGHT" : "DAY");
        Uart_Print(msg);
    } else {
        g_bh1750_ok = 0U;
        Uart_Print("[INFO] BH1750 not connected (optional in Member B demo).\r\n");
    }
}

static void cmd_status(void)
{
    uint8_t id[3] = {0};
    uint32_t total = 0U, unup = 0U, next_idx = 0U;
    int t10 = (int)(g_cfg.t_base * 10.0f + 0.5f);
    char msg[128];
    uint8_t slot;

    Storage_GetJEDECID(id);
    Storage_GetStats(&total, &unup, &next_idx);

    Uart_Print("\r\n================ SYSTEM STATUS ================\r\n");
    snprintf(msg, sizeof(msg), "W25Q64 : %s (ID = %02X %02X %02X)\r\n",
             g_storage_ok ? "OK" : "FAIL", id[0], id[1], id[2]);
    Uart_Print(msg);

    snprintf(msg, sizeof(msg),
             "Config : t_base=%d.%d C, Brand=%s, Alarm=%u, AC=%s\r\n",
             t10 / 10, t10 % 10,
             (g_ctrl_state.brand == BRAND_MIDEA) ? "MIDEA" : "GREE",
             (unsigned)g_ctrl_state.alarm_lvl,
             (g_ctrl_state.ac_state == AC_STATE_COOL) ? "COOL" :
             ((g_ctrl_state.ac_state == AC_STATE_HEAT) ? "HEAT" : "OFF"));
    Uart_Print(msg);

    snprintf(msg, sizeof(msg), "Logs   : total=%lu, unuploaded=%lu, next_idx=%lu\r\n",
             (unsigned long)total, (unsigned long)unup, (unsigned long)next_idx);
    Uart_Print(msg);

    Uart_Print("IR Slots: ");
    for (slot = 1U; slot <= STORAGE_IR_SLOT_COUNT; slot++) {
        snprintf(msg, sizeof(msg), "[%u:%u] ", (unsigned)slot, (unsigned)Storage_GetIrSlotCount(slot));
        Uart_Print(msg);
    }
    Uart_Print("\r\n");

    cmd_read_lux();
    Uart_Print("===============================================\r\n");
}

static void handle_command(char *cmd)
{
    char upper[64];
    size_t len = strlen(cmd);
    size_t i;
    char msg[128];

    while (len > 0U && (cmd[len - 1U] == ' ' || cmd[len - 1U] == '\t')) {
        cmd[--len] = '\0';
    }
    for (i = 0U; i < len && i < (sizeof(upper) - 1U); i++) {
        upper[i] = (char)toupper((unsigned char)cmd[i]);
    }
    upper[i] = '\0';

    if (strcmp(upper, "HELP") == 0) {
        print_help();
    } else if (strcmp(upper, "STATUS") == 0) {
        cmd_status();
    } else if (strcmp(upper, "LUX") == 0) {
        cmd_read_lux();
    } else if (strcmp(upper, "BRAND GREE") == 0) {
        Control_SetBrand(BRAND_GREE);
        Uart_Print("[PASS] Default AC protocol set to GREE.\r\n");
    } else if (strcmp(upper, "BRAND MIDEA") == 0) {
        Control_SetBrand(BRAND_MIDEA);
        Uart_Print("[PASS] Default AC protocol set to MIDEA.\r\n");
    } else if (strncmp(upper, "GREE ON", 7U) == 0) {
        int t = atoi(&upper[7]);
        if (t < 16 || t > 30) { t = 26; }
        IR_Tx_SendGree(1U, GREE_MODE_COOL, (uint8_t)t);
        snprintf(msg, sizeof(msg), "[IR TX] Sent GREE COOL %d C via PA8.\r\n", t);
        Uart_Print(msg);
    } else if (strncmp(upper, "GREE HEAT", 9U) == 0) {
        int t = atoi(&upper[9]);
        if (t < 16 || t > 30) { t = 26; }
        IR_Tx_SendGree(1U, GREE_MODE_HEAT, (uint8_t)t);
        snprintf(msg, sizeof(msg), "[IR TX] Sent GREE HEAT %d C via PA8.\r\n", t);
        Uart_Print(msg);
    } else if (strcmp(upper, "GREE OFF") == 0) {
        IR_Tx_SendGree(0U, GREE_MODE_COOL, 26U);
        Uart_Print("[IR TX] Sent GREE OFF via PA8.\r\n");
    } else if (strncmp(upper, "MIDEA ON", 8U) == 0) {
        int t = atoi(&upper[8]);
        if (t < 17 || t > 30) { t = 26; }
        IR_Tx_SendMidea(1U, MIDEA_MODE_COOL, (uint8_t)t);
        snprintf(msg, sizeof(msg), "[IR TX] Sent MIDEA COOL %d C via PA8.\r\n", t);
        Uart_Print(msg);
    } else if (strncmp(upper, "MIDEA HEAT", 10U) == 0) {
        int t = atoi(&upper[10]);
        if (t < 17 || t > 30) { t = 26; }
        IR_Tx_SendMidea(1U, MIDEA_MODE_HEAT, (uint8_t)t);
        snprintf(msg, sizeof(msg), "[IR TX] Sent MIDEA HEAT %d C via PA8.\r\n", t);
        Uart_Print(msg);
    } else if (strcmp(upper, "MIDEA OFF") == 0) {
        IR_Tx_SendMidea(0U, MIDEA_MODE_COOL, 26U);
        Uart_Print("[IR TX] Sent MIDEA OFF via PA8.\r\n");
    } else if (strncmp(upper, "NEC", 3U) == 0) {
        unsigned int a = 0U, c = 0U;
        if (sscanf(&upper[3], "%x %x", &a, &c) == 2) {
            IR_Tx_SendNEC((uint8_t)a, (uint8_t)c);
            snprintf(msg, sizeof(msg), "[IR TX] Sent NEC Addr=0x%02X Cmd=0x%02X via PA8.\r\n", a, c);
            Uart_Print(msg);
        } else {
            Uart_Print("[ERR] Usage: NEC <addr_hex> <cmd_hex> (e.g. NEC 00 45)\r\n");
        }
    } else if (strncmp(upper, "LEARN", 5U) == 0) {
        int slot = atoi(&upper[5]);
        if (slot < 1 || slot > (int)STORAGE_IR_SLOT_COUNT) {
            Uart_Print("[ERR] Usage: LEARN <1-8>\r\n");
        } else {
            g_learn_slot = (uint8_t)slot;
            BuzzerLed_SetLearnMode(1U);
            IR_Rx_Start();
            snprintf(msg, sizeof(msg), "[LEARN] Waiting for remote on PA0 -> Slot %d...\r\n", slot);
            Uart_Print(msg);
        }
    } else if (strncmp(upper, "SEND", 4U) == 0) {
        int slot = atoi(&upper[4]);
        uint16_t cnt = 0U;
        if (slot < 1 || slot > (int)STORAGE_IR_SLOT_COUNT) {
            Uart_Print("[ERR] Usage: SEND <1-8>\r\n");
        } else if (Storage_LoadIrSlot((uint8_t)slot, s_ir_work_buf, IR_MAX_PULSES, &cnt) == 0) {
            IR_Tx_SendRaw(s_ir_work_buf, cnt);
            snprintf(msg, sizeof(msg), "[IR TX] Replayed Slot %d (%u pulses) via PA8.\r\n",
                     slot, (unsigned)cnt);
            Uart_Print(msg);
        } else {
            snprintf(msg, sizeof(msg), "[ERR] Slot %d is empty.\r\n", slot);
            Uart_Print(msg);
        }
    } else if (strncmp(upper, "SHOWIR", 6U) == 0) {
        int slot = atoi(&upper[6]);
        uint16_t cnt = 0U;
        if (slot < 1 || slot > (int)STORAGE_IR_SLOT_COUNT) {
            Uart_Print("[ERR] Usage: SHOWIR <1-8>\r\n");
        } else if (Storage_LoadIrSlot((uint8_t)slot, s_ir_work_buf, IR_MAX_PULSES, &cnt) == 0) {
            snprintf(msg, sizeof(msg), "[SHOWIR] Slot %d loaded:\r\n", slot);
            Uart_Print(msg);
            print_ir_frame(s_ir_work_buf, cnt, 48U);
        } else {
            snprintf(msg, sizeof(msg), "[SHOWIR] Slot %d is empty.\r\n", slot);
            Uart_Print(msg);
        }
    } else if (strncmp(upper, "ALARM", 5U) == 0) {
        int lvl = atoi(&upper[5]);
        if (lvl < 0 || lvl > 2) {
            Uart_Print("[ERR] Usage: ALARM <0|1|2>\r\n");
        } else {
            BuzzerLed_SetAlarm((uint8_t)lvl);
            snprintf(msg, sizeof(msg), "[ALARM] Set level = %d\r\n", lvl);
            Uart_Print(msg);
        }
    } else if (strcmp(upper, "BEEP") == 0) {
        BuzzerLed_BeepOnce();
        Uart_Print("[BEEP] Short confirm beep done.\r\n");
    } else if (strncmp(upper, "SIM", 3U) == 0) {
        int sim_t = 25, sim_hr = 75, sim_spo2 = 98, sim_night = 0;
        if (sscanf(&upper[3], "%d %d %d %d", &sim_t, &sim_hr, &sim_spo2, &sim_night) >= 3) {
            EnvData_t env;
            VitalsData_t vitals;
            env.temperature = (float)sim_t;
            env.humidity    = 55.0f;
            env.lux         = sim_night ? 5U : g_last_lux;
            env.is_night    = (sim_night != 0);

            vitals.heart_rate = (uint16_t)sim_hr;
            vitals.spo2       = (uint8_t)sim_spo2;
            vitals.finger_on  = (sim_hr > 0 && sim_spo2 > 0);
            vitals.timestamp  = HAL_GetTick() / 1000U;

            Control_Step(&g_cfg, &env, &vitals);
        } else {
            Uart_Print("[ERR] Usage: SIM <temp> <hr> <spo2> <night(0/1)>\r\n");
        }
    } else if (strncmp(upper, "SET_T", 5U) == 0) {
        int val = atoi(&upper[5]);
        if (val < 16 || val > 32) {
            Uart_Print("[ERR] Usage: SET_T <16-32>\r\n");
        } else {
            g_cfg.t_base = (float)val;
            if (Storage_SaveConfig(&g_cfg) == 0) {
                snprintf(msg, sizeof(msg), "[PASS] Saved t_base=%d.0 C to Sector 0.\r\n", val);
                Uart_Print(msg);
            } else {
                Uart_Print("[FAIL] Save Sector 0 failed!\r\n");
            }
        }
    } else if (strcmp(upper, "LOG") == 0) {
        LogRecord_t rec;
        memset(&rec, 0, sizeof(rec));
        rec.timestamp = HAL_GetTick() / 1000U;
        rec.temp_x10  = 265;
        rec.humi_x10  = 580U;
        rec.lux       = g_last_lux;
        rec.hr        = 78U;
        rec.spo2      = 98U;
        rec.alarm_lvl = g_ctrl_state.alarm_lvl;
        rec.ir_action = g_ctrl_state.ac_state;
        if (Storage_AppendLog(&rec) == 0) {
            snprintf(msg, sizeof(msg), "[PASS] Appended Log seq=%lu (uploaded=0xFF).\r\n",
                     (unsigned long)rec.seq);
            Uart_Print(msg);
        } else {
            Uart_Print("[FAIL] AppendLog failed!\r\n");
        }
    } else if (strcmp(upper, "SYNC") == 0) {
        uint32_t synced = 0U;
        if (Storage_SyncUnuploaded(&synced) == 0) {
            snprintf(msg, sizeof(msg), "[PASS] Synced %lu record(s).\r\n", (unsigned long)synced);
            Uart_Print(msg);
        } else {
            Uart_Print("[FAIL] Sync failed!\r\n");
        }
    } else if (strcmp(upper, "DUMP") == 0) {
        Uart_Print("--- BEGIN CSV DUMP ---\r\n");
        Storage_DumpCsv();
        Uart_Print("--- END CSV DUMP ---\r\n");
    } else if (strcmp(upper, "CLEARLOG") == 0) {
        if (Storage_ClearLogs() == 0) {
            Uart_Print("[PASS] Logs erased.\r\n");
        } else {
            Uart_Print("[FAIL] ClearLogs failed!\r\n");
        }
    } else {
        snprintf(msg, sizeof(msg), "[ERR] Unknown command: \"%s\" (type HELP)\r\n", cmd);
        Uart_Print(msg);
    }
}

void setup(void)
{
    HAL_Delay(50U);
    BuzzerLed_Init();
    IR_Tx_Init();
    Control_Init();

    Uart_Print("\r\n=====================================================\r\n");
    Uart_Print("Member B Phase-1 Full Demo (STM32F103C8T6)\r\n");
    Uart_Print("W25Q64 + VS1838B + 38kHz IR TX + Buzzer + LEDs\r\n");
    Uart_Print("=====================================================\r\n");

    if (Storage_Init(&g_cfg) == 0) {
        g_storage_ok = 1U;
        BuzzerLed_SetStorageError(0U);
    } else {
        g_storage_ok = 0U;
        BuzzerLed_SetStorageError(1U);
        Uart_Print("[FAIL] W25Q64 init failed! Check SPI1 wiring.\r\n");
    }

    if (BH1750_Init() == 0) {
        g_bh1750_ok = 1U;
        HAL_Delay(180U);
    }

    cmd_status();
    IR_Rx_Start();
    print_help();
    BuzzerLed_BeepOnce();
    uart_start_rx_it();
}

void loop(void)
{
    if (s_rx_ready) {
        char cmd_copy[64];
        __disable_irq();
        strncpy(cmd_copy, s_rx_line, sizeof(cmd_copy) - 1U);
        cmd_copy[sizeof(cmd_copy) - 1U] = '\0';
        s_rx_len   = 0U;
        s_rx_ready = 0U;
        __enable_irq();

        handle_command(cmd_copy);
    }

    if (IR_Rx_IsReady()) {
        uint16_t cnt = IR_Rx_Fetch(s_ir_work_buf, IR_MAX_PULSES);
        char msg[128];

        if (cnt >= 4U) {
            if (g_learn_slot > 0U) {
                uint8_t slot = g_learn_slot;
                uint16_t verify_cnt = 0U;
                g_learn_slot = 0U;
                BuzzerLed_SetLearnMode(0U);

                if (Storage_SaveIrSlot(slot, s_ir_work_buf, cnt) == 0 &&
                    Storage_LoadIrSlot(slot, s_ir_verify_buf, IR_MAX_PULSES, &verify_cnt) == 0 &&
                    verify_cnt == cnt &&
                    memcmp(s_ir_work_buf, s_ir_verify_buf, cnt * sizeof(uint16_t)) == 0) {
                    snprintf(msg, sizeof(msg),
                             "\r\n[PASS] Learned Slot %u (%u pulses) saved & verified!\r\n",
                             (unsigned)slot, (unsigned)cnt);
                    Uart_Print(msg);
                    print_ir_frame(s_ir_work_buf, cnt, 16U);
                    BuzzerLed_BlinkSuccess3x();
                } else {
                    Uart_Print("\r\n[FAIL] Save IR slot failed!\r\n");
                }
            } else {
                snprintf(msg, sizeof(msg), "\r\n[IR RX] Captured %u pulses:\r\n", (unsigned)cnt);
                Uart_Print(msg);
                print_ir_frame(s_ir_work_buf, cnt, 12U);
            }
        }
    }

    BuzzerLed_TaskTick();
}
