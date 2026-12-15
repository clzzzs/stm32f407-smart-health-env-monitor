#include "my_main.h"

/* =====================================================================
 * 一、串口无锁环形接收缓冲 (128 字节, 彻底解决 HAL 串口收发抢锁卡死问题!)
 * ===================================================================== */
#define UART_RX_BUF_SIZE    128U

static uint32_t s_oled_tick = 0U;
static volatile uint8_t  s_rx_ring[UART_RX_BUF_SIZE]; /* 环形字节队列 */
static volatile uint16_t s_rx_head = 0U;              /* 中断写入下标 */
static volatile uint16_t s_rx_tail = 0U;              /* 主循环读出下标 */

static char     s_cmd_line[96];                       /* 拼好的单行命令字符串 */
static uint8_t  s_cmd_len = 0U;                       /* 当前已拼入字符数 */

/* =====================================================================
 * 二、系统运行核心状态变量
 * ===================================================================== */
static SysConfig_t s_cfg;                             /* W25Q64 扇区 0 系统配置 */
static uint8_t     s_learn_slot = 0U;                 /* 0=普通模式, 1~8=正在等录码到该槽位 */
static uint16_t    s_ir_buf[IR_MAX_PULSES];           /* 800 字节红外脉宽共用缓存 */

/* ---------------------------------------------------------------------
 * 串口接收中断服务函数 (在 stm32f1xx_it.c 的 USART1_IRQHandler 中调用)
 * 原理: 只要硬件收到 1 字节 (RXNE=1) 或溢出 (ORE=1), 直接读 USART1->DR 取出字节
 *       并写入环形队列, 全程不碰 huart1.Lock, 永不与 printf() 冲突!
 * --------------------------------------------------------------------- */
void MyMain_UartRxISR(void)
{
    uint32_t sr = USART1->SR;

    /* 检查接收非空(RXNE)或过载错误(ORE): 读 SR 再读 DR 可同时清掉 RXNE 和 ORE */
    if ((sr & (USART_SR_RXNE | USART_SR_ORE)) != 0U)
    {
        uint8_t ch   = (uint8_t)(USART1->DR & 0xFFU);
        uint16_t next = (uint16_t)((s_rx_head + 1U) % UART_RX_BUF_SIZE);

        /* 只要队列没满, 就把字节塞进去 */
        if (next != s_rx_tail)
        {
            s_rx_ring[s_rx_head] = ch;
            s_rx_head = next;
        }
    }
}

/* 打印全部可用命令菜单 */
static void print_help(void)
{
    printf("\r\n================ Member B Console Commands ================\r\n");
    printf("  HELP                     : Show this menu\r\n");
    printf("  STATUS                   : Flash ID, Config, IR Slots, Logs & Lux\r\n");
    printf("  LUX                      : Read real GY-302 (BH1750) light\r\n");
    printf("  GREE HEAT/COOL <16-30>   : Send 279-pulse Gree AC command\r\n");
    printf("  GREE OFF                 : Send Gree Power OFF\r\n");
    printf("  MIDEA HEAT/COOL <17-30>  : Send Midea R05D AC command\r\n");
    printf("  MIDEA OFF                : Send Midea Power OFF\r\n");
    printf("  BRAND GREE / MIDEA       : Save default AC brand to Flash\r\n");
    printf("  IRMODE STD / LEARN       : Switch IR engine (Std vs W25Q64 Slots)\r\n");
    printf("  LEARN <1-8>              : Learn remote -> save to W25Q64 Slot 1-8\r\n");
    printf("  SEND <1-8>               : Replay W25Q64 Slot 1-8 via PA8\r\n");
    printf("  DECODE <1-8>             : Decode Gree Frame 1 & 2 in Slot 1-8\r\n");
    printf("  ALARM <0|1|2>            : Test alarm (0=Off, 1=Yellow, 2=RedCrit)\r\n");
    printf("  SET_T <16-32>            : Save t_base to W25Q64 Sector 0\r\n");
    printf("  SIM <T> <HR> <SpO2>      : Run 6-scene control (auto uses REAL BH1750!)\r\n");
    printf("     e.g. SIM 28 108 97 | SIM 21 80 91 | SIM 24 75 98 | SIM 25 0 0\r\n");
    printf("  SYNC / DUMP / CLEARLOG   : Mark 0xFF->0x00 / Export CSV / Clear logs\r\n");
    printf("===========================================================\r\n");
}

