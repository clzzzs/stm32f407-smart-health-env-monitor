#include "alg_ppg.h"
#include "drv_dht20.h"
#include "drv_bh1750.h"
#include "drv_max30102.h"
#include "sensor_bus.h"
#include "firewater.h"
#include <assert.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* Fixture simulates transactions, not a patient or hardware measurement. */
static uint8_t regs[256], adc[6*MAX_BATCH];
static uint8_t dht[7] = {0x18,0x80,0,6,0,0,0x23};
static uint8_t bh[2] = {0x04,0xb0};
static int busy_reads, writes, delay_ms;
static bool fail;
bool sensor_read_reg(SensorBus bus,uint8_t addr,uint8_t reg,uint8_t *p,uint16_t n)
{
    assert(bus==BUS_PPG && addr==0x57);
    if (fail) return false;
    if (reg==7) {
        assert(n<=sizeof adc && n%6==0);
        memcpy(p,adc,n);
    } else memcpy(p,regs+reg,n);
    return true;
}

bool sensor_write(SensorBus bus,uint8_t addr,const uint8_t *p,uint16_t n)
{
    if (fail) return false;
    if (bus==BUS_PPG) {
        assert(addr==0x57 && n==2);
        regs[p[0]] = (p[0]==9 && p[1]==0x40) ? 0 : p[1];
    } else if (addr==0x38) {
        assert(n==3 && p[0]==0xac && p[1]==0x33 && !p[2]);
    } else {
        assert(addr==0x23 && n==1);
        assert(*p==(writes ? 0x10 : 0x01));
        ++writes;
    }
    return true;
}

bool sensor_read(SensorBus bus,uint8_t addr,uint8_t *p,uint16_t n)
{
    assert(bus==BUS_ENV);
    if (fail) return false;
    if (addr==0x38) {
        assert(n==1 || n==7);
        memcpy(p,dht,n);
        if (busy_reads && n==7) {p[0]|=128; --busy_reads;}
    } else {
        assert(addr==0x23 && n==2);
        memcpy(p,bh,2);
    }
    return true;
}
void sensor_wait(uint32_t ms) {delay_ms+=(int)ms;}

static void test_drivers(void)
{
    float t = 0, rh = 0, lux = 0;
    assert(dht20_crc((const uint8_t*)"123456789",9)==0xf7);
    assert(dht20_init()==DHT_OK);
    busy_reads=2;
    assert(dht20_measure(&t,&rh)==DHT_OK && t==25 && rh==50 && delay_ms==90);
    dht[2]^=1;
    assert(dht20_measure(&t,&rh)==DHT_CRC && t==25 && rh==50);
    dht[2]^=1;
    busy_reads=6;
    assert(dht20_measure(&t,&rh)==DHT_BUSY);
    assert(bh1750_start() && writes==2);
    assert(bh1750_read(&lux) && fabsf(lux-1000)<0.01f);
    bh[0]=bh[1]=255;
    assert(!bh1750_read(&lux));
    assert(max30102_start()==MAX_ID);
    regs[255]=0x15;
    assert(max30102_start()==MAX_OK && regs[10]==0x27 && regs[9]==3 && regs[2]==0x40);
    OpticalSample buf[MAX_BATCH];
    uint8_t n;
    assert(max30102_read(buf,&n)==MAX_OK && n==0);
    regs[4]=1; regs[6]=31; /* wrap */
    const uint8_t payload[]={0xfd,2,3,0xfe,4,6,0,0,12,0,0,14};
    memcpy(adc,payload,sizeof payload);
    assert(max30102_read(buf,&n)==MAX_OK && n==2 && buf[0].red==0x10203 &&
           buf[0].ir==0x20406 && buf[1].red==12 && buf[1].ir==14);
    regs[4]=26;
    assert(max30102_read(buf,&n)==MAX_OK && n==MAX_BATCH);
    regs[5]=1;
    assert(max30102_read(buf,&n)==MAX_GAP && !n);
    regs[5]=0; regs[0]=0x20;
    assert(max30102_read(buf,&n)==MAX_GAP && !n);
    fail=true;
    assert(max30102_read(buf,&n)==MAX_IO && !n);
    assert(dht20_init()==DHT_IO && !bh1750_read(&lux));
    fail=false;
    puts("PASS sensor transactions: ID, setup, 18-bit FIFO, wrap, burst, gap, CRC, busy, lux, IO errors");
}

