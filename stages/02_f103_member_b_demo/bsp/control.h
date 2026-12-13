#ifndef __CONTROL_H
#define __CONTROL_H

#include "app_types.h"
#include "storage.h"
#include "buzzer_led.h"
#include "ir_tx.h"

#define AC_STATE_OFF        0U
#define AC_STATE_COOL       1U
#define AC_STATE_HEAT       2U

#define BRAND_GREE          0U
#define BRAND_MIDEA         1U

#define HOLD_OFF_SECONDS    60U     /* 达到目标温度后保持 1 分钟再关机 */

extern ControlState_t g_ctrl_state;

void Control_Init(void);
void Control_SetBrand(uint8_t brand);
void Control_Step(const SysConfig_t *cfg, const EnvData_t *env, const VitalsData_t *vitals);
void Control_ManualAction(uint8_t ac_action, uint8_t target_temp);

#endif /* __CONTROL_H */
