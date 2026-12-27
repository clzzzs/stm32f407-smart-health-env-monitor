#include "hub.h"
#include "buzzer_led.h"
#include "ir_tx.h"
#include "ir_rx.h"
#include <assert.h>
#include <stdio.h>
static unsigned tx=0,alarm=0,now=0;
int Hub_AutoEnabled(void){return 0;}
void Hub_Event(void){}
uint32_t HAL_GetTick(void){return now;}
void IR_Rx_Pause(void){}
void IR_Tx_Begin(void){}
void IR_Tx_Commit(void){++tx;}
uint8_t IR_Tx_Busy(void){return 0;}
void IR_Tx_SendGree(uint8_t p,uint8_t m,uint8_t t){}
void IR_Tx_SendMidea(uint8_t p,uint8_t m,uint8_t t){}
void IR_Tx_SendRaw(uint16_t p[],uint16_t c){}
void BuzzerLed_BeepOnce(void){}
void BuzzerLed_SetAlarm(uint8_t level){alarm=level;}
void Storage_SaveConfig(SysConfig_t *c){}
uint16_t Storage_LoadIrSlot(uint8_t s,uint16_t p[],uint16_t c){return 32;}
int main(void)
{
 SysConfig_t cfg={.t_base_x10=250,.hr_high=110,.hr_low=50,.spo2_low=93};
 EnvInput_t e={.temp_x10=280,.valid=1,.lux_valid=1,.time_valid=1};
 VitalsInput_t v={1,75,97};
 Control_Init();
 Control_Step(&cfg,&e,&v);assert(g_ctrl.scene_id==1&&!alarm);
 e.is_night=1;Control_Step(&cfg,&e,&v);assert(g_ctrl.scene_id==2&&g_ctrl.t_set_x10==265);
 e.is_night=0;v.hr=105;Control_Step(&cfg,&e,&v);assert(g_ctrl.scene_id==3&&alarm==1);
 v.spo2=91;Control_Step(&cfg,&e,&v);assert(g_ctrl.scene_id==4&&alarm==2&&g_ctrl.cool_locked);
 v.finger_on=0;Control_Step(&cfg,&e,&v);assert(g_ctrl.scene_id==5&&!alarm);
 v.finger_on=1;v.hr=v.spo2=0;Control_Step(&cfg,&e,&v);assert(g_ctrl.scene_id==5&&!alarm);
 v.hr=78;Control_Step(&cfg,&e,&v);assert(g_ctrl.scene_id==1&&!alarm);
 cfg.ctrl_mode=1;Control_Step(&cfg,&e,&v);assert(g_ctrl.scene_id==6);
 cfg.ctrl_mode=0;
 for(now=0;now<180000;now+=250){e.temp_x10=now<90000?315:172;Control_Step(&cfg,&e,&v);}
 assert(!tx);
 Control_ManualAction(&cfg,1,25);assert(tx==1);
 Control_ManualAction(&cfg,0,25);assert(tx==2);
 puts("PASS all 6 control scenes, finger/SpO2 invalid, auto IR lock, manual command path using host mocks only");
 return 0;
}