static PulseSnapshot simulate(PpgState *s,int bpm,float ratio,int type)
{
    PulseSnapshot result={0};
    ppg_reset(s);
    for (unsigned i=0;i<1200;++i) {
        float phase=6.28318530718f*i*bpm/(60*PPG_HZ);
        float wave=sinf(phase)+0.12f*sinf(2*phase);
        float noise=16.0f*sinf(1.42f*i);
        float artifact=(i%177==17) ? 4500.0f : 0;
        OpticalSample z;
        z.ir=(uint32_t)(100000.0f + 1600.0f*wave + noise + artifact);
        z.red=(uint32_t)(80000.0f + 1280.0f*ratio*wave + noise + artifact*ratio*0.8f);
        if (type==1) {z.ir=90000; z.red=80000;}
        if (type==2) z.red=(uint32_t)(80000-700*wave);
        if (type==3) z.ir=(uint32_t)(90000+4*wave);
        result=ppg_process(s,z,10*i);
        if (i<500) assert(!(result.flags & (STATUS_HR|STATUS_SPO2)));
    }
    return result;
}

static void test_ppg(void)
{
    PpgState s;
    const int rates[]={48,60,72,90,120,150,180};
    for (unsigned j=0;j<sizeof rates/sizeof rates[0];++j) {
        float ratio=0.5f+0.08f*j;
        PulseSnapshot p=simulate(&s,rates[j],ratio,0);
        int expected=(int)(-45.06f*ratio*ratio+30.354f*ratio+94.845f+0.5f);
        printf("Synthetic %3d bpm, R=%.2f => %3u bpm, curve %d, got %u\n",
               rates[j],ratio,(unsigned)p.data.heart_rate,expected,(unsigned)p.data.spo2);
        assert(abs((int)p.data.heart_rate-rates[j])<=2);
        assert(abs((int)p.data.spo2-expected)<=1);
    }
    OpticalSample off={1000,1000};
    PulseSnapshot p=ppg_process(&s,off,13000);
    assert(!p.data.finger_on && !p.data.heart_rate && !p.data.spo2 && !s.filled);
    assert(!simulate(&s,72,0.65f,1).data.heart_rate);
    assert(!simulate(&s,72,0.65f,2).data.spo2);
    assert(!simulate(&s,72,0.65f,3).data.heart_rate);
    OpticalSample clipped={100000,262143};
    assert(!ppg_process(&s,clipped,14000).data.finger_on);
    puts("PASS warm-up, spikes, finger removal, flat/weak/clipped and anti-correlated signals");
}

static void test_output(void)
{
    uint8_t hms[3];
    assert(parse_time("TIME 23:59:01",hms) && hms[0]==23 && hms[1]==59 && hms[2]==1);
    assert(!parse_time("TIME 24:01:02",hms) && !parse_time("TIME 09:60:01",hms));
    assert(env_is_night(22,14.99f) && env_is_night(6,0) && !env_is_night(7,0) &&
           !env_is_night(21,5) && !env_is_night(23,15) && !env_is_night(24,1));
    assert(env_smooth(10,20,true)==13.5f && env_smooth(10,20,false)==20);
    char frame[FRAME_CAP];
    EnvSnapshot e={0};
    PulseSnapshot p={0};
    unsigned n=firewater_encode(frame,&p,&e,3);
    assert(n==strlen(frame) && !strcmp(frame,"0,0,0,0,-1,-1,-999.00,-1.00,-1.0,0,-1,0,3\n"));
    e.flags=STATUS_CLOCK|STATUS_DHT|STATUS_LUX;
    e.data.temperature=-1.25f; e.data.lux=0.3f; e.data.is_night=true;
    p.flags=STATUS_MAX|STATUS_HR|STATUS_SPO2|STATUS_IRQ;
    p.raw.ir=262143; p.raw.red=262143; p.data.heart_rate=123; p.data.spo2=99;
    p.ac_ir=-262143; p.ac_red=-262143; p.data.finger_on=true;
    n=firewater_encode(frame,&p,&e,65535);
    assert(n==strlen(frame) && n*100*10<115200 && strstr(frame,",123,99,-1.25,0.00,0.3,1,1,191,65535\n"));
    puts("PASS time command, day/night boundaries, smoothing, invalid markers, FireWater framing and bandwidth");
}

int main(void)
{
    setbuf(stdout,NULL);
    test_drivers();
    test_ppg();
    test_output();
    return 0;
}
