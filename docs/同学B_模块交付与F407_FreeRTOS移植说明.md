# 同学 B 模块交付与 STM32F407 + FreeRTOS 移植说明

> **适用项目**：基于 STM32 与 FreeRTOS 的居家/病房微环境与生命体征闭环监护系统  
> **负责角色**：同学 B（闭环控温大脑 + 红外双引擎 + 分级声光报警 + W25Q64 分区存储 + BH1750 光照 + DHT20 温湿度 + 4 按键消抖 + 3 页面 OLED 界面）  
> **当前版本**：`clz_F407 v2.0`（已在 **STM32F407VET6 PCB 底板** 168 MHz 实测全功能通过，Keil 编译 `0 Error(s), 0 Warning(s)`）  
> **配套打包文件**：`同学B_代码交付包_clz_F407.zip`（已替代旧版 `clz_part.zip`）

---

## 一、交付总览与模块文件清单

### 1.1 压缩包目录结构说明

```text
同学B_代码交付包_clz_F407.zip
├── 同学B_模块交付与F407_FreeRTOS移植说明.md   # 本说明文档（v2.0 F407 PCB 版）
├── bsp_for_merge/                             # 【合体用】11 个核心业务驱动模块（23 个 .c/.h 文件，直接拷进 F407 FreeRTOS 工程）
│   ├── w25q64.c / w25q64.h
│   ├── storage.c / storage.h
│   ├── bh1750.c / bh1750.h
│   ├── dht20.c / dht20.h
│   ├── buzzer_led.c / buzzer_led.h
│   ├── key.c / key.h
│   ├── ir_tx.c / ir_tx.h
│   ├── ir_rx.c / ir_rx.h
│   ├── control.c / control.h
│   ├── oled.c / oled.h / oled_font.h
│   └── ui_oled.c / ui_oled.h
└── clz_F407_project/                          # 【完整独立工程】STM32F407VET6 PCB 实测版（已清除 .o/.crf/.axf/.uvguix 等编译垃圾）
    ├── clz_F407.ioc                           # STM32CubeMX 工程（HSE=8MHz, 168MHz, TIM6 时基）
    ├── Core/                                  # HAL 初始化与中断（含 PA10 上拉、TIM2 溢出回调、USART1 无锁接收）
    ├── Drivers/                               # STM32F4 HAL 固件库
    ├── bsp/                                   # 全部 11 个核心模块 + my_main.c/.h（25 个文件）
    └── MDK-ARM/
        ├── clz_F407.uvprojx / clz_F407.uvoptx # Keil5 工程（0 Error, 0 Warning）
        ├── startup_stm32f407xx.s
        └── clz_F407/clz_F407.hex              # 已编好的最新可直接烧录固件（102,357 B）
```

### 1.2 12 组模块职责与对外 API 速览

