#include "w25q64.h"
#include "app.h"
#include "spi.h"
#include <string.h>

#define LIMIT 0x800000u
static int online;
static void cs(int on){HAL_GPIO_WritePin(FLASH_CS_GPIO_Port,FLASH_CS_Pin,on?GPIO_PIN_RESET:GPIO_PIN_SET);}
static int op(uint8_t cmd,uint32_t addr,uint8_t *tx,uint8_t *rx,uint16_t n)
{
    uint8_t h[4]={cmd,(uint8_t)(addr>>16),(uint8_t)(addr>>8),(uint8_t)addr};
    int ok;
    cs(1);
    ok=HAL_SPI_Transmit(&hspi1,h,addr==LIMIT?1:4,10)==HAL_OK;
    if(ok&&rx)ok=HAL_SPI_Receive(&hspi1,rx,n,20)==HAL_OK;
    if(ok&&tx)ok=HAL_SPI_Transmit(&hspi1,tx,n,20)==HAL_OK;
    cs(0);
    return ok;
}
static int modify(uint8_t cmd,uint32_t addr,uint8_t *tx,uint16_t n)
{
    uint8_t sr;
    uint32_t start=HAL_GetTick();
    if(!op(6,LIMIT,0,0,0)||!op(5,LIMIT,0,&sr,1)||(sr&3)!=2||!op(cmd,addr,tx,0,n))return 0;
    do{
        if(!op(5,LIMIT,0,&sr,1))return 0;
        if(!(sr&1))return 1;
        vTaskDelay(1);
    }while(HAL_GetTick()-start<1000);
    return 0;
}
int W25Q64_Ready(void){return online;}
void W25Q64_ReadID(uint8_t id[3])
{
    xSemaphoreTake(Mutex_SPI1,portMAX_DELAY);
    cs(0);
    online=op(0x9f,LIMIT,0,id,3)&&id[0]==0xef&&(id[1]==0x40||id[1]==0x60)&&id[2]==0x17;
    xSemaphoreGive(Mutex_SPI1);
}
void W25Q64_ReadData(uint32_t a,uint8_t *b,uint32_t n)
{
    memset(b,0xff,n);
    xSemaphoreTake(Mutex_SPI1,portMAX_DELAY);
    if(online&&a<LIMIT&&n<=LIMIT-a&&n<=4096)online=op(3,a,0,b,(uint16_t)n);
    xSemaphoreGive(Mutex_SPI1);
}
void W25Q64_EraseSector(uint32_t a)
{
    xSemaphoreTake(Mutex_SPI1,portMAX_DELAY);
    if(online&&a<LIMIT&&!(a&4095))online=modify(0x20,a,0,0);
    xSemaphoreGive(Mutex_SPI1);
}
void W25Q64_WriteData(uint32_t a,uint8_t *b,uint32_t n)
{
    if(a>=LIMIT||n>LIMIT-a)return;
    xSemaphoreTake(Mutex_SPI1,portMAX_DELAY);
    while(online&&n){
        uint16_t len=256-(a&255);
        if(n<len)len=(uint16_t)n;
        online=modify(2,a,b,len);
        a+=len;b+=len;n-=len;
    }
    xSemaphoreGive(Mutex_SPI1);
}
