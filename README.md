# 基于 STM32F407VET6 与 FreeRTOS 的智能健康监测与环境控制系统

> 重庆交通大学 信息科学与工程学院 通信工程专业《嵌入式系统开发》课程综合设计仓库  
> 本仓库完整记录了工程从 **STM32F103C8T6 单模块验证 → 模块化重构 → STM32F407VET6 双层底板迁移 → FreeRTOS 七任务整机集成与注释定稿** 的 6 个演进版本（可通过 Git Tag 切换查看每一阶段）。

---

## 一、工程版本演进（Git Tags）

| 版本标签 | 目录位置 | 核心里程碑 |
| :--- | :--- | :--- |
| `v0.1-w25q64-bringup` | `stages/01_w25q64_test/` | STM32F103C8T6 + SPI1 驱动 W25Q64 读写与 JEDEC ID (`EF 40 17`) 体检 |
| `v0.2-f103-demo` | `stages/02_f103_member_b_demo/` | F103 第一阶段全功能原型验证（W25Q64/红外双引擎/声光/6场景/BH1750） |
| `v0.3-f103-clz-part` | `stages/03_f103_clz_part/` | 从零重构模块化驱动，逆向格力 279 脉冲双子帧并加入抗顶灯滤波与脉宽补偿 |
| `v1.0-f407-pcb-standalone` | `stages/04_f407_clz_standalone/` | 迁移至 STM32F407VET6（168 MHz）双层扩展底板，打通 OLED/四按键/无源蜂鸣器/I2C2 三设备 |
| `v2.0-f407-freertos-base` | `MonitorF407/`, `BodyDiary/` | 整合 FreeRTOS 七任务整机固件与 BodyDiary 上位机看板（原版基线） |
| `v2.1-final-verified` | `MonitorF407/`, `BodyDiary/` | 完善 OLED 9 脉冲总线恢复+32B 分块写、串口闭环测试指令及 11 个核心驱动中文注释 |

---

## 二、团队分工（与最终答辩 PPT 对齐）

| 成员 | 负责方向 | 核心交付成果 |
| :--- | :--- | :--- |
| **郭锐** | 体征采集与云端展示 | MAX30102 心率血氧采集、DHT20 温湿度采集、ESP8266 联网与 OneNET 接入、后端存储与“身体日记”看板 |
| **陈立周** | 场景控制与本地交互 | BH1750 照度与六场景控温、红外双引擎（格力/美的+自学习）与声光报警、W25Q64 离线存储、OLED 显示与四按键交互 |
| **周敬人** | 硬件制作与整机联调 | 原理图与 PCB 设计制作（93mm×85mm 双层板）、全板焊接及模块硬件集成、FreeRTOS 框架移植、整机上电与系统联调 |

---

## 三、目录结构

```text
├── MonitorF407/          # 最终版 STM32F407VET6 + FreeRTOS 下位机工程（Keil5 + CMake/GCC）
│   ├── App/Src/          # 业务与外设驱动源码（核心控制/红外/存储/OLED模块含完整中文注释）
│   ├── App/Inc/          # 对应头文件（联网凭据仅保留示例 net_local.example.h）
│   ├── Core/             # CubeMX 生成的外设初始化、TIM6 时基与中断入口
│   ├── tests/            # 主机 GCC 回归单元测试
│   └── MonitorF407.ioc   # STM32CubeMX 工程配置（HSE=8MHz, SYSCLK=168MHz）
├── BodyDiary/            # 上位机串口看板与 OneNET 云端查询服务端（配置仅保留示例）
├── stages/               # 01~04 开发演进阶段完整独立工程归档
└── docs/                 # 方案分工、F407 移植说明与整机完整功能演示操作手册
```

---

## 四、主要硬件引脚（STM32F407VET6）

| 外设 | 引脚 | 总线/定时器 | 说明 |
| :--- | :--- | :--- | :--- |
| MAX30102 | `PB6 / PB7 / PB5` | `I2C1`, `EXTI5` | 心率血氧 100 Hz 采集 |
| DHT20 / BH1750 / OLED | `PB10 / PB11` | `I2C2`（互斥锁保护） | `0x38` / `0x23` / `0x3C`，含 9 脉冲总线恢复 |
| W25Q64 (8 MB) | `PA5/6/7`, `PB0(CS)` | `SPI1` Mode 0 | 4 KB 三分区、跨页切片、`0xFF→0x00` 原地补传 |
| 红外发射 / 接收 | `PA8` / `PA0` | `TIM1_CH1`+`TIM3` / `TIM2_CH1` | 38 kHz/33% 异步包络发射与 1 µs 捕获自学习 |
| 蜂鸣器 / 报警灯 | `PB8` / `PB15, PB9, PC13` | `TIM4_CH3` / `GPIO` | 无源压电变频双级声光报警与运行心跳 |
| 四按键 | `PB12/13/14`, `PD8` | `GPIO` 上拉输入 | `MENU / + / - / OK`，10 ms 扫描、20 ms 消抖、800 ms 长按 |
| 调试串口 / Wi-Fi | `PA9/10` / `PA2/3, PA4` | `USART1` / `USART2` | DAPLink 虚拟串口（115200 8N1）/ ESP-01S |

---

## 五、安全说明与本地构建

- 本仓库已通过 `.gitignore` 排除所有编译输出、真实 Wi-Fi/OneNET 凭据（`net_local.h`、`onenet_config.json`）与本地采样数据库（`*.sqlite3`）。
- 需启用联网功能时，请自行复制 `MonitorF407/App/Inc/net_local.example.h` 为 `net_local.h` 并填入个人热点与 OneNET 参数。
- 使用 Keil MDK 5 打开 `MonitorF407/MDK-ARM/MonitorF407.uvprojx` 即可编译下载（`ARM Compiler 5`，CMSIS-DAP）。