| 序号 | 模块文件 | 核心职责 | 对外主要接口函数 |
| :---: | :--- | :--- | :--- |
| 1 | `w25q64.c/.h` | `SPI1` Mode 0 底层驱动（10.5MHz、24位寻址、自动跨页切片写入） | `W25Q64_ReadID()`、`W25Q64_EraseSector()`、`W25Q64_ReadData()`、`W25Q64_WriteData()` |
| 2 | `storage.c/.h` | 8MB Flash 4KB 分区直管（扇区0配置 + 槽位1~8 + 26万条环形日志 + 原地 `0xFF→0x00` 补传 + CSV导出） | `Storage_Init()`、`Storage_SaveConfig()`、`Storage_LoadConfig()`、`Storage_SaveIrSlot()`、`Storage_LoadIrSlot()`、`Storage_ClearIrSlot()`、`Storage_IsIrSlotValid()`、`Storage_AppendLog()`、`Storage_SyncLogs()`、`Storage_DumpCsv()`、`Storage_ClearLogs()`、`Storage_GetLogTotal()`、`Storage_GetLogUnuploaded()` |
| 3 | `bh1750.c/.h` | `I2C2` GY-302 光照驱动（`0x23<<1 = 0x46`，纯整数 `/1.2` 换算与 `<15 lx` 昼夜判定） | `BH1750_Init()`、`BH1750_ReadLux()`、`BH1750_IsNight()` |
| 4 | `dht20.c/.h` | `I2C2` 温湿度驱动（`0x38<<1 = 0x70`，CRC8 校验、120ms 低温余量、`0xBA` 软复位自愈、非阻塞 1s 采集） | `DHT20_Init()`、`DHT20_ReadBlocking()`、`DHT20_Tick()`、`DHT20_GetTempX10()`、`DHT20_GetHumiX10()`、`DHT20_IsOnline()`、`DHT20_PrintDebug()` |
| 5 | `buzzer_led.c/.h` | `TIM4_CH3 (PB8)` 4kHz 无源压电蜂鸣器变频 + 红黄报警灯 + `PC13` 蓝灯心跳（非阻塞状态机） | `BuzzerLed_Init()`、`BuzzerLed_SetAlarm()`、`BuzzerLed_SetLearnMode()`、`BuzzerLed_BeepOnce()`、`BuzzerLed_Tick()` |
| 6 | `key.c/.h` | 4 按键基于 `HAL_GetTick()` 真实毫秒的 10ms 非阻塞状态机（20ms 消抖、800ms 长按、防松手误触短按） | `Key_Init()`、`Key_Tick()`、`Key_GetShort()`、`Key_GetLong()` |
| 7 | `ir_tx.c/.h` | `TIM1_CH1` 38kHz/33% PWM + `TIM3` 1µs 延时；格力 279 脉冲双子帧 + 美的 `R05D` + 原始脉宽回放 | `IR_Tx_Init()`、`IR_Tx_DelayUs()`、`IR_Tx_Mark()`、`IR_Tx_Space()`、`IR_Tx_SendRaw()`、`IR_Tx_SendGree()`、`IR_Tx_SendMidea()` |
| 8 | `ir_rx.c/.h` | `TIM2_CH1 (PA0)` 1µs 输入捕获 + 50ms 超时 + `<1500µs` 抗顶灯滤波 + `200µs` 展宽补偿 + 格力双子帧解码 | `IR_Rx_Init()`、`IR_Rx_Pause()`、`IR_Rx_Restart()`、`IR_Rx_IsReady()`、`IR_Rx_GetFrame()`、`IR_Rx_PrintGreeDecode()`、`IR_Rx_OnTim2Overflow()` |
| 9 | `control.c/.h` | 6 场景闭环大脑 + 4 档品牌分发（`GREE / MIDEA / LRN1 / LRN2`）+ 空槽位防串台保护 + 60s 停机防抖 | `Control_Init()`、`Control_SetUseLearned()`、`Control_GetBrandName()`、`Control_GetLearnedSlot()`、`Control_NextBrand()`、`Control_Step()`、`Control_ManualAction()` |
| 10 | `oled.c/.h` + `oled_font.h` | `I2C2` SSD1306 驱动（`0x3C<<1 = 0x78`），行缓存 + 128B 整页突发写，零闪烁且释放主循环 | `OLED_Init()`、`OLED_Clear()`、`OLED_ShowChar()`、`OLED_ShowString()`、`OLED_ShowLine16()` |
| 11 | `ui_oled.c/.h` | 3 页面 OLED 智能监护 + 实时空调遥控器（停手 500ms 发码）+ 红外学习弹窗（`[OK]/[--]` 防呆） | `UI_Init()`、`UI_SetPage()`、`UI_StartLearn()`、`UI_FinishLearn()`、`UI_GetLearnSlot()`、`UI_RefreshSlotCache()`、`UI_Tick()` |
| 12 | `my_main.c/.h` | 单机验收入口与无锁 128B `USART1` 环形控制台（支持无 `\r\n` 50ms 自动提交；**合体时不必拷入**） | `setup()`、`loop()`、`MyMain_UartRxISR()` |

---

## 二、已实测锁定的 F407 PCB 硬件引脚与时钟配置

