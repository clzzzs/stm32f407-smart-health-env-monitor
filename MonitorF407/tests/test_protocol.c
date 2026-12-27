#include "protocol.h"
#include "app_types.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t buf[PACKET_CAP];
static const uint8_t *body(uint16_t n,uint8_t header)
{
    unsigned i=1,len=0,scale=1;
    assert(n>2&&buf[0]==header);
    do{
        assert(i<n && i<=4);
        len+=(buf[i]&127)*scale;scale*=128;
    }while(buf[i++]&128);
    assert(len+i==n);
    return buf+i;
}
int main(void)
{
    const uint8_t *b=body(Protocol_Connect(buf),0x10);
    LogRecord_t r={0};
    assert(!memcmp(b,"\0\4MQTT\4\302\0\74",10));
    b=body(Protocol_Subscribe(buf),0x82);
    assert(b[0]==0 && b[1]==1);
    assert(!Protocol_Publish(buf,&r,0));
    r.reserved[0]=STATUS_DHT|STATUS_LUX;
    r.temp_x10=-4;r.humi_x10=500;r.lux=321;
    r.reserved[3]=5;r.reserved[4]=14;r.reserved[5]=1;
    uint16_t n=Protocol_Publish(buf,&r,321);
    b=body(n,0x32);
    b+=2+b[0]*256+b[1];
    assert(b[0]==1&&b[1]==65);
    buf[n]=0;
    const char *json=(const char*)b+2;
    assert(strstr(json,"\"id\":\"321\"")&&strstr(json,"\"value\":-0.4"));
    assert(!strstr(json,"\"heart_rate\"")&&!strstr(json,"\"spo2\"")&&!strstr(json,"\"is_night\""));
    assert(strstr(json,"\"target_temp\":{\"value\":27.0}")&&strstr(json,"\"illuminance\":{\"value\":321}"));
    r.reserved[0]|=STATUS_CLOCK|STATUS_HR|STATUS_SPO2|STATUS_MAX;r.reserved[1]=1;r.hr=78;r.spo2=99;
    n=Protocol_Publish(buf,&r,322);b=body(n,0x32);buf[n]=0;
    json=(const char*)b+4+b[0]*256+b[1];
    assert(strstr(json,"\"heart_rate\":{\"value\":78}")&&strstr(json,"\"spo2\":{\"value\":99}"));
    puts("PASS MQTT CONNECT, SUBSCRIBE, PUBLISH, message ID, validity gates, negative and fractional fields");
    return 0;
}
