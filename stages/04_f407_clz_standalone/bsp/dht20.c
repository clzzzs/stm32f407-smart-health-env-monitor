#include "dht20.h"
#include "i2c.h"    /* 引入 CubeMX 生成的 I2C2 句柄: extern I2C_HandleTypeDef hi2c2; */
#include <stdio.h>

/* =====================================================================
 * 内部静态状态变量
 * ===================================================================== */
static uint8_t  s_online        = 0U;   /* 在线标志: 1=检测到 DHT20, 0=离线/未插模块 */
static uint8_t  s_state         = 0U;   /* 非阻塞状态机: 0=空闲等触发, 1=已触发等读回 */
static uint8_t  s_busy_retry    = 0U;   /* 器件忙(bit7=1)时的非阻塞重试计数 */
static uint32_t s_tick          = 0U;   /* 状态机时间戳 (ms) */
static int16_t  s_temp_x10      = 250;  /* 最近一次有效温度×10 (默认 25.0℃ 兜底) */
static uint16_t s_humi_x10      = 500U; /* 最近一次有效湿度×10 (默认 50.0% 兜底) */

/* 诊断记录变量: 用于串口排查 I2C 无应答 / 忙标志 / CRC 校验失败 */
static uint8_t  s_last_raw[7]   = {0};  /* 最近一次读回的 7 字节原始数据 */
static uint8_t  s_last_crc_calc = 0U;   /* 最近一次计算出的 CRC8 */
static uint8_t  s_last_step     = 0U;   /* 0=ok,1=init_nack,2=trig_nack,3=rx_nack,4=busy,5=crc_err */
static uint32_t s_last_i2c_err  = 0U;   /* HAL_I2C_GetError() 返回值 */

/* ---------------------------------------------------------------------
 * 内部辅助函数 1: DHT20 官方 CRC8 校验 (多项式 0x31, 初始值 0xFF)
 * 参考原 expr4/aht20.c 数据格式, 额外增加 CRC8 校验以防 I2C 总线共挂干扰
 * --------------------------------------------------------------------- */
static uint8_t dht20_crc8(const uint8_t *data, uint8_t len)
{
    uint8_t crc = 0xFFU;
    uint8_t i;
    uint8_t bit;

    for (i = 0U; i < len; i++)
    {
        crc ^= data[i];
        for (bit = 0U; bit < 8U; bit++)
        {
            if ((crc & 0x80U) != 0U)
            {
                crc = (uint8_t)((crc << 1) ^ 0x31U);
            }
            else
            {
                crc = (uint8_t)(crc << 1);
            }
        }
    }
    return crc;
}

/* ---------------------------------------------------------------------
 * 内部辅助函数 2: 发送一次触发测量命令 (0xAC 0x33 0x00)
 * --------------------------------------------------------------------- */
static uint8_t dht20_trigger(void)
{
    uint8_t cmd[3] = {0xACU, 0x33U, 0x00U};
    if (HAL_I2C_Master_Transmit(&hi2c2, DHT20_I2C_ADDR, cmd, 3U, 50U) == HAL_OK)
    {
        return 1U;
    }
    s_last_step    = 2U;
    s_last_i2c_err = HAL_I2C_GetError(&hi2c2);
    return 0U;
}

/* ---------------------------------------------------------------------
 * 内部辅助函数 3: 读取并解析 7 字节温湿度数据
 * 返回值: 1 = 数据有效并已更新缓存, 0 = 总线错误/器件忙/CRC 错误
 * --------------------------------------------------------------------- */
