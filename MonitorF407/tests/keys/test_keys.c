/* Run the application key scanner, UI and control against a simulated GPIO clock.
   No board output, Flash changes or live IR. */
#include "hub.h"
#include "ir_rx.h"
#include "ir_tx.h"
#include "buzzer_led.h"
#include "key.h"
#include "ui_oled.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
static unsigned now,key,beeps,tx,saves;
static char rows[4][17];
struct TestStatus live_diag;
static SysConfig_t cfg={.t_base_x10=270,.hr_high=110,.hr_low=50,.spo2_low=93};
static EnvInput_t e={.temp_x10=280,.valid=1,.lux_valid=1,.time_valid=1};
static VitalsInput_t v={0};
int HAL_GPIO_ReadPin(unsigned port,unsigned pin){
 if(port==2&&pin==(1u<<12))return key!=KEY_MENU;
 if(port==2&&pin==(1u<<13))return key!=KEY_PLUS;
 if(port==2&&pin==(1u<<14))return key!=KEY_MINUS;
 if(port==4&&pin==(1u<<8))return key!=KEY_OK;
 assert(0);return 1;
}
int Hub_AutoEnabled(void){return 0;}
void Hub_Event(void){}
uint32_t HAL_GetTick(void){return now;}
void IR_Rx_Pause(void){}
void IR_Rx_Restart(void){}
void IR_Tx_Begin(void){}
void IR_Tx_Commit(void){++tx;}
uint8_t IR_Tx_Busy(void){return 0;}
void IR_Tx_SendGree(uint8_t p,uint8_t m,uint8_t t){}
void IR_Tx_SendMidea(uint8_t p,uint8_t m,uint8_t t){}
void IR_Tx_SendRaw(uint16_t p[],uint16_t c){}
void BuzzerLed_BeepOnce(void){beeps++;}
void BuzzerLed_SetAlarm(uint8_t l){}
void BuzzerLed_SetLearnMode(uint8_t m){}
void Storage_SaveConfig(SysConfig_t *c){saves++;}
uint16_t Storage_LoadIrSlot(uint8_t s,uint16_t p[],uint16_t c){return 32;}
uint8_t Storage_IsIrSlotValid(uint8_t slot){return 0;}
uint32_t Storage_GetLogTotal(void){return 0;}
uint32_t Storage_GetLogUnuploaded(void){return 0;}
void Panel_Clear(void){memset(rows,0,sizeof(rows));}
void Panel_Line(uint8_t line,const char *s){snprintf(rows[line-1],17,"%.16s",s);}
static void drive(unsigned id,unsigned ms){
 key=id;while(ms>=10){ms-=10;now+=10;Key_Tick();UI_Tick(&cfg,&e,&v);}
}
static void tap(unsigned id){drive(id,180);drive(0,70);}
int main(void){
 Key_Init();Control_Init();UI_Init(&cfg);drive(0,300);
 assert(strstr(rows[0],"HR:"));
 drive(KEY_PLUS,20);drive(0,50);
 assert(!beeps && cfg.t_base_x10==270);
 tap(KEY_PLUS);assert(beeps==1 && cfg.t_base_x10==280);
 tap(KEY_MINUS);assert(beeps==2 && cfg.t_base_x10==270);
 tap(KEY_OK);assert(beeps==3 && !tx && saves==2);
 tap(KEY_MENU);assert(strstr(rows[0],"REMOTE"));
 tap(KEY_MENU);assert(strstr(rows[0],"CFG"));
 tap(KEY_OK);assert(cfg.ac_brand==1);
 tap(KEY_MENU);assert(strstr(rows[0],"HR:"));
 tap(KEY_MENU);unsigned old=beeps;
 drive(KEY_OK,800);assert(strstr(rows[0],"REMOTE"));
 drive(KEY_OK,10);assert(strstr(rows[0],"HR:"));
 drive(KEY_OK,2000);drive(0,100);assert(beeps==old+1&&!tx);
 old=beeps;drive(KEY_PLUS,1250);drive(0,200);
 assert(UI_GetLearnSlot()==1 && beeps==old+1 && cfg.t_base_x10==270);
 tap(KEY_PLUS);assert(UI_GetLearnSlot()==2);
 tap(KEY_MINUS);assert(UI_GetLearnSlot()==1);
 tap(KEY_MENU);assert(!UI_GetLearnSlot()&&!tx);
 tap(KEY_MENU);tap(KEY_PLUS);drive(0,500);
 assert(tx==1);tap(KEY_OK);assert(tx==2);
 puts("PASS key debounce, 4 short actions, 3 pages, brand, 800 ms return, release suppression, learning slots, mock remote");
 return 0;
}
