#include "hub.h"
#include "ir_tx.h"
#include "ir_rx.h"
#include "buzzer_led.h"
#include "key.h"
#include "ui_oled.h"
#include "oled.h"
#include "w25q64.h"
#include "i2c.h"
#include <stdio.h>
#include <string.h>

static char panel[4][17];
static SysConfig_t cfg;
static volatile int ready,dump;
static int event_pending;
static volatile uint32_t board_lease;
static QueueHandle_t records;
QueueHandle_t net_out,net_ack;
static uint16_t pulses[IR_MAX_PULSES];

void Hub_Event(void){event_pending=1;}
/* This build allows only direct button gestures to send IR. */
int Hub_AutoEnabled(void){return 0;}
void Panel_Clear(void){taskENTER_CRITICAL();memset(panel,0,sizeof(panel));taskEXIT_CRITICAL();}
void Panel_Line(uint8_t i,const char *s)
{
    size_t n=strlen(s);
    if(i<1||i>4)return;
    if(n>16)n=16;
    taskENTER_CRITICAL();
    memcpy(panel[i-1],s,n);panel[i-1][n]=0;
    taskEXIT_CRITICAL();
}
void Hub_Command(const char *s)
{
    char line[110];
    if(!strcmp(s,"VOFA ON"))vofa_on=1;
    else if(!strcmp(s,"VOFA OFF"))vofa_on=0;
    else if(!strcmp(s,"BOARD"))board_lease=HAL_GetTick()+12000;
    else if(!strcmp(s,"DUMP"))dump=1;
    else if(!strcmp(s,"STATUS")){
        snprintf(line,sizeof(line),"flags=%lu oled=%lu flash=%06lX logs=%lu pending=%lu wifi=%lu mqtt=%lu reply=%lu autoIR=0",
            (unsigned long)live_diag.flags,(unsigned long)live_diag.oled,(unsigned long)live_diag.jedec,
            (unsigned long)live_diag.logs,(unsigned long)live_diag.backlog,(unsigned long)live_diag.wifi,
            (unsigned long)live_diag.mqtt,(unsigned long)live_diag.reply);
        Console_Line(line);
    }
}
static void display_task(void *arg)
{
    char lines[4][17];
    unsigned i;
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(750));
    for(;;){
        int ok;
        xSemaphoreTake(Mutex_I2C2,portMAX_DELAY);
        ok=HAL_I2C_IsDeviceReady(&hi2c2,OLED_I2C_ADDR,2,15)==HAL_OK;
        if(ok&&!live_diag.oled)OLED_Init();
        live_diag.oled=ok;
        xSemaphoreGive(Mutex_I2C2);
        if(ok){
            taskENTER_CRITICAL();memcpy(lines,panel,sizeof(lines));taskEXIT_CRITICAL();
            for(i=0;i<4;i++){
                xSemaphoreTake(Mutex_I2C2,portMAX_DELAY);
                OLED_ShowLine16(i+1,lines[i]);
                xSemaphoreGive(Mutex_I2C2);
            }
        }
        live_diag.stack_display=uxTaskGetStackHighWaterMark(NULL);
        vTaskDelay(pdMS_TO_TICKS(ok?100:1000));
    }
}
static void snapshot(EnvInput_t *env,VitalsInput_t *v)
{
    PulseSnapshot p;
    EnvSnapshot e;
    uint32_t now;
    monitor_snapshot(&p,&e);
    now=HAL_GetTick();
    if(now-p.data.timestamp>500)p.flags=0;
    if(now-e.timestamp>2500)e.flags=0;
    v->finger_on=(p.flags&STATUS_MAX)&&p.data.finger_on;
    if(!v->finger_on)p.flags&=~(STATUS_HR|STATUS_SPO2);
    v->hr=(p.flags&STATUS_HR)?p.data.heart_rate:0;
    v->spo2=(p.flags&STATUS_SPO2)?p.data.spo2:0;
    env->valid=!!(e.flags&STATUS_DHT);
    env->lux_valid=!!(e.flags&STATUS_LUX);
    env->time_valid=!!(e.flags&STATUS_CLOCK);
    env->temp_x10=env->valid?(int16_t)(e.data.temperature*10+(e.data.temperature<0?-.5f:.5f)):0;
    env->humi_x10=env->valid?(uint16_t)(e.data.humidity*10+.5f):0;
    env->lux=env->lux_valid?(e.data.lux>=65535?65535:(uint16_t)(e.data.lux+.5f)):0;
    env->is_night=env->time_valid&&env->lux_valid&&e.data.is_night;
    live_diag.flags=p.flags|e.flags;live_diag.finger=v->finger_on;
    live_diag.hr=v->hr;live_diag.o2=v->spo2;
    live_diag.temp10=env->temp_x10;live_diag.rh10=env->humi_x10;
    live_diag.lux=env->lux;live_diag.samples=monitor_diag.samples;
    live_diag.ms=now;live_diag.raw_ir=p.raw.ir;live_diag.raw_red=p.raw.red;
    live_diag.uart_rx=monitor_diag.exti_count;
}
static void save_sample(EnvInput_t *e,VitalsInput_t *v)
{
    LogRecord_t r={0};
    r.timestamp_s=HAL_GetTick()/1000;
    r.temp_x10=e->temp_x10;r.humi_x10=e->humi_x10;r.lux=e->lux;
    r.hr=v->hr;r.spo2=v->spo2;r.alarm_lvl=g_ctrl.alarm_lvl;r.ir_action=g_ctrl.ac_state;
    r.reserved[0]=live_diag.flags;r.reserved[1]=v->finger_on;r.reserved[2]=e->is_night;
    r.reserved[3]=g_ctrl.scene_id;r.reserved[4]=(uint8_t)g_ctrl.t_set_x10;
    r.reserved[5]=(uint8_t)(g_ctrl.t_set_x10>>8);r.reserved[6]=event_pending;r.reserved[7]=0xa3;
    if(xQueueSend(records,&r,0)!=pdPASS)live_diag.store_error++;
}
static void control_task(void *arg)
{
    uint32_t last=0,step=0;
    uint8_t slot=0;
    EnvInput_t e={0}; VitalsInput_t v={0};
    (void)arg;
    IR_Tx_Init(); IR_Rx_Pause(); BuzzerLed_Init();
    while(!ready)vTaskDelay(10);
    Control_Init();Key_Init();UI_Init(&cfg);
    for(;;){
        uint32_t now=HAL_GetTick();
        Key_Tick();
        if(!step||now-step>=250){
            step=now;snapshot(&e,&v);
            Control_Step(&cfg,&e,&v);
            live_diag.scene=g_ctrl.scene_id;live_diag.alarm=g_ctrl.alarm_lvl;
            live_diag.target10=g_ctrl.t_set_x10;
            live_diag.heap_min=xPortGetMinimumEverFreeHeapSize();
            live_diag.stack_control=uxTaskGetStackHighWaterMark(NULL);
        }
        UI_Tick(&cfg,&e,&v);
        if(slot!=UI_GetLearnSlot()){
            slot=UI_GetLearnSlot();
            if(slot)IR_Rx_Restart();else IR_Rx_Pause();
        }
        if(slot&&IR_Rx_IsReady()){
            uint16_t n=IR_Rx_GetFrame(pulses,IR_MAX_PULSES);
            IR_Rx_Pause();
            if(n>=IR_RX_MIN_PULSES&&W25Q64_Ready()){
                Storage_SaveIrSlot(slot,pulses,n);
                if(Storage_LoadIrSlot(slot,pulses,IR_MAX_PULSES)!=n)n=0;
            }else n=0;
            live_diag.learned=n;
            UI_FinishLearn(slot,n);slot=0;
        }
        BuzzerLed_Tick();
        if(now-last>=2000||event_pending){
            save_sample(&e,&v);last=now;event_pending=0;
            if(board_lease && (int32_t)(board_lease-now)>0 && !dump){
                char row[100];
                snprintf(row,sizeof(row),"#BOARD,%u,%u,%d,%lu,%lu,%lu,%lu,%lu,%lu,%lu",
                    g_ctrl.scene_id,g_ctrl.alarm_lvl,g_ctrl.t_set_x10,
                    (unsigned long)live_diag.wifi,(unsigned long)live_diag.mqtt,
                    (unsigned long)live_diag.reply,(unsigned long)live_diag.accepted,
                    (unsigned long)live_diag.backlog,(unsigned long)live_diag.join_error,
                    (unsigned long)live_diag.stage);
                Console_Line(row);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
static void storage_task(void *arg)
{
    uint8_t id[3]={0};
    uint32_t ack,lastlog=0,export_i=0,export_end=0,old_vofa=0;
    int pending=0;
    LogRecord_t item;
    char line[110];
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(80));
    W25Q64_ReadID(id);
    live_diag.jedec=((uint32_t)id[0]<<16)|(id[1]<<8)|id[2];
    Storage_Init(&cfg);
    ready=1;
    for(;;){
        LogRecord_t r;
        if(xQueueReceive(net_ack,&ack,0)){
            if(pending&&ack==item.seq){Storage_Ack(ack);pending=0;}
        }
        if(xQueueReceive(records,&r,pdMS_TO_TICKS(dump?1:30))){
            if(W25Q64_Ready()&&(!lastlog||r.timestamp_s-lastlog>=10||r.reserved[6])){
                Storage_AppendLog(&r);
                if(r.seq)lastlog=r.timestamp_s;else live_diag.store_error++;
            }
            if(!pending&&!Storage_GetLogUnuploaded())xQueueOverwrite(net_out,&r);
        }
        if(!pending&&W25Q64_Ready()&&Storage_Peek(&item)){
            pending=1;xQueueOverwrite(net_out,&item);
        }
        live_diag.flash=W25Q64_Ready();live_diag.logs=Storage_GetLogTotal();
        live_diag.backlog=Storage_GetLogUnuploaded();
        if(dump==1){
            old_vofa=vofa_on;vofa_on=0;export_i=0;export_end=live_diag.logs;
            Console_Line("seq,uptime_s,temp10,rh10,lux,hr,spo2,alarm,ac,flags,uploaded");dump=2;
        }
        if(dump==2){
            if(export_i<export_end && Storage_At(export_i++,&r)){
                snprintf(line,sizeof(line),"%lu,%lu,%d,%u,%u,%u,%u,%u,%u,%u,%u",(unsigned long)r.seq,
                    (unsigned long)r.timestamp_s,r.temp_x10,r.humi_x10,r.lux,r.hr,r.spo2,r.alarm_lvl,
                    r.ir_action,r.reserved[0],r.uploaded==0);
                Console_Line(line);
            }else{Console_Line("END");dump=0;vofa_on=old_vofa;}
        }
        live_diag.stack_store=uxTaskGetStackHighWaterMark(NULL);
    }
}
void Hub_Init(void)
{
    records=xQueueCreate(6,sizeof(LogRecord_t));
    net_out=xQueueCreate(1,sizeof(LogRecord_t));
    net_ack=xQueueCreate(1,sizeof(uint32_t));
    if(!records||!net_out||!net_ack||
       xTaskCreate(control_task,"Control",1152,NULL,27,NULL)!=pdPASS||
       xTaskCreate(display_task,"OLED",768,NULL,17,NULL)!=pdPASS||
       xTaskCreate(storage_task,"Flash",960,NULL,16,NULL)!=pdPASS||
       xTaskCreate(Task_Cloud,"OneNET",1536,NULL,15,NULL)!=pdPASS)Error_Handler();
}
