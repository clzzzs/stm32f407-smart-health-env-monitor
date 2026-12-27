#pragma once
#include "storage.h"
#define PACKET_CAP 960
uint16_t Protocol_Connect(uint8_t *p);
uint16_t Protocol_Subscribe(uint8_t *p);
uint16_t Protocol_Publish(uint8_t *p,const LogRecord_t *r,uint16_t id);
