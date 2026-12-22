#include "my_main.h"
#include "i2c.h"    /* 引入 hi2c2, 用于开机及 SCAN 命令扫描 I2C2 总线设备 */

/* =====================================================================
 * 一、串口无锁环形接收缓冲 (128 字节, 彻底解决 HAL 串口收发抢锁卡死问题!)
 * ===================================================================== */
#define UART_RX_BUF_SIZE    128U

static uint32_t s_env_tick  = 0U;                     /* 500ms 传感器数据刷新锚点 */
static uint32_t s_ctrl_tick = 0U;                     /* 3000ms 自动闭环决策锚点 */
static volatile uint8_t  s_rx_ring[UART_RX_BUF_SIZE]; /* 环形字节队列 */
static volatile uint16_t s_rx_head = 0U;              /* 中断写入下标 */
static volatile uint16_t s_rx_tail = 0U;              /* 主循环读出下标 */

static char     s_cmd_line[96];                       /* 拼好的单行命令字符串 */
static uint8_t  s_cmd_len = 0U;                       /* 当前已拼入字符数 */
static uint32_t s_rx_last_tick = 0U;                  /* 最近一次收到串口字符的时间戳 (用于无换行自动提交) */

/* =====================================================================
 * 二、系统运行核心状态变量
 * ===================================================================== */
static SysConfig_t   s_cfg;                           /* W25Q64 扇区 0 系统配置 */
static EnvInput_t    s_env;                           /* 实时微环境输入 (DHT20 + BH1750) */
static VitalsInput_t s_vitals;                        /* 生命体征输入 (待队友 A MAX30102 填入, 支持串口模拟) */
static uint16_t      s_ir_buf[IR_MAX_PULSES];         /* 800 字节红外脉宽共用缓存 */

/* 从真实 DHT20 与真实 BH1750 刷新当前微环境结构体 */
static void refresh_env_sensors(void)
{
    s_env.temp_x10 = DHT20_GetTempX10();
    s_env.humi_x10 = DHT20_GetHumiX10();
    s_env.lux      = BH1750_ReadLux();
    s_env.is_night = BH1750_IsNight(s_env.lux);
}

/* ---------------------------------------------------------------------
 * 串口接收中断服务函数 (在 stm32f1xx_it.c 的 USART1_IRQHandler 中调用)
 * 原理: 只要硬件收到 1 字节 (RXNE=1) 或溢出 (ORE=1), 直接读 USART1->DR 取出字节
 *       并写入环形队列, 全程不碰 huart1.Lock, 永不与 printf() 冲突!
 * --------------------------------------------------------------------- */
void MyMain_UartRxISR(void)
{
    uint32_t sr = USART1->SR;

    /* 检查接收非空(RXNE)或过载/帧/噪声错误(ORE/FE/NE): 读 SR 再读 DR 可统一清除错误标志 */
    if ((sr & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE)) != 0U)
    {
        uint8_t ch = (uint8_t)(USART1->DR & 0xFFU);

        if ((sr & (USART_SR_RXNE | USART_SR_ORE)) != 0U)
        {
            uint16_t next = (uint16_t)((s_rx_head + 1U) % UART_RX_BUF_SIZE);
            /* 只要队列没满, 就把字节塞进去 */
            if (next != s_rx_tail)
            {
                s_rx_ring[s_rx_head] = ch;
                s_rx_head = next;
            }
        }
    }
}

/* 扫描硬件 I2C2 (PB10/PB11) 总线上的所有 7 位从机地址 */
static void scan_i2c2_bus(void)
{
    uint8_t addr;
    uint8_t found = 0U;

    printf("I2C2 Scan:");
    for (addr = 0x08U; addr <= 0x77U; addr++)
    {
        if (HAL_I2C_IsDeviceReady(&hi2c2, (uint16_t)(addr << 1), 1U, 5U) == HAL_OK)
        {
            const char *tag = "";
            if (addr == 0x23U)      { tag = "(BH1750)"; }
            else if (addr == 0x38U) { tag = "(DHT20)";  }
            else if (addr == 0x3CU) { tag = "(OLED)";   }
            printf(" 0x%02X%s", addr, tag);
            found++;
        }
    }
    if (found == 0U)
    {
        printf(" (none)");
    }
    printf("\r\n");
}