/* 打印系统全景状态 */
static void print_status(void)
{
    uint8_t  id[3] = {0};
    uint16_t lux   = BH1750_ReadLux();
    uint8_t  slot;

    W25Q64_ReadID(id);
    printf("\r\n---------------- SYSTEM STATUS ----------------\r\n");
    printf("W25Q64  : ID = %02X %02X %02X\r\n", id[0], id[1], id[2]);
    printf("Config  : t_base=%d.%d C, Brand=%s, IRMode=%s\r\n",
           s_cfg.t_base_x10 / 10, s_cfg.t_base_x10 % 10,
           (s_cfg.ac_brand == AC_BRAND_MIDEA) ? "MIDEA" : "GREE",
           (g_ctrl.use_learned == 1U) ? "LEARNED_SLOTS" : "STD_PROTOCOL");
    printf("BH1750  : Lux = %u lx (%s)\r\n", lux, BH1750_IsNight(lux) ? "NIGHT" : "DAY");
    printf("Control : Scene=%u, T_set=%d.%d C, AC=%s, Alarm=%u, CoolLock=%u\r\n",
           g_ctrl.scene_id, g_ctrl.t_set_x10 / 10, g_ctrl.t_set_x10 % 10,
           (g_ctrl.ac_state == AC_STATE_COOL) ? "COOL" :
           ((g_ctrl.ac_state == AC_STATE_HEAT) ? "HEAT" : "OFF"),
           g_ctrl.alarm_lvl, g_ctrl.cool_locked);
    printf("Logs    : Total=%lu, Unuploaded=%lu\r\n",
           Storage_GetLogTotal(), Storage_GetLogUnuploaded());

    /* 遍历打印 8 个红外槽位分别存了多少个脉宽点 */
    printf("IR Slots:");
    for (slot = 1; slot <= STORAGE_IR_SLOT_MAX; slot++)
    {
        uint16_t cnt = Storage_LoadIrSlot(slot, s_ir_buf, 0U);
        printf(" [%u:%u]", slot, cnt);
    }
    printf("\r\n-----------------------------------------------\r\n");
}

