#ifndef TEST_MQTT_RX
#include "hub.h"
#include "usart.h"
#endif
#include "net_config.h"
#include "protocol.h"
#include <stdio.h>
#include <string.h>

/* USART2 single owner. Split AT text from binary +IPD payloads, then
 * reassemble the MQTT byte stream independently of ESP packet boundaries. */
static uint8_t dma[2048], tx[PACKET_CAP], msg[1025];
static char line[180];
static unsigned tail,nline,remain,used,need,off;
static int closed,conn,sub,pub,posted;
static uint16_t id=1;
static volatile const int network_enabled=CLOUD_ENABLED;

static unsigned number(const char *s)
{
    unsigned x=0;
    while(*s==' '||*s=='"'||*s==':')s++;
    while(*s>='0'&&*s<='9'){x=x*10+(*s++-'0');if(x>1000000)return 0;}
    return x;
}
static void packet(void)
{
    unsigned type=msg[0]>>4;
    uint8_t *p=msg+off;
    unsigned n=need-off;
    if(type==2&&n==2){
        live_diag.connack=p[1];conn=p[1]?-1:1;
    }else if(type==9&&n>=3){
        live_diag.suback=p[2];sub=p[2]<128?1:-1;
    }else if(type==4&&n==2&&((p[0]<<8)|p[1])==id){
        if(!pub)live_diag.acknowledged++;
        pub=1;
    }else if(type==3&&n>2){
        unsigned len=(p[0]<<8)|p[1];
        const char *payload,*code,*rid;
        if(len!=strlen(ONENET_TOPIC "/reply") || len+2>=n ||
          memcmp(p+2,ONENET_TOPIC "/reply",len))return;
        msg[need]=0;
        payload=(const char*)p+len+2;
        code=strstr(payload,"\"code\"");rid=strstr(payload,"\"id\"");
        if(code&&rid){
            unsigned k=number(rid+4);
            live_diag.data_reply_id=k;
            if(k==id){
                live_diag.reply=number(code+6);
                if(live_diag.reply==200){
                    if(!posted)live_diag.accepted++;
                    posted=1;
                }else posted=-1;
            }
        }
    }
}
static void mqtt_byte(uint8_t c)
{
    if(used>=sizeof(msg)-1){closed=1;used=0;return;}
    msg[used++]=c;
    if(!need&&used>=2&&!(c&128)){
        unsigned i,scale=1;
        if(used>5){closed=1;return;}
        need=off=used;
        for(i=1;i<used;i++){need+=(msg[i]&127)*scale;scale*=128;}
        if(need>=sizeof(msg)){closed=1;return;}
    }
    if(used==need){packet();need=used=0;}
}
static void clear_line(void){line[0]=0;nline=0;}
static void pump(void)
{
    unsigned head=(sizeof(dma)-__HAL_DMA_GET_COUNTER(huart2.hdmarx))%sizeof(dma);
    while(tail!=head){
        uint8_t c=dma[tail];
        tail=(tail+1)%sizeof(dma);
        live_diag.rx_bytes++;
        if(remain){remain--;mqtt_byte(c);continue;}
        if(nline==sizeof(line)-1){memmove(line,line+80,nline-80);nline-=80;}
        line[nline++]=c?(char)c:' ';line[nline]=0;
        if(c==':'){
            char *s=strstr(line,"+IPD,");
            if(s){remain=number(s+5);nline=(unsigned)(s-line);line[nline]=0;continue;}
        }
        if(c=='\n'){
            const char *s=strstr(line,"+CWJAP:");
            if(s)live_diag.join_error=number(s+7);
            if(strstr(line,"CLOSED")||strstr(line,"WIFI DISCONNECT"))closed=1;
        }
    }
}
#ifndef TEST_MQTT_RX
static int wait_at(const char *s,uint32_t timeout)
{
    uint32_t start=HAL_GetTick();
    while(HAL_GetTick()-start<timeout){
        pump();
        if(strstr(line,s))return 1;
        if(strstr(line,"ERROR")||strstr(line,"FAIL"))return 0;
        vTaskDelay(3);
    }
    return 0;
}
static int at(const char *s,const char *answer,unsigned timeout)
{
    pump();clear_line();
    if(HAL_UART_Transmit(&huart2,(uint8_t*)s,(uint16_t)strlen(s),250)!=HAL_OK)return 0;
    return wait_at(answer,timeout);
}
static int send_bytes(unsigned n)
{
    char cmd[40];
    if(!n||closed)return 0;
    snprintf(cmd,sizeof(cmd),"AT+CIPSEND=%u\r\n",n);
    if(!at(cmd,">",2500))return 0;
    clear_line();
    if(HAL_UART_Transmit(&huart2,tx,(uint16_t)n,400)!=HAL_OK)return 0;
    return wait_at("SEND OK",3500);
}
static int wait_for(int *flag,unsigned ms)
{
    uint32_t start=HAL_GetTick();
    while(!*flag&&!closed&&HAL_GetTick()-start<ms){pump();vTaskDelay(5);}
    return *flag>0;
}
static int connect_device(void)
{
    char cmd[224];
    int n;
    live_diag.stage=1;
    live_diag.at=live_diag.wifi=live_diag.tcp=live_diag.mqtt=0;
    live_diag.connack=live_diag.suback=255;
    conn=sub=pub=posted=closed=0;
    remain=tail=need=used=0;
    HAL_UART_AbortReceive(&huart2);
    __HAL_UART_CLEAR_OREFLAG(&huart2);
    if(HAL_UART_Receive_DMA(&huart2,dma,sizeof(dma))!=HAL_OK)return 0;
    vTaskDelay(200);
    if(!at("AT\r\n","OK",1100)&&!at("AT\r\n","OK",1100))return 0;
    live_diag.at=1;
    if(!network_enabled)return 0;
    live_diag.stage=2;
    if(!at("ATE0\r\n","OK",1000)||!at("AT+CWMODE=1\r\n","OK",2500))return 0;
    live_diag.stage=3;
    n=snprintf(cmd,sizeof(cmd),"AT+CWJAP=\"%s\",\"%s\"\r\n",WIFI_SSID,WIFI_PASSWORD);
    if(n<=0||n>=(int)sizeof(cmd)||!at(cmd,"OK",24000))return 0;
    live_diag.join_error=0;live_diag.wifi=1;
    live_diag.stage=4;
    at("AT+CIPCLOSE\r\n","OK",1000);
    if(!at("AT+CIPMUX=0\r\n","OK",1200))return 0;
    at("AT+CIPMODE=0\r\n","OK",1000);
    at("AT+CIPDINFO=0\r\n","OK",1000);
    closed=0;remain=need=used=0;
    live_diag.stage=5;
    snprintf(cmd,sizeof(cmd),"AT+CIPSTART=\"TCP\",\"%s\",%u\r\n",ONENET_HOST,(unsigned)ONENET_PORT);
    if(!at(cmd,"OK",14000))return 0;
    live_diag.tcp=1;live_diag.stage=6;
    if(!send_bytes(Protocol_Connect(tx))||!wait_for(&conn,5000))return 0;
    live_diag.mqtt=1;live_diag.stage=7;
    if(!send_bytes(Protocol_Subscribe(tx))||!wait_for(&sub,4000))return 0;
    return 1;
}
void Task_Cloud(void *arg)
{
    LogRecord_t current={0};
    int retry=0;
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1400));
    for(;;){
        if(connect_device()){
            while(!closed){
                live_diag.stage=8;
                live_diag.stack_cloud=uxTaskGetStackHighWaterMark(NULL);
                pump();
                if(!retry&&!xQueueReceive(net_out,&current,100))continue;
                if(++id<2)id=2;
                pub=posted=0;
                live_diag.stage=9;live_diag.last_id=id;
                retry=current.seq!=0;
                if(!send_bytes(Protocol_Publish(tx,&current,id)))break;
                live_diag.sent++;
                if(!wait_for(&pub,3500)||!wait_for(&posted,4000))break;
                if(current.seq)xQueueOverwrite(net_ack,&current.seq);
                retry=0;
                vTaskDelay(400);
            }
        }
        live_diag.mqtt=live_diag.tcp=0;
        live_diag.reconnects++;
        live_diag.stack_cloud=uxTaskGetStackHighWaterMark(NULL);
        vTaskDelay(pdMS_TO_TICKS(CLOUD_ENABLED?8000:30000));
    }
}

#endif
