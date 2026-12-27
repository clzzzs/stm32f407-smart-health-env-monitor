#pragma once
#include "control.h"
struct TestStatus {unsigned mqtt,reply;};
extern struct TestStatus live_diag;
void Panel_Clear(void);
void Panel_Line(uint8_t line,const char *s);
void Hub_Event(void);
int Hub_AutoEnabled(void);

