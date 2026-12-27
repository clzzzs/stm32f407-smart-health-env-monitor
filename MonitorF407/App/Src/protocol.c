#include "protocol.h"
#include <stdio.h>
#include <string.h>
static uint16_t mqtt_put_remlen(uint8_t *p, uint16_t len)
{
  uint16_t n = 0U;
  do
  {
    uint8_t d = (uint8_t)(len % 128U);
    len /= 128U;
    if (len != 0U)
    {
      d |= 0x80U;
    }
    p[n++] = d;
  } while (len != 0U);
  return n;
}

static uint16_t mqtt_put_str(uint8_t *p, const char *s)
{
  uint16_t l = (uint16_t)strlen(s);
  p[0] = (uint8_t)(l >> 8);
  p[1] = (uint8_t)(l & 0xFFU);
  memcpy(p + 2, s, l);
  return (uint16_t)(l + 2U);
}

/* 建立 TCP 并发送 MQTT CONNECT，返回 1 表示 CONNACK 成功 */

#include "net_config.h"
#include "app_types.h"
#define REPLY_TOPIC ONENET_TOPIC "/reply"
static uint16_t wrap(uint8_t *p,uint8_t type,unsigned len)
{
    uint8_t h[5];
    unsigned n=1+mqtt_put_remlen(h+1,(uint16_t)len);
    h[0]=type;
    memmove(p+n,p+4,len);
    memcpy(p,h,n);
    return (uint16_t)(len+n);
}
uint16_t Protocol_Connect(uint8_t *p)
{
    unsigned n;
    if(strlen(ONENET_DNAME)+strlen(ONENET_PID)+strlen(ONENET_TOKEN)>PACKET_CAP-32)return 0;
    n=4+mqtt_put_str(p+4,"MQTT");
    p[n++]=4; p[n++]=0xc2;p[n++]=0;p[n++]=60;
    n+=mqtt_put_str(p+n,ONENET_DNAME);
    n+=mqtt_put_str(p+n,ONENET_PID);
    n+=mqtt_put_str(p+n,ONENET_TOKEN);
    return wrap(p,0x10,n-4);
}
uint16_t Protocol_Subscribe(uint8_t *p)
{
    unsigned n=6;
    if(strlen(REPLY_TOPIC)>PACKET_CAP-10)return 0;
    p[4]=0;p[5]=1;
    n+=mqtt_put_str(p+n,REPLY_TOPIC);
    p[n++]=0;
    return wrap(p,0x82,n-4);
}
static const char *tf(int yes){return yes?"true":"false";}
#define ADD(...) do { int k=snprintf((char*)p+n,PACKET_CAP-n,__VA_ARGS__); \
    if(k<0 || (unsigned)k>=PACKET_CAP-n){return 0;} n+=(unsigned)k; } while(0)
#define VALUE(k,v) ADD(",\"" k "\":{\"value\":%u}",(unsigned)(v))
#define FLAG(k,v) ADD(",\"" k "\":{\"value\":%s}",tf(v))
#define TENTHS(k,v) do {int x=(v);unsigned u=x<0?-x:x;ADD(",\"" k "\":{\"value\":%s%u.%u}",x<0?"-":"",u/10,u%10);}while(0)
uint16_t Protocol_Publish(uint8_t *p,const LogRecord_t *r,uint16_t id)
{
    unsigned n=4,flags=r->reserved[0];
    if(!id || strlen(ONENET_TOPIC)>PACKET_CAP-10)return 0;
    n+=mqtt_put_str(p+n,ONENET_TOPIC);
    p[n++]=(uint8_t)(id>>8);p[n++]=(uint8_t)id;
    ADD("{\"id\":\"%u\",\"version\":\"1.0\",\"params\":{\"finger_present\":{\"value\":%s}",id,tf(r->reserved[1]));
    FLAG("hr_valid",flags&STATUS_HR);FLAG("spo2_valid",flags&STATUS_SPO2);
    FLAG("dht_valid",flags&STATUS_DHT);FLAG("lux_valid",flags&STATUS_LUX);
    if(flags&STATUS_HR)VALUE("heart_rate",r->hr);
    if(flags&STATUS_SPO2)VALUE("spo2",r->spo2);
    if(flags&STATUS_DHT){TENTHS("temperature",r->temp_x10);TENTHS("humidity",r->humi_x10);}
    if(flags&STATUS_LUX)VALUE("illuminance",r->lux);
    if((flags&(STATUS_CLOCK|STATUS_LUX))==(STATUS_CLOCK|STATUS_LUX))FLAG("is_night",r->reserved[2]);
    VALUE("alarm_level",r->alarm_lvl);
    VALUE("scene_id",r->reserved[3]);
    TENTHS("target_temp",r->reserved[4]+256*r->reserved[5]);
    ADD("}}");
    return wrap(p,0x32,n-4);
}
