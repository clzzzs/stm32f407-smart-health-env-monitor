/* The board parser, compiled on host with a synthetic DMA write offset. */
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct {
    uint32_t connack,suback,acknowledged,accepted,reply,data_reply_id,rx_bytes,join_error;
} live_diag;
static unsigned fake_head;
#define __HAL_DMA_GET_COUNTER(x) (sizeof(dma)-fake_head)
#define TEST_MQTT_RX
#include "../App/Src/cloud.c"
static void feed(const uint8_t *data,size_t n)
{
    while(n--){dma[fake_head]=*data++;fake_head=(fake_head+1)%sizeof(dma);}
    pump();
}
static void text_in(const char *s){feed((const uint8_t*)s,strlen(s));}
static void reply(const char *json)
{
    const char topic[]=ONENET_TOPIC "/reply";
    const unsigned t=strlen(topic);
    uint8_t h[4]={0x30,(uint8_t)(t+2+strlen(json)),0,(uint8_t)t};
    char part[40];
    snprintf(part,sizeof(part),"+IPD,%u:",(unsigned)(4+t+strlen(json)));
    text_in(part);feed(h,4);text_in(topic);text_in(json);
}
int main(void)
{
    uint8_t a[]={0x20,2,0,0};
    uint8_t b[]={0x90,3,0,1,0,0x40,2,0,8};
    fake_head=tail=2042;
    text_in("+CWJAP:3\r\nFAIL\r\n");
    assert(live_diag.join_error==3);
    clear_line();
    text_in("SEND OK\r\n+IPD,2:");feed(a,2);
    text_in("+IPD,2:");feed(a+2,2);
    assert(conn==1&&strstr(line,"SEND OK"));
    id=8;
    text_in("+IPD,9:");feed(b,sizeof(b));
    assert(pub&&sub&&live_diag.acknowledged==1);
    reply("{\"id\":\"7\",\"code\":200}");
    assert(!posted);
    reply("{\"id\":\"8\",\"code\":400}");
    assert(posted==-1&&!live_diag.accepted);
    posted=0;
    reply("{\"id\":\"8\",\"code\":200}");
    assert(posted==1&&live_diag.accepted==1);
    text_in("CLOSED\r\n");assert(closed);
    puts("PASS fragmented IPD, coalesced SEND OK, CONNACK, SUBACK, PUBACK, matched OneJSON reply, rejected code and disconnect");
    return 0;
}