### 2.1 时钟与系统时基
* **主控**：STM32F407VET6（荣洋电子板载 DAPLink 核心板）
* **外部高速晶振**：**`8.000 MHz`**（**不是 25 MHz！** `PLLM=8, PLLN=336, PLLP=2` → `SYSCLK = 168 MHz`）
* **总线频率**：`APB1 = 42 MHz`（定时器 `84 MHz`），`APB2 = 84 MHz`（`TIM1 = 168 MHz`）
* **HAL 时基源**：**`TIM6`**（`SysTick` 已完全留给 FreeRTOS）

### 2.2 外设引脚与参数表

| 外设 / 模块 | PCB 引脚 | User Label | 关键配置参数与实测说明 |
| :--- | :--- | :--- | :--- |
| **板载心跳蓝灯** | `PC13` | `LED_BLUE` | 输出推挽，初始 `High`（低电平点亮；常态 500ms 闪，学习态 120ms 快闪） |
| **1 级预警黄灯** | `PB9` | `LED_YELLOW` | 输出推挽，初始 `Low`（高电平点亮） |
| **2 级危急红灯** | `PB15` | `LED_RED` | 输出推挽，初始 `Low`（高电平点亮） |
| **4kHz 贴片无源蜂鸣器** | `PB8` | — | **`TIM4_CH3` PWM**（`PSC=83` → 1MHz 计数）；`BeepOnce`=4000Hz 60ms，`ALARM_WARN`=**3800Hz** 单响，`ALARM_CRIT`=3200/4000Hz 双响 |
| **W25Q64 Flash（8MB）** | `PA5/PA6/PA7`, `PB0`(CS) | `W25Q64_CS` | `SPI1` Mode 0，`Prescaler=8`（10.5MHz），`PB0` 初始 `High`、High Speed；实测 ID `EF 40 17` |
| **I2C2 三设备共总线** | `PB10`(SCL), `PB11`(SDA) | — | Standard Mode `100000 Hz`，板载 4.7kΩ 上拉；实测扫描全部在线：**`0x23(BH1750)`、`0x38(DHT20)`、`0x3C(OLED)`** |
| **38kHz 红外发射 (`J7`)** | `PA8`（5V） | — | `TIM1_CH1` PWM，`PSC=0, ARR=4420`，`IR_PWM_DUTY_ON = 1473U`（33% 占空比） |
| **微秒发射包络定时器** | 内部无引脚 | — | `TIM3` Internal Clock，`PSC=83, ARR=65535`（1µs/tick） |
| **红外接收 (`J8`)** | `PA0`（FT 5V 容忍） | — | `TIM2_CH1` Input Capture，`PSC=83, ARR=49999`，Falling Edge，Filter=4，开 `TIM2` 中断；回调 `IR_Rx_OnTim2Overflow()` |
| **4 个独立按键** | `PB12/PB13/PB14/PD8` | `KEY1~KEY4` | 全部 `GPIO_Input` + `Pull-up`（按下低电平）：`SW1=MENU`、`SW2=PLUS`、`SW3=MINUS`、`SW4=OK` |
| **调试串口 (`USART1`)** | `PA9`(TX), `PA10`(RX) | — | `115200 8N1`，`Pull-up`，开 `USART1` 中断（无锁环形接收 + 50ms 空闲自动提交） |

> **⚠️ 核心板串口使用提醒**：该荣洋电子 F407 核心板**板载 DAPLink 的虚拟串口直接连在 `PA9/PA10`**，其 `TX` 空闲强拉高 `PA10`。调试时**请直接使用核心板左下角 `DAPLink` Type-C 口的虚拟 COM 口**（一根线同时完成下载与双向串口），无需外接 CH340 到 `J6`。

---

## 三、4 档品牌切换、防串台机制与 4 按键操作

### 3.1 4 档空调品牌与 W25Q64 红外槽位映射

| 品牌枚举 | OLED 显示 | 控制机制 | 对应 W25Q64 槽位 |
| :---: | :---: | :--- | :--- |
| `AC_BRAND_GREE (0)` | `GREE` | 标准格力 279 脉冲双子帧协议（支持 `+/-` 动态调温 `16~30℃`） | 无需槽位 |
| `AC_BRAND_MIDEA (1)` | `MIDEA` | 标准美的 `R05D` 协议（支持 `+/-` 动态调温 `17~30℃`） | 无需槽位 |
| `AC_BRAND_LRN1 (2)` | `LRN1` | 自学习品牌组 1（固定波形回放，**空槽位绝不回退发格力码**） | `Slot 1=制冷 / Slot 2=制热 / Slot 3=关机` |
| `AC_BRAND_LRN2 (3)` | `LRN2` | 自学习品牌组 2（固定波形回放，**空槽位绝不回退发格力码**） | `Slot 4=制冷 / Slot 5=制热 / Slot 6=关机` |
| — | `USER-7/8` | 预留自定义单键槽位（串口 `SEND 7/8` 发射） | `Slot 7 / Slot 8` |