/* 打印全部可用命令菜单 */
static void print_help(void)
{
    printf("\r\n================ Member B Console Commands ================\r\n");
    printf("  HELP                     : Show this menu\r\n");
    printf("  STATUS                   : Flash ID, Config, IR Slots, Logs & Lux\r\n");
    printf("  LUX                      : Read real GY-302 (BH1750) light\r\n");
    printf("  DHT                      : Read real DHT20 temp & humidity\r\n");
    printf("  SCAN                     : Scan all 7-bit devices on I2C2 bus\r\n");
    printf("  GREE HEAT/COOL <16-30>   : Send 279-pulse Gree AC command\r\n");
    printf("  GREE OFF                 : Send Gree Power OFF\r\n");
    printf("  MIDEA HEAT/COOL <17-30>  : Send Midea R05D AC command\r\n");
    printf("  MIDEA OFF                : Send Midea Power OFF\r\n");
    printf("  BRAND GREE/MIDEA/LRN1/LRN2 : Save default AC brand to Flash\r\n");
    printf("  CLEARIR <1-8|ALL>        : Erase learned IR slot(s) in W25Q64\r\n");
    printf("  PAGE <0-2>               : Switch OLED page (0=Mon,1=Rem,2=Cfg)\r\n");
    printf("  VITALS <hr> <spo2>       : Set live HR/SpO2 (0 0 = no finger)\r\n");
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
    printf("Config  : t_base=%d.%d C, Brand=%s, Mode=%s, IRMode=%s\r\n",
           s_cfg.t_base_x10 / 10, s_cfg.t_base_x10 % 10,
           Control_GetBrandName(s_cfg.ac_brand),
           (s_cfg.ctrl_mode == 1U) ? "MANUAL" : "AUTO",
           (g_ctrl.use_learned == 1U) ? "LEARNED_SLOTS" : "STD_PROTOCOL");
    printf("DHT20   : %s, T=%d.%d C, H=%u.%u %%\r\n",
           DHT20_IsOnline() ? "ONLINE" : "OFFLINE",
           DHT20_GetTempX10() / 10,
           (DHT20_GetTempX10() >= 0 ? DHT20_GetTempX10() : -DHT20_GetTempX10()) % 10,
           DHT20_GetHumiX10() / 10U, DHT20_GetHumiX10() % 10U);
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
    printf("\r\n");
    printf("Learned : LRN1[C:%s H:%s O:%s]  LRN2[C:%s H:%s O:%s]\r\n",
           Storage_IsIrSlotValid(1U) ? "OK" : "--",
           Storage_IsIrSlotValid(2U) ? "OK" : "--",
           Storage_IsIrSlotValid(3U) ? "OK" : "--",
           Storage_IsIrSlotValid(4U) ? "OK" : "--",
           Storage_IsIrSlotValid(5U) ? "OK" : "--",
           Storage_IsIrSlotValid(6U) ? "OK" : "--");
    scan_i2c2_bus();
    DHT20_PrintDebug();
    printf("-----------------------------------------------\r\n");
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
    else if (strcmp(cmd, "DHT") == 0)
    {
        int16_t  t_x10 = 0;
        uint16_t h_x10 = 0U;
        if (DHT20_ReadBlocking(&t_x10, &h_x10) == 1U)
        {
            printf("[DHT20] T=%d.%d C, H=%u.%u %% (ONLINE)\r\n",
                   t_x10 / 10, (t_x10 >= 0 ? t_x10 : -t_x10) % 10,
                   h_x10 / 10U, h_x10 % 10U);
            refresh_env_sensors();
        }
        else
        {
            printf("[DHT20] Read failed (OFFLINE or CRC error)\r\n");
            DHT20_PrintDebug();
        }
    }
    else if (strcmp(cmd, "SCAN") == 0)
    {
        scan_i2c2_bus();
        DHT20_PrintDebug();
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
    else if (strcmp(cmd, "BRAND LRN1") == 0 || strcmp(cmd, "BRAND LEARN") == 0)
    {
        s_cfg.ac_brand = AC_BRAND_LRN1;
        Storage_SaveConfig(&s_cfg);
        printf("[CFG] Default AC brand saved: LRN1 (W25Q64 Slots 1=COOL,2=HEAT,3=OFF)\r\n");
    }
    else if (strcmp(cmd, "BRAND LRN2") == 0)
    {
        s_cfg.ac_brand = AC_BRAND_LRN2;
        Storage_SaveConfig(&s_cfg);
        printf("[CFG] Default AC brand saved: LRN2 (W25Q64 Slots 4=COOL,5=HEAT,6=OFF)\r\n");
    }
    else if (strcmp(cmd, "CLEARIR ALL") == 0)
    {
        uint8_t s;
        for (s = 1U; s <= STORAGE_IR_SLOT_MAX; s++)
        {
            Storage_ClearIrSlot(s);
        }
        UI_RefreshSlotCache();
        printf("[IR] All W25Q64 IR slots (1-8) erased!\r\n");
    }
    else if (sscanf(cmd, "CLEARIR %d", &v1) == 1 && v1 >= 1 && v1 <= 8)
    {
        Storage_ClearIrSlot((uint8_t)v1);
        UI_RefreshSlotCache();
        printf("[IR] Erased W25Q64 Slot %d!\r\n", v1);
    }
    else if (sscanf(cmd, "PAGE %d", &v1) == 1 && v1 >= 0 && v1 <= 2)
    {
        UI_SetPage((uint8_t)v1);
        printf("[UI] Switched OLED to page %d\r\n", v1);
    }
    else if (sscanf(cmd, "VITALS %d %d", &v1, &v2) == 2)
    {
        s_vitals.finger_on = (v1 > 0 && v2 > 0) ? 1U : 0U;
        s_vitals.hr        = (v1 > 0) ? (uint8_t)v1 : 0U;
        s_vitals.spo2      = (v2 > 0) ? (uint8_t)v2 : 0U;
        printf("[VITALS] finger=%u, HR=%u, SpO2=%u\r\n",
               s_vitals.finger_on, s_vitals.hr, s_vitals.spo2);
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
        UI_StartLearn((uint8_t)v1);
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
        s_env.temp_x10 = (int16_t)(v1 * 10);
        s_env.humi_x10 = DHT20_GetHumiX10();
        s_env.lux      = BH1750_ReadLux();
        s_env.is_night = BH1750_IsNight(s_env.lux);

        s_vitals.finger_on = (v2 > 0 && v3 > 0) ? 1U : 0U;
        s_vitals.hr        = (v2 > 0) ? (uint8_t)v2 : 0U;
        s_vitals.spo2      = (v3 > 0) ? (uint8_t)v3 : 0U;

        Control_Step(&s_cfg, &s_env, &s_vitals);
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

/* 从环形缓冲逐字节取出字符, 遇到回车/换行或空闲 50ms 自动提交命令 (兼容 VOFA+ 不勾选发送换行!) */
static void poll_uart_console(void)
{
    /* 轮询兜底: 若未进中断但硬件寄存器已收到字节/置错误标志, 直接就地取出 */
    if ((USART1->SR & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE)) != 0U)
    {
        MyMain_UartRxISR();
    }

    while (s_rx_tail != s_rx_head)
    {
        uint8_t ch = s_rx_ring[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1U) % UART_RX_BUF_SIZE);

        if (ch == '\r' || ch == '\n')
        {
            if (s_cmd_len > 0U)
            {
                while (s_cmd_len > 0U && s_cmd_line[s_cmd_len - 1U] == ' ')
                {
                    s_cmd_len--;
                }
                if (s_cmd_len > 0U)
                {
                    s_cmd_line[s_cmd_len] = '\0';
                    handle_command(s_cmd_line);
                }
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
            s_rx_last_tick = HAL_GetTick();
        }
    }

    /* 若串口助手未发送 \r\n, 停顿满 50ms 自动提交当前缓冲命令 */
    if ((s_cmd_len > 0U) && ((HAL_GetTick() - s_rx_last_tick) >= 50U))
    {
        while (s_cmd_len > 0U && s_cmd_line[s_cmd_len - 1U] == ' ')
        {
            s_cmd_len--;
        }
        if (s_cmd_len > 0U)
        {
            s_cmd_line[s_cmd_len] = '\0';
            handle_command(s_cmd_line);
        }
        s_cmd_len = 0U;
    }
}

/* =====================================================================
 * 三、主程序入口 setup() 与 loop()
 * ===================================================================== */
void setup(void)
{
    printf("\r\n=====================================================\r\n");
    printf("   Member B Full Standalone System (clz_F407 168MHz)   \r\n");
    printf("   W25Q64+BH1750+DHT20+OLED+4Key+IR TX/RX+Buzzer/LED   \r\n");
    printf("=====================================================\r\n");

    Storage_Init(&s_cfg);
    BH1750_Init();
    OLED_Init();
    DHT20_Init();       /* 放在 OLED_Init() 之后, 确保 DHT20 上电稳定时间充足(>300ms) */
    BuzzerLed_Init();
    Key_Init();
    IR_Tx_Init();
    IR_Rx_Init();
    Control_Init();
    UI_Init(&s_cfg);

    /* 初始化环境输入(真实 DHT20 + BH1750)与体征输入(默认未佩戴防误报) */
    refresh_env_sensors();
    s_vitals.finger_on = 0U;
    s_vitals.hr        = 0U;
    s_vitals.spo2      = 0U;

    s_env_tick  = HAL_GetTick();
    s_ctrl_tick = HAL_GetTick();

    /* 清掉上电残留的接收/错误标志, 确保 NVIC 使能, 并只开 RXNE 中断 (不抢锁!) */
    {
        volatile uint32_t dummy_sr = USART1->SR;
        volatile uint32_t dummy_dr = USART1->DR;
        (void)dummy_sr;
        (void)dummy_dr;
    }
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    __HAL_UART_ENABLE_IT(&huart1, UART_IT_RXNE);

    BuzzerLed_BeepOnce();
    print_status();
    print_help();
}

void loop(void)
{
    uint32_t now = HAL_GetTick();
    uint8_t  learn_slot;

    /* 1. 非阻塞节拍: 声光报警、10ms 按键消抖、DHT20 异步采集 */
    BuzzerLed_Tick();
    Key_Tick();
    DHT20_Tick();

    /* 2. 轮询环形队列, 处理电脑串口助手发来的命令 */
    poll_uart_console();

    /* 3. 处理 HX1838/VS1838B 捕获到的红外遥控器信号 (与 OLED 学习弹窗联动) */
    if (IR_Rx_IsReady() == 1U)
    {
        uint16_t cnt = IR_Rx_GetFrame(s_ir_buf, IR_MAX_PULSES);
        learn_slot = UI_GetLearnSlot();

        if (learn_slot >= 1U && learn_slot <= STORAGE_IR_SLOT_MAX)
        {
            /* 处于 LEARN 模式: 保存进指定 W25Q64 槽位并触发 1.2s SAVED 弹窗 */
            Storage_SaveIrSlot(learn_slot, s_ir_buf, cnt);
            BuzzerLed_BeepOnce();
            printf("[PASS] Learned Slot %u (%u pulses) saved to W25Q64!\r\n", learn_slot, cnt);
            IR_Rx_PrintGreeDecode(s_ir_buf, cnt);
            UI_FinishLearn(learn_slot, cnt);
        }
        else
        {
            /* 非学习态收到遥控器信号: 仅顺手打印一下调试信息 */
            printf("[IR RX] Captured %u pulses (hold SW2 or LEARN <1-8> to save)\r\n", cnt);
        }

        IR_Rx_Restart();
    }

    /* 4. 每 500ms 从真实 DHT20 + BH1750 刷新环境结构体 */
    if ((now - s_env_tick) >= 500U)
    {
        s_env_tick = now;
        refresh_env_sensors();
    }

    /* 5. 每 3000ms 执行一次自动闭环决策 (处于手动遥控接管模式时暂停自动) */
    if ((now - s_ctrl_tick) >= 3000U)
    {
        s_ctrl_tick = now;
        if (s_cfg.ctrl_mode == 0U)
        {
            Control_Step(&s_cfg, &s_env, &s_vitals);
        }
        if (DHT20_IsOnline() == 0U)
        {
            DHT20_PrintDebug();
        }
    }

    /* 6. 非阻塞刷新 3 页面 OLED 与按键交互 */
    UI_Tick(&s_cfg, &s_env, &s_vitals);
}