/* 解析并执行一条完整的串口命令 */
static void handle_command(char *cmd)
{
    int v1 = 0, v2 = 0, v3 = 0;

    if (strcmp(cmd, "HELP") == 0)
    {
        print_help();
    }
    else if (strcmp(cmd, "STATUS") == 0)
    {
        print_status();
    }
    else if (strcmp(cmd, "LUX") == 0)
    {
        uint16_t lux = BH1750_ReadLux();
        printf("[BH1750] Lux = %u lx (%s)\r\n", lux, BH1750_IsNight(lux) ? "NIGHT" : "DAY");
    }
    else if (sscanf(cmd, "GREE HEAT %d", &v1) == 1)
    {
        IR_Rx_Pause();
        BuzzerLed_BeepOnce();
        IR_Tx_SendGree(1U, IR_GREE_MODE_HEAT, (uint8_t)v1);
        IR_Rx_Restart();
        printf("[IR TX] Sent GREE HEAT %d C (279 pulses)\r\n", v1);
    }
    else if (sscanf(cmd, "GREE COOL %d", &v1) == 1)
    {
        IR_Rx_Pause();
        BuzzerLed_BeepOnce();
        IR_Tx_SendGree(1U, IR_GREE_MODE_COOL, (uint8_t)v1);
        IR_Rx_Restart();
        printf("[IR TX] Sent GREE COOL %d C (279 pulses)\r\n", v1);
    }
    else if (strcmp(cmd, "GREE OFF") == 0)
    {
        IR_Rx_Pause();
        BuzzerLed_BeepOnce();
        IR_Tx_SendGree(0U, IR_GREE_MODE_HEAT, 25U);
        IR_Rx_Restart();
        printf("[IR TX] Sent GREE OFF (279 pulses)\r\n");
    }
    else if (sscanf(cmd, "MIDEA HEAT %d", &v1) == 1)
    {
        IR_Rx_Pause();
        BuzzerLed_BeepOnce();
        IR_Tx_SendMidea(1U, IR_MIDEA_MODE_HEAT, (uint8_t)v1);
        IR_Rx_Restart();
        printf("[IR TX] Sent MIDEA HEAT %d C\r\n", v1);
    }
    else if (sscanf(cmd, "MIDEA COOL %d", &v1) == 1)
    {
        IR_Rx_Pause();
        BuzzerLed_BeepOnce();
        IR_Tx_SendMidea(1U, IR_MIDEA_MODE_COOL, (uint8_t)v1);
        IR_Rx_Restart();
        printf("[IR TX] Sent MIDEA COOL %d C\r\n", v1);
    }
    else if (strcmp(cmd, "MIDEA OFF") == 0)
    {
        IR_Rx_Pause();
        BuzzerLed_BeepOnce();
        IR_Tx_SendMidea(0U, IR_MIDEA_MODE_COOL, 25U);
        IR_Rx_Restart();
        printf("[IR TX] Sent MIDEA OFF\r\n");
    }
    else if (strcmp(cmd, "BRAND GREE") == 0)
    {
        s_cfg.ac_brand = AC_BRAND_GREE;
        Storage_SaveConfig(&s_cfg);
        printf("[CFG] Default AC brand saved: GREE\r\n");
    }
    else if (strcmp(cmd, "BRAND MIDEA") == 0)
    {
        s_cfg.ac_brand = AC_BRAND_MIDEA;
        Storage_SaveConfig(&s_cfg);
        printf("[CFG] Default AC brand saved: MIDEA\r\n");
    }
    else if (strcmp(cmd, "IRMODE STD") == 0)
    {
        Control_SetUseLearned(0U);
        printf("[CTRL] IR Engine = Standard Protocol (Gree/Midea dynamic temp)\r\n");
    }
    else if (strcmp(cmd, "IRMODE LEARN") == 0)
    {
        Control_SetUseLearned(1U);
        printf("[CTRL] IR Engine = W25Q64 Learned Slots (1=COOL, 2=HEAT, 3=OFF)\r\n");
    }
    else if (sscanf(cmd, "LEARN %d", &v1) == 1 && v1 >= 1 && v1 <= 8)
    {
        s_learn_slot = (uint8_t)v1;
        BuzzerLed_SetLearnMode(1U);
        IR_Rx_Restart();
        printf("[LEARN] Waiting for remote on PA0 -> W25Q64 Slot %d (Blue LED fast blink)...\r\n", v1);
    }
    else if (sscanf(cmd, "SEND %d", &v1) == 1 && v1 >= 1 && v1 <= 8)
    {
        uint16_t cnt = Storage_LoadIrSlot((uint8_t)v1, s_ir_buf, IR_MAX_PULSES);
        if (cnt >= 20U)
        {
            IR_Rx_Pause();
            BuzzerLed_BeepOnce();
            IR_Tx_SendRaw(s_ir_buf, cnt);
            IR_Rx_Restart();
            printf("[IR TX] Replayed Slot %d (%u pulses)\r\n", v1, cnt);
        }
        else
        {
            printf("[ERR] Slot %d is empty!\r\n", v1);
        }
    }
    else if (sscanf(cmd, "DECODE %d", &v1) == 1 && v1 >= 1 && v1 <= 8)
    {
        uint16_t cnt = Storage_LoadIrSlot((uint8_t)v1, s_ir_buf, IR_MAX_PULSES);
        printf("[SLOT %d] total = %u pulses\r\n", v1, cnt);
        if (cnt >= 139U) { IR_Rx_PrintGreeDecode(&s_ir_buf[0], 139U); }
        if (cnt >= 279U) { IR_Rx_PrintGreeDecode(&s_ir_buf[140], 139U); }
    }
    else if (sscanf(cmd, "ALARM %d", &v1) == 1 && v1 >= 0 && v1 <= 2)
    {
        BuzzerLed_SetAlarm((uint8_t)v1);
        printf("[ALARM] Level set to %d\r\n", v1);
    }
    else if (sscanf(cmd, "SET_T %d", &v1) == 1 && v1 >= 16 && v1 <= 32)
    {
        s_cfg.t_base_x10 = (int16_t)(v1 * 10);
        Storage_SaveConfig(&s_cfg);
        printf("[CFG] t_base saved to W25Q64 Sector 0: %d.0 C\r\n", v1);
    }
    else if (sscanf(cmd, "SIM %d %d %d", &v1, &v2, &v3) == 3)
    {
        /* 模拟室温/心率/血氧, 但光照度自动读取你真实的 BH1750 传感器! */
        EnvInput_t    env;
        VitalsInput_t vitals;

        env.temp_x10 = (int16_t)(v1 * 10);
        env.humi_x10 = 550U;
        env.lux      = BH1750_ReadLux();
        env.is_night = BH1750_IsNight(env.lux);

        vitals.finger_on = (v2 > 0 && v3 > 0) ? 1U : 0U;
        vitals.hr        = (uint8_t)v2;
        vitals.spo2      = (uint8_t)v3;

        Control_Step(&s_cfg, &env, &vitals);
    }
    else if (strcmp(cmd, "SYNC") == 0)
    {
        uint32_t n = Storage_SyncLogs();
        printf("[SYNC] Done! Marked %lu record(s) 0xFF -> 0x00.\r\n", n);
    }
    else if (strcmp(cmd, "DUMP") == 0)
    {
        Storage_DumpCsv();
    }
    else if (strcmp(cmd, "CLEARLOG") == 0)
    {
        Storage_ClearLogs();
        printf("[LOG] All log sectors cleared!\r\n");
    }
    else
    {
        printf("[WARN] Unknown command: '%s' (type HELP)\r\n", cmd);
    }
}