### 3.2 4 按键操作说明

| 按键（丝印） | 引脚 | 主监护页 (Page 0) | 空调遥控页 (Page 1) | 设置页 (Page 2) | 红外学习弹窗 |
| :--- | :---: | :--- | :--- | :--- | :--- |
| **SW1 (MENU)** 短按 | `PB12` | 循环切页 `0 → 1 → 2 → 0` | 循环切页 | 循环切页 | 退出学习模式 |
| **SW2 (PLUS)** 短按 | `PB13` | 基准温度 `+1.0℃` 并存 Flash | 标准协议：温度 `+1℃`（停手 500ms 发码） | 基准温度 `+1.0℃` 并存 Flash | 槽位 `+1`（`S1~S8`） |
| **SW2 (PLUS)** 长按 0.8s | `PB13` | 全局进学习（`LRN2` 默认跳 `S4`，其余跳 `S1`） | 全局进学习 | 全局进学习 | — |
| **SW3 (MINUS)** 短按 | `PB14` | 基准温度 `-1.0℃` 并存 Flash | 标准协议：温度 `-1℃`（停手 500ms 发码） | 基准温度 `-1.0℃` 并存 Flash | 槽位 `-1`（`S8~S1`） |
| **SW4 (OK)** 短按 | `PD8` | 轻响并立即刷新 | 循环切 `HEAT→COOL→OFF` 并立即发码 | 循环切 `GREE→MIDEA→LRN1→LRN2` 并存 Flash | 轻响提示 |
| **SW4 (OK)** 长按 0.8s | `PD8` | 恢复 `AUTO` 自动闭环并回 Page 0 | 恢复 `AUTO` 并回 Page 0 | 恢复 `AUTO` 并回 Page 0 | 取消学习并回 Page 0 |

### 3.3 学习弹窗（`=== IR LEARN ===`）字段含义
* **等待录码时**：第 2 行显示 `S1:L1-COOL [OK]` 或 `S4:L2-COOL [--]`（`[OK]`=已有波形、`[--]`=为空）；第 3 行提示 `Aim remote->PA0`；第 4 行提示 `+/-Slot MENU:Out`。
* **录码成功后**：弹出 1.2 秒 `Slot [x] SAVED!` + `Pulses: xxx` + `Stored in Flash`，自动刷新槽位位图并返回原页面。

---

## 四、串口控制台命令大全（`115200 8N1`，带/不带 `\r\n` 均可）

| 命令 | 功能说明 |
| :--- | :--- |
| `HELP` | 打印命令菜单 |
| `STATUS` | 打印 W25Q64 ID、配置、`DHT20`/`BH1750` 读数、日志统计、`IR Slots`、`LRN1/LRN2` 槽位状态、`I2C2 Scan` 与 DHT20 诊断 |
| `LUX` / `DHT` / `SCAN` | 分别读取 BH1750 光照 / DHT20 温湿度 / 扫描 I2C2 全部 7 位从机地址 |
| `GREE HEAT/COOL <16-30>` / `GREE OFF` | 发送格力 279 脉冲双子帧指令 |
| `MIDEA HEAT/COOL <17-30>` / `MIDEA OFF` | 发送美的 `R05D` 指令 |
| `BRAND GREE/MIDEA/LRN1/LRN2` | 切换默认空调品牌并掉电保存至扇区 0（兼容 `BRAND LEARN`） |
| `IRMODE STD / LEARN` | 临时切换红外引擎（标准协议 vs 自学习槽位） |
| `LEARN <1-8>` / `SEND <1-8>` / `DECODE <1-8>` | 学习到槽位 / 回放槽位 / 格力双子帧解码 |
| `CLEARIR <1-8>` / `CLEARIR ALL` | 擦除指定或全部红外槽位 4KB 扇区并同步刷新 OLED `[OK]/[--]` |
| `PAGE <0-2>` | 远程切换 OLED 页面（`0`=主监护、`1`=遥控、`2`=设置） |
| `VITALS <hr> <spo2>` | 设置实时心率/血氧（如 `VITALS 80 91` 触发危急报警；`0 0` 模拟未佩戴手指消警） |
| `ALARM <0\|1\|2>` | 直接测试分级声光报警（在 `MANUAL` 模式下可一直保持） |
| `SET_T <16-32>` | 保存基准温度 `t_base` 到 W25Q64 扇区 0 |
| `SIM <T> <HR> <SpO2>` | 单次模拟完整 6 场景闭环决策（光照自动使用真实 BH1750） |
| `SYNC` / `DUMP` / `CLEARLOG` | 离线日志原地 `0xFF→0x00` 补传 / 导出 CSV 表格 / 清空日志扇区 |

