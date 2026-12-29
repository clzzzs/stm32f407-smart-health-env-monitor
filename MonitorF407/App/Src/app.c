#include "hub.h"
#include "a_quality.h"
volatile LiveDiag live_diag;
volatile int vofa_on=1;
#include "main.h"
#include "usart.h"
#include "rtc.h"
#include "drv_dht20.h"
#include "drv_bh1750.h"
#include "drv_max30102.h"
#include "alg_ppg.h"
#include "firewater.h"
#include <string.h>

SemaphoreHandle_t Sem_MaxInt, Mutex_I2C2, Mutex_SysData, Mutex_SPI1;
QueueHandle_t Queue_Vitals;
volatile MonitorDiagnostics monitor_diag;

typedef struct { char bytes[FRAME_CAP]; uint16_t size; } Frame;
static QueueHandle_t frames, rx_bytes;
static TaskHandle_t tx_task;
static uint8_t rx;
static volatile bool running;
static PpgState filter;
static EnvSnapshot environment;
static PulseSnapshot pulse;

void monitor_snapshot(PulseSnapshot *p, EnvSnapshot *e)
{
    xSemaphoreTake(Mutex_SysData,portMAX_DELAY);
    if (p) *p = pulse;
    if (e) *e = environment;
    xSemaphoreGive(Mutex_SysData);
}

/* DMA owns the local frame until the UART TC interrupt. Never wait in the
 * sensor task and never modify a pending buffer. */
static void stream(void *arg)
{
    (void)arg;
    Frame f;
    for (;;) {
        if (xQueueReceive(frames,&f,portMAX_DELAY) != pdPASS) continue;
        (void)ulTaskNotifyTake(pdTRUE,0);
        if (HAL_UART_Transmit_DMA(&huart1,(uint8_t *)f.bytes,f.size) != HAL_OK ||
            !ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(35))) {
            (void)HAL_UART_AbortTransmit(&huart1);
            ++monitor_diag.uart_errors;
        }
    }
}

void Console_Line(const char *s)
{
    Frame f;
    size_t n=strlen(s);
    if(n>FRAME_CAP-2)return;
    memcpy(f.bytes,s,n);
    f.bytes[n++]='\r';f.bytes[n++]='\n';
    f.size=(uint16_t)n;
    if(xQueueSend(frames,&f,pdMS_TO_TICKS(15))!=pdPASS)++monitor_diag.frames_dropped;
}
void monitor_init(void)
{
    Sem_MaxInt = xSemaphoreCreateBinary();
    Mutex_I2C2 = xSemaphoreCreateMutex();
    Mutex_SysData = xSemaphoreCreateMutex();
    Mutex_SPI1 = xSemaphoreCreateMutex();
    Queue_Vitals = xQueueCreate(1,sizeof(VitalsData_t));
    rx_bytes = xQueueCreate(64,sizeof(uint8_t));
    frames = xQueueCreate(24,sizeof(Frame));
    if (!Sem_MaxInt || !Mutex_I2C2 || !Mutex_SysData || !Mutex_SPI1 ||
        !Queue_Vitals || !frames || !rx_bytes ||
        xTaskCreate(stream,"VOFA",512,NULL,30,&tx_task) != pdPASS) Error_Handler();
    Hub_Init();
}

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin != MAX_INT_Pin || !running) return;
    ++monitor_diag.exti_count;
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(Sem_MaxInt,&wake);
    portYIELD_FROM_ISR(wake);
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *h)
{
    if (h != &huart1 || !running) return;
    BaseType_t wake = pdFALSE;
    vTaskNotifyGiveFromISR(tx_task,&wake);
    portYIELD_FROM_ISR(wake);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h)
{
    if (h != &huart1 || !running) return;
    BaseType_t wake = pdFALSE;
    if (!xQueueSendFromISR(rx_bytes,&rx,&wake)) ++monitor_diag.uart_errors;
    (void)HAL_UART_Receive_IT(h,&rx,1);
    portYIELD_FROM_ISR(wake);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *h)
{
    if (h != &huart1 || !running) return;
    ++monitor_diag.uart_errors;
    if (h->RxState == HAL_UART_STATE_READY) (void)HAL_UART_Receive_IT(h,&rx,1);
}

static void publish(PulseSnapshot *p)
{
    static uint16_t seq;
    PulseSnapshot lp;
    EnvSnapshot e;
    Frame f;
    xSemaphoreTake(Mutex_SysData,portMAX_DELAY);
    pulse = *p;
    lp = *p;
    e = environment;
    xSemaphoreGive(Mutex_SysData);
    if ((uint32_t)(HAL_GetTick()-e.timestamp) > 2500u) e.flags = 0;
    Hub_ApplySim(&lp,&e);
    xQueueOverwrite(Queue_Vitals,&lp.data);
    if(!vofa_on)return;
    f.size = (uint16_t)firewater_encode(f.bytes,&lp,&e,seq++);
    if (!f.size || xQueueSend(frames,&f,0) != pdPASS) ++monitor_diag.frames_dropped;
}