/* 从环形缓冲逐字节取出字符, 遇到回车/换行就拼成一行命令交出去执行 */
static void poll_uart_console(void)
{
    while (s_rx_tail != s_rx_head)
    {
        uint8_t ch = s_rx_ring[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1U) % UART_RX_BUF_SIZE);

        if (ch == '\r' || ch == '\n')
        {
            if (s_cmd_len > 0U)
            {
                s_cmd_line[s_cmd_len] = '\0';
                handle_command(s_cmd_line);
                s_cmd_len = 0U;
            }
        }
        else if (s_cmd_len < (sizeof(s_cmd_line) - 1U))
        {
            /* 自动把小写字母转成大写, 电脑发 help 或 HELP 都能认! */
            if (ch >= 'a' && ch <= 'z')
            {
                ch = (uint8_t)(ch - 'a' + 'A');
            }
            s_cmd_line[s_cmd_len] = (char)ch;
            s_cmd_len++;
        }
    }
}

/* =====================================================================
 * 三、主程序入口 setup() 与 loop()
 * ===================================================================== */
void setup(void)
{
    printf("\r\n=====================================================\r\n");
    printf("   Member B Full Standalone System (clz_part v1.0)   \r\n");
    printf("   W25Q64 + BH1750 + IR TX/RX + Buzzer/LED + Brain   \r\n");
    printf("=====================================================\r\n");

    Storage_Init(&s_cfg);
    BH1750_Init();
	  OLED_Init();
    OLED_ShowLine16(1, "Smart AC Monitor");
    OLED_ShowLine16(2, "I2C2 Bus Ready! ");
    BuzzerLed_Init();
    IR_Tx_Init();
    IR_Rx_Init();
    Control_Init();

    /* 只开启硬件 RXNE 接收中断 (绝不调 HAL_UART_Receive_IT, 永不抢锁卡死!) */
    __HAL_UART_ENABLE_IT(&huart1, UART_IT_RXNE);

    BuzzerLed_BeepOnce();
    print_status();
    print_help();
}

void loop(void)
{
    /* 1. 非阻塞刷新声光报警与蓝灯心跳 */
    BuzzerLed_Tick();

    /* 2. 轮询环形队列, 处理电脑串口助手发来的命令 */
    poll_uart_console();

    /* 3. 处理 VS1838B 捕获到的红外遥控器信号 */
    if (IR_Rx_IsReady() == 1U)
    {
        uint16_t cnt = IR_Rx_GetFrame(s_ir_buf, IR_MAX_PULSES);

        if (s_learn_slot >= 1U && s_learn_slot <= 8U)
        {
            /* 处于 LEARN 模式: 保存进指定 W25Q64 槽位并退出学习态 */
            Storage_SaveIrSlot(s_learn_slot, s_ir_buf, cnt);
            BuzzerLed_SetLearnMode(0U);
            BuzzerLed_BeepOnce();
            printf("[PASS] Learned Slot %u (%u pulses) saved to W25Q64!\r\n", s_learn_slot, cnt);
            IR_Rx_PrintGreeDecode(s_ir_buf, cnt);
            s_learn_slot = 0U;
        }
        else
        {
            /* 非学习态收到遥控器信号: 仅顺手打印一下调试信息 */
            printf("[IR RX] Captured %u pulses (use LEARN <1-8> to save)\r\n", cnt);
        }

        IR_Rx_Restart();
    }
		
		/* 4. 每 500ms 刷新一次 OLED, 验证 BH1750 与 OLED 共用 I2C2 丝滑不冲突! */
    if ((HAL_GetTick() - s_oled_tick) >= 500U)
    {
        char line_buf[20];
        uint16_t lux = BH1750_ReadLux();
        s_oled_tick = HAL_GetTick();

        snprintf(line_buf, sizeof(line_buf), "Lux:%4u  %s",
                 lux, BH1750_IsNight(lux) ? "NIGHT" : "DAY  ");
        OLED_ShowLine16(3, line_buf);

        snprintf(line_buf, sizeof(line_buf), "Tset:%d.%dC AC:%s",
                 g_ctrl.t_set_x10 / 10, g_ctrl.t_set_x10 % 10,
                 (g_ctrl.ac_state == AC_STATE_COOL) ? "CL" :
                 ((g_ctrl.ac_state == AC_STATE_HEAT) ? "HT" : "OF"));
        OLED_ShowLine16(4, line_buf);
    }
}