---

## 五、6 场景闭环决策与 FreeRTOS 合体指南

### 5.1 6 场景优先级仲裁（$T_{\text{set}} = T_{\text{base}} + \Delta T_{\text{night}} + \Delta T_{\text{vitals}}$）

| 优先级 | 场景 | 触发条件 | 温度修正 | 声光报警 | 空调动作策略 |
| :---: | :--- | :--- | :---: | :--- | :--- |
| **1** | **场景 6：人工/远程接管** | `cfg->ctrl_mode == 1` | 暂停自动 | 无 | 执行按键 / OneNET 指定动作 |
| **2** | **场景 5：未佩戴手指** | `finger_on == 0` | 仅保留夜间 `+1.5℃` | **静音防误报** | 退回纯温湿度 + 昼夜控温 |
| **3** | **场景 4：低血氧/体征危急** | `SpO2 < 93%` 或 `HR > 110` 或 `HR < 50` | 室温 `<22℃` 时 **`+2.0℃`** | **2 级红灯急促双响 (3200/4000Hz)** | **锁冷禁止制冷**；室温 `<22℃` 制热，原在制冷则立关 |
| **4** | **场景 3：闷热心率偏快** | `HR > 100` 且室温 `> 26.0℃` | **`-1.5℃`**（可叠加夜间） | **1 级黄灯清晰单响 (3800Hz)** | 提前制冷缓解闷热不适 |
| **5** | **场景 2：夜间关灯睡眠** | 真实 `BH1750 < 15 lx` | **`+1.5℃`** | 保持安静免打扰 | 抬高目标温度防半夜着凉 |
| **6** | **场景 1：日间正常佩戴** | 其余正常工况 | `0` | 无 | 按 `t_base` + 迟滞防抖（达标保持 60s 再关机） |

### 5.2 合体 FreeRTOS 时的 4 个注意点
1. **HAL 时基已让位**：工程已配置 `TIM6` 作为 HAL 时基，`SysTick` 可直接留给 FreeRTOS 使用。
2. **`I2C2` 互斥锁保护**：`OLED`、`BH1750`、`DHT20` 共用 `hi2c2`（`PB10/PB11`），多任务并发访问时请加一把 `i2c2_mutex`（或把这三个驱动的调用放在同一个传感器/显示任务内）。
3. **红外发射防被打断**：调用 `IR_Tx_SendGree()` / `IR_Tx_SendMidea()` / `IR_Tx_SendRaw()` 时微秒级延时敏感，建议在 FreeRTOS 中把红外发射任务设为较高优先级或在发码前后适当保护调度。
4. **接入真实 MAX30102 与 OneNET 云端**：
   * 感知层只需把滤波后的 `finger_on / hr / spo2` 写入 `VitalsInput_t`；
   * 在 `storage.c` 的 `Storage_SyncLogs()` 中把 `printf("  -> Synced...")` 替换为真实 ESP-01S MQTT 上报，**确认发布成功后再执行 `W25Q64_WriteData(rec_addr + 30U, &zero, 1)`** 即可完成断网自动补传。