static uint8_t dht20_parse_frame(int16_t *out_temp_x10, uint16_t *out_humi_x10)
{
    uint8_t  buf[7] = {0};
    uint8_t  crc;
    uint8_t  i;
    uint32_t raw_h;
    uint32_t raw_t;
    uint16_t humi_x10;
    int16_t  temp_x10;

    /* 连续读取 7 字节: buf[0]=状态, buf[1..5]=湿温原始 20bit 数据, buf[6]=CRC8 */
    if (HAL_I2C_Master_Receive(&hi2c2, DHT20_I2C_ADDR, buf, 7U, 50U) != HAL_OK)
    {
        s_last_step    = 3U;
        s_last_i2c_err = HAL_I2C_GetError(&hi2c2);
        return 0U;
    }

    /* 保存原始帧与计算 CRC, 供串口调试打印 */
    for (i = 0U; i < 7U; i++)
    {
        s_last_raw[i] = buf[i];
    }
    crc             = dht20_crc8(buf, 6U);
    s_last_crc_calc = crc;

    /* 状态字节 bit7(0x80) 为 1 表示内部仍在测量忙, 丢弃本次读数 */
    if ((buf[0] & 0x80U) != 0U)
    {
        s_last_step = 4U;
        return 0U;
    }

    /* 前 6 字节 CRC8 必须与第 7 字节一致, 避免 I2C2 总线偶发误码污染控制逻辑 */
    if (crc != buf[6])
    {
        s_last_step = 5U;
        return 0U;
    }

    s_last_step    = 0U;
    s_last_i2c_err = 0U;

    /* 拼接 20 位湿度与 20 位温度原始值 (与参考工程 aht20.c 算法完全一致) */
    raw_h = ((uint32_t)buf[1] << 12) | ((uint32_t)buf[2] << 4) | ((uint32_t)buf[3] >> 4);
    raw_t = (((uint32_t)buf[3] & 0x0FU) << 16) | ((uint32_t)buf[4] << 8) | (uint32_t)buf[5];

    /* 纯整数换算公式 (×10):
     *   湿度(%) = raw_h / 2^20 * 100  -> humi_x10 = (raw_h * 1000) / 1048576
     *   温度(℃) = raw_t / 2^20 * 200 - 50 -> temp_x10 = (raw_t * 2000) / 1048576 - 500
     * 溢出现检: 1048575 * 2000 = 2,097,150,000 < UINT32_MAX (4,294,967,295), 安全! */
    humi_x10 = (uint16_t)((raw_h * 1000U) / 1048576U);
    temp_x10 = (int16_t)((int32_t)((raw_t * 2000U) / 1048576U) - 500);

    if (humi_x10 > 1000U)
    {
        humi_x10 = 1000U;   /* 限幅保护到 100.0% */
    }

    s_temp_x10 = temp_x10;
    s_humi_x10 = humi_x10;
    if (out_temp_x10 != NULL) { *out_temp_x10 = temp_x10; }
    if (out_humi_x10 != NULL) { *out_humi_x10 = humi_x10; }

    return 1U;
}

/* =====================================================================
 * 对外接口实现
 * ===================================================================== */

uint8_t DHT20_Init(void)
{
    uint8_t init_cmd[3] = {0xBEU, 0x08U, 0x00U};
    uint8_t rst_cmd     = 0xBAU;
    int16_t t_dummy;
    uint16_t h_dummy;

    /* 与实测可用的 aht20.c 流程完全一致: 延时 100ms 后直接发送写地址 0x70 + {0xBE,0x08,0x00}
     * (不做 1 字节 Master_Receive 读状态, 避免部分 F407+DHT20 上电首帧返回 NACK) */
    HAL_Delay(100U);

    if (HAL_I2C_Master_Transmit(&hi2c2, DHT20_I2C_ADDR, init_cmd, 3U, 50U) != HAL_OK)
    {
        /* 首次无应答时发一次软复位命令 0xBA, 等待 20ms 后再重试初始化 */
        (void)HAL_I2C_Master_Transmit(&hi2c2, DHT20_I2C_ADDR, &rst_cmd, 1U, 50U);
        HAL_Delay(20U);

        if (HAL_I2C_Master_Transmit(&hi2c2, DHT20_I2C_ADDR, init_cmd, 3U, 50U) != HAL_OK)
        {
            s_online       = 0U;
            s_state        = 0U;
            s_busy_retry   = 0U;
            s_last_step    = 1U;
            s_last_i2c_err = HAL_I2C_GetError(&hi2c2);
            s_tick         = HAL_GetTick();
            return 0U;
        }
    }

    HAL_Delay(20U);
    s_state      = 0U;
    s_busy_retry = 0U;
    s_tick       = HAL_GetTick();

    /* 上电预采一帧真实温湿度, 确保首屏 OLED 直接显示实测值 */
    (void)DHT20_ReadBlocking(&t_dummy, &h_dummy);
    return s_online;
}