void monitor_vitals(void)
{
    vTaskDelay(pdMS_TO_TICKS(120));
    running = true;
    (void)HAL_UART_Receive_IT(&huart1,&rx,1);

    for (;;) {
        ppg_reset(&filter);
        Quality_Reset();live_diag.quality_hr=0;
        MaxResult status = max30102_start();
        uint32_t last_sample = HAL_GetTick();
        while (status == MAX_OK) {
            /* IRQ when J9.1 is wired. On a four-pin installation, drain the
             * FIFO every 20 ms. Both paths process every sample exactly once. */
            bool irq = xSemaphoreTake(Sem_MaxInt,pdMS_TO_TICKS(20)) == pdTRUE;
            if (!irq) ++monitor_diag.poll_wakes;
            OpticalSample buf[MAX_BATCH];
            uint8_t n = 0;
            status = max30102_read(buf,&n);
            uint32_t now = HAL_GetTick();
            if (status != MAX_OK) break;
            if (now - last_sample > 250u) {
                status = MAX_GAP;
                break;
            }
            if (n) last_sample = now;
            for (unsigned j = 0; j < n; ++j) {
                uint32_t ms = now - (n - 1u - j) * (1000u/PPG_HZ);
                PulseSnapshot out = ppg_process(&filter,buf[j],ms);
                live_diag.quality_hr=Quality_Update(buf[j].ir,out.data.finger_on);
                if (irq) out.flags |= STATUS_IRQ;
                publish(&out);
                ++monitor_diag.samples;
            }

            /* Bound the rate even if the external pin is noisy. */
            if (irq && !n) vTaskDelay(1);
        }
        ++monitor_diag.max_faults;
        monitor_diag.last_max_error = (uint8_t)status;
        if (status == MAX_GAP) ++monitor_diag.fifo_gaps;
        PulseSnapshot invalid = {0};
        invalid.data.timestamp = HAL_GetTick();
        publish(&invalid); /* Environment telemetry continues with no PPG module. */

        vTaskDelay(pdMS_TO_TICKS(status == MAX_GAP ? 120 : 500));
    }
}

/* No night/day decision until a local time is explicitly set after reset. */
static bool clock_hour(uint8_t *hour)
{
    static char line[48];
    static unsigned len;
    static bool valid, overflow;
    uint8_t c, hms[3];
    RTC_TimeTypeDef t = {0};
    RTC_DateTypeDef date;
    if (huart1.RxState == HAL_UART_STATE_READY) (void)HAL_UART_Receive_IT(&huart1,&rx,1);
    while (xQueueReceive(rx_bytes,&c,0) == pdPASS) {
        if (c == '\r' || c == '\n') {
            while (len && (line[len-1] == ' ' || line[len-1] == '\t')) --len;
            line[len] = 0;
            if (!overflow && parse_time(line,hms)) {
                t.Hours = hms[0]; t.Minutes = hms[1]; t.Seconds = hms[2];
                valid = HAL_RTC_SetTime(&hrtc,&t,RTC_FORMAT_BIN) == HAL_OK;
            } else if(!overflow && len) Hub_Command(line);
            len = 0;
            overflow = false;
        } else if (len < sizeof(line)-1 && c != 0) line[len++] = (char)c;
        else overflow = true;
    }
    /* One-shot local clock mailbox, HHMMSS + 1, also usable via SWD. */
    if(live_diag.time_cmd){
        uint32_t x=live_diag.time_cmd-1;
        live_diag.time_cmd=0;
        if(x<240000 && (x/100)%100<60 && x%100<60){
            t.Hours=x/10000;t.Minutes=x/100%100;t.Seconds=x%100;
            valid=HAL_RTC_SetTime(&hrtc,&t,RTC_FORMAT_BIN)==HAL_OK;
        }
    }
    if (!valid || HAL_RTC_GetTime(&hrtc,&t,RTC_FORMAT_BIN) != HAL_OK ||
        HAL_RTC_GetDate(&hrtc,&date,RTC_FORMAT_BIN) != HAL_OK) return false;
    live_diag.rtc=t.Hours*10000+t.Minutes*100+t.Seconds;
    *hour = t.Hours;
    return true;
}

void monitor_environment(void)
{
    vTaskDelay(pdMS_TO_TICKS(150));
    TickType_t start = xTaskGetTickCount();
    bool dht_ready = false, bh_ready = false;
    EnvSnapshot e = {0};
    for (;;) {
        uint8_t last = e.flags;
        e.flags = 0;
        float temp, rh, lux;
        DhtResult result = dht_ready ? DHT_OK : dht20_init();
        if (result == DHT_OK) result = dht20_measure(&temp,&rh);
        dht_ready = result == DHT_OK || result == DHT_CRC;
        monitor_diag.last_dht_error = (uint8_t)result;
        if (result == DHT_OK) {
            e.data.temperature = env_smooth(e.data.temperature,temp,(last & STATUS_DHT)!=0);
            e.data.humidity = env_smooth(e.data.humidity,rh,(last & STATUS_DHT)!=0);
            e.flags |= STATUS_DHT;
        } else {
            ++monitor_diag.dht_faults;
            if (result == DHT_CRC) {
                ++monitor_diag.dht_crc;
                e.flags |= STATUS_CRC_ERROR;
            }
        }
        if (!bh_ready) bh_ready = bh1750_start();
        if (bh_ready && bh1750_read(&lux)) {
            e.data.lux = env_smooth(e.data.lux,lux,(last & STATUS_LUX)!=0);
            e.flags |= STATUS_LUX;
        } else {
            bh_ready = false;
            ++monitor_diag.lux_faults;
        }
        uint8_t hour = 0;
        if (clock_hour(&hour)) e.flags |= STATUS_CLOCK;
        e.data.is_night = (e.flags & STATUS_CLOCK) && (e.flags & STATUS_LUX) &&
                          env_is_night(hour,e.data.lux);
        e.timestamp = HAL_GetTick();
        xSemaphoreTake(Mutex_SysData,portMAX_DELAY);
        environment = e;
        xSemaphoreGive(Mutex_SysData);
        vTaskDelayUntil(&start,pdMS_TO_TICKS(1000));
    }
}
