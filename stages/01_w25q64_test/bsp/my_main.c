#include "my_main.h"
#include <stdio.h>
#include <string.h>

#define TEST_ADDR           0x000000U
#define TEST_PATTERN        "W25Q64_OK_2026!"
#define TEST_PATTERN_LEN    16U

/* Watch variables for Keil Debug inspection */
volatile uint8_t g_jedec_id[3]  = {0};
volatile uint8_t g_sr1_before   = 0;
volatile uint8_t g_sr1_after    = 0;
volatile uint8_t g_retention_ok = 0;
volatile int     g_test_res     = -1;   /* 0=PASS, 1=ID/SPI fail, 2=Erase fail, 3=Verify fail */
uint8_t          g_read_buf[16] = {0};

static uint32_t g_last_summary_tick = 0;

static void uart_puts(const char *str)
{
    HAL_UART_Transmit(&huart1, (uint8_t *)str, (uint16_t)strlen(str), 500U);
}

static void print_summary(void)
{
    char line[160];
    char safe_str[17];
    uint16_t i;

    for (i = 0; i < 15U; i++) {
        uint8_t ch = g_read_buf[i];
        safe_str[i] = (ch >= 0x20U && ch <= 0x7EU) ? (char)ch : '.';
    }
    safe_str[15] = '\0';

    snprintf(line, sizeof(line),
             "[SUMMARY] RES=%d (%s) ID=%02X %02X %02X SR1=%02X->%02X RETENTION=%s STR=\"%s\"\r\n",
             g_test_res,
             (g_test_res == 0) ? "PASS" : "FAIL",
             g_jedec_id[0], g_jedec_id[1], g_jedec_id[2],
             g_sr1_before, g_sr1_after,
             g_retention_ok ? "OK" : "FIRST_RUN",
             safe_str);
    uart_puts(line);
}

static int run_w25q64_selftest(void)
{
    uint8_t id[3] = {0};
    uint8_t pre_buf[16] = {0};
    uint8_t erase_buf[16] = {0};
    const uint8_t tx_data[TEST_PATTERN_LEN] = TEST_PATTERN;
    char msg[128];
    uint16_t i;

    uart_puts("\r\n========================================\r\n");
    uart_puts("STM32F103C8T6 + W25Q64 Self-Test (SPI1)\r\n");
    uart_puts("Pins: CS=PB0 SCK=PA5 MISO=PA6 MOSI=PA7\r\n");
    uart_puts("========================================\r\n");

    /* Step 1: Read JEDEC ID (0x9F) */
    W25Q64_ReadJEDECID(id);
    g_jedec_id[0] = id[0];
    g_jedec_id[1] = id[1];
    g_jedec_id[2] = id[2];

    snprintf(msg, sizeof(msg), "[STEP 1] JEDEC ID = %02X %02X %02X\r\n",
             id[0], id[1], id[2]);
    uart_puts(msg);

    if (id[0] == 0x00U || id[0] == 0xFFU || id[2] != 0x17U) {
        uart_puts("[FAIL] Invalid ID! Expect xx xx 17 (Winbond: EF 40 17).\r\n");
        uart_puts("[HINT] Check 3.3V power, PB0->CS, PA5->SCK, PA6->DO(MISO), PA7->DI(MOSI).\r\n");
        return 1;
    }
    uart_puts("[PASS] JEDEC ID OK (64Mbit / 8MB SPI Flash detected).\r\n");

    /* Step 2: Check SR1 and auto-unlock BP0..BP2 if needed */
    g_sr1_before = W25Q64_ReadSR1();
    g_sr1_after = g_sr1_before;
    if ((g_sr1_before & 0x1CU) != 0U) {
        uart_puts("[INFO] Block protection detected in SR1, unlocking...\r\n");
        if (W25Q64_UnlockBlockProtect() != 0) {
            uart_puts("[FAIL] Unlock SR1 timeout!\r\n");
            return 2;
        }
        g_sr1_after = W25Q64_ReadSR1();
    }
    snprintf(msg, sizeof(msg), "[STEP 2] SR1 = 0x%02X -> 0x%02X\r\n",
             g_sr1_before, g_sr1_after);
    uart_puts(msg);

    /* Step 3: Power-off retention pre-check before erasing */
    W25Q64_ReadData(TEST_ADDR, pre_buf, TEST_PATTERN_LEN);
    if (memcmp(pre_buf, tx_data, TEST_PATTERN_LEN) == 0) {
        g_retention_ok = 1U;
        uart_puts("[PASS] Power-off retention verified (previous pattern intact)!\r\n");
    } else {
        g_retention_ok = 0U;
        uart_puts("[INFO] First test run (re-power 5s later to verify retention).\r\n");
    }

    /* Step 4: Erase Sector 0 (0x000000) and verify all 0xFF */
    uart_puts("[STEP 4] Erasing Sector 0 (0x000000)...\r\n");
    if (W25Q64_SectorErase4K(TEST_ADDR) != 0) {
        uart_puts("[FAIL] Sector erase timeout!\r\n");
        return 2;
    }
    W25Q64_ReadData(TEST_ADDR, erase_buf, TEST_PATTERN_LEN);
    for (i = 0; i < TEST_PATTERN_LEN; i++) {
        if (erase_buf[i] != 0xFFU) {
            snprintf(msg, sizeof(msg),
                     "[FAIL] Erase verify failed at offset %u: got 0x%02X\r\n",
                     i, erase_buf[i]);
            uart_puts(msg);
            return 2;
        }
    }
    uart_puts("[PASS] Sector erase & 0xFF blank check OK.\r\n");

    /* Step 5: Page program & read-back verify */
    uart_puts("[STEP 5] Programming pattern & reading back...\r\n");
    if (W25Q64_PageProgram(TEST_ADDR, tx_data, TEST_PATTERN_LEN) != 0) {
        uart_puts("[FAIL] Page program timeout!\r\n");
        return 3;
    }
    memset(g_read_buf, 0, sizeof(g_read_buf));
    W25Q64_ReadData(TEST_ADDR, g_read_buf, TEST_PATTERN_LEN);
    if (memcmp(g_read_buf, tx_data, TEST_PATTERN_LEN) != 0) {
        uart_puts("[FAIL] Read-back data mismatch!\r\n");
        return 3;
    }

    uart_puts("[PASS] Write & Read-back match: \"W25Q64_OK_2026!\"\r\n");
    uart_puts("=== RESULT: ALL TESTS PASSED (W25Q64 OK) ===\r\n");
    return 0;
}

void setup(void)
{
    HAL_Delay(50U);
    g_test_res = run_w25q64_selftest();
    print_summary();
    g_last_summary_tick = HAL_GetTick();
}

void loop(void)
{
    if (g_test_res == 0) {
        /* PASS: slow blink (500ms ON, 500ms OFF) */
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
        HAL_Delay(500U);
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
        HAL_Delay(500U);
    } else if (g_test_res == 1) {
        /* JEDEC ID / SPI fail: fast blink (100ms ON, 100ms OFF) */
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
        HAL_Delay(100U);
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
        HAL_Delay(100U);
    } else {
        /* Erase / Program / Verify fail: double-blink */
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
        HAL_Delay(100U);
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
        HAL_Delay(100U);
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
        HAL_Delay(100U);
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
        HAL_Delay(900U);
    }

    if ((HAL_GetTick() - g_last_summary_tick) >= 3000U) {
        g_last_summary_tick = HAL_GetTick();
        print_summary();
    }
}