uint8_t DHT20_ReadBlocking(int16_t *temp_x10, uint16_t *humi_x10)
{
    if (dht20_trigger() == 0U)
    {
        s_online = 0U;
        return 0U;
    }

    /* 等待转换完成 (120ms, 低温下留足余量) */
    HAL_Delay(DHT20_CONV_WAIT_MS);

    if (dht20_parse_frame(temp_x10, humi_x10) == 1U)
    {
        s_online = 1U;
        return 1U;
    }

    /* 若返回 BUSY (bit7=1), 再等 50ms 重读一次 */
    if (s_last_step == 4U)
    {
        HAL_Delay(50U);
        if (dht20_parse_frame(temp_x10, humi_x10) == 1U)
        {
            s_online = 1U;
            return 1U;
        }
    }
    return 0U;
}

void DHT20_Tick(void)
{
    uint32_t now = HAL_GetTick();
    uint32_t wait_ms;
    uint8_t  rst_cmd = 0xBAU;

    if (s_state == 0U)
    {
        /* 状态 0: 每隔 1 秒触发一次测量, 触发完立刻返回不阻塞按键和 OLED */
        if ((now - s_tick) >= DHT20_SAMPLE_PERIOD_MS)
        {
            s_tick = now;
            if (dht20_trigger() == 1U)
            {
                s_state      = 1U;      /* 进入等待转换状态 */
                s_busy_retry = 0U;
            }
            else
            {
                s_online = 0U;          /* 通信失败: 补发一次软复位 0xBA 助其下一周期自愈 */
                (void)HAL_I2C_Master_Transmit(&hi2c2, DHT20_I2C_ADDR, &rst_cmd, 1U, 20U);
            }
        }
    }
    else
    {
        /* 状态 1: 首次等 DHT20_CONV_WAIT_MS (120ms), 若遇忙则每 50ms 重试最多 3 次 */
        wait_ms = (s_busy_retry == 0U) ? DHT20_CONV_WAIT_MS : 50U;
        if ((now - s_tick) >= wait_ms)
        {
            s_tick = now;
            if (dht20_parse_frame(NULL, NULL) == 1U)
            {
                s_online     = 1U;
                s_state      = 0U;
                s_busy_retry = 0U;
            }
            else if ((s_last_step == 4U) && (s_busy_retry < 3U))
            {
                s_busy_retry++;         /* 仍在转换忙, 留在状态 1 等 50ms 后再读 */
            }
            else
            {
                s_state      = 0U;      /* 非忙错误或重试用尽, 回到空闲态等下一秒重采 */
                s_busy_retry = 0U;
            }
        }
    }
}

int16_t DHT20_GetTempX10(void)
{
    return s_temp_x10;
}

uint16_t DHT20_GetHumiX10(void)
{
    return s_humi_x10;
}

uint8_t DHT20_IsOnline(void)
{
    return s_online;
}

void DHT20_PrintDebug(void)
{
    static const char *const k_step_names[6] = {
        "OK", "INIT_NACK", "TRIG_NACK", "RX_NACK", "BUSY", "CRC_ERR"
    };
    const char *name = (s_last_step <= 5U) ? k_step_names[s_last_step] : "UNKNOWN";

    printf("[DHT20 DBG] step=%u(%s), i2c_err=0x%02lX, raw=%02X %02X %02X %02X %02X %02X %02X, crc=0x%02X(exp 0x%02X)\r\n",
           s_last_step, name, (unsigned long)s_last_i2c_err,
           s_last_raw[0], s_last_raw[1], s_last_raw[2], s_last_raw[3],
           s_last_raw[4], s_last_raw[5], s_last_raw[6],
           s_last_crc_calc, s_last_raw[6]);
}
