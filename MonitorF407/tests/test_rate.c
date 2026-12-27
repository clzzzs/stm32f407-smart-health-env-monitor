/* Repeatable, generated optical fixtures. No personal data or clinical claims. */
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <assert.h>
#include "alg_ppg.h"

static uint32_t seed = 31782u;
static float noise(void)
{
    seed = 1664525u * seed + 1013904223u;
    return (int)(seed >> 16) / 32768.0f - 1.0f;
}

enum { CLEAN, ALTERNATING, SKIPPED, NOISE, STEP, DRIFT, NO_RED, FLAT };
static PulseSnapshot sample(PpgState *s, unsigned i, float rate, int mode)
{
    float beats = 0.21f + i * rate / (PPG_HZ * 60.0f);
    float a = 6.2831853f * beats;
    float x = sinf(a) + 0.17f * sinf(2 * a);
    if (mode == ALTERNATING && ((int)beats & 1)) x *= 0.43f;
    if (mode == SKIPPED && (int)beats % 7 == 3) x *= 0.07f;
    if (mode == DRIFT) x += 1.8f * sinf(0.013f*i) + 0.16f * noise();
    if (mode == NO_RED) x = sinf(0.08f*i);
    if (mode == NOISE) x = noise();
    if (mode == STEP) x = ((i/398u)&1) ? 5.0f : 0.0f;
    if (mode == FLAT) x = 0;
    OpticalSample z = {
        (uint32_t)(93000 + (mode == NO_RED ? 0 : 600 * x) + 8*noise()),
        (uint32_t)(122000 + 1200 * x + 10*noise())
    };
    return ppg_process(s,z,i*10u);
}

static int check(float rate, int mode, int seconds)
{
    PpgState s;
    int valid = 0, wrong = 0;
    ppg_reset(&s);
    for (unsigned i=0; i<(unsigned)seconds*PPG_HZ; ++i) {
        PulseSnapshot p = sample(&s,i,rate,mode);
        assert(!!(p.flags & STATUS_HR) == !!p.data.heart_rate);
        assert(!p.data.spo2 || p.data.heart_rate);
        if (i < 7*PPG_HZ) assert(!p.data.heart_rate);
        if (i%PPG_HZ != PPG_HZ-1 || !p.data.heart_rate) continue;
        valid++;
        if (fabsf(p.data.heart_rate-rate)>2.0f) wrong++;
    }
    int bad = rate ? (wrong || valid < (seconds-7)*0.6f) : valid;
    if (bad) printf("fail rate %.1f mode %d valid %d wrong %d\n",rate,mode,valid,wrong);
    return bad;
}

/* Low contrast, 50 Hz pickup, abrupt loss, and a moving baseline. */
static int stress(int mode)
{
    PpgState s;
    int valid=0,wrong=0;
    ppg_reset(&s);
    for(unsigned i=0;i<3600;i++){
        float t=i*.01f;
        float a=6.2831853f*1.20f*t;
        float x=sinf(a)+.22f*sinf(2*a);
        float ir=45*x+3*noise(), red=25*x+2*noise();
        if(mode==1){
            ir=800*x+2200*sinf(2.15f*t)+220*(i%2?1:-1);
            red=400*x+1000*sinf(2.15f*t)+380*(i%2?1:-1);
        }else if(mode==2){
            ir=1200*noise(); red=.5f*ir;
        }else if(mode==3){
            ir=1800*sinf(1.7f*t); red=.5f*ir;
        }else if(mode==4){
            ir=800*sinf(a); red=500*sinf(1.5f*a);
        }
        OpticalSample z={(uint32_t)(93000+red),(uint32_t)(122000+ir)};
        PulseSnapshot q=ppg_process(&s,z,i*10u);
        if(i%100==99 && q.data.heart_rate){
            valid++;
            if(abs(q.data.heart_rate-72)>3)wrong++;
        }
    }
    printf("stress %d: valid=%d, outliers=%d\n",mode,valid,wrong);
    return mode<2 ? (valid<24 || wrong>0) : valid>0;
}


int main(void)
{
    int bad = 0;
    for (int bpm=40; bpm<=200; ++bpm) bad += check((float)bpm,CLEAN,14);
    bad += check(77.3f,DRIFT,22);
    bad += check(88.0f,ALTERNATING,22);
    bad += check(83.0f,SKIPPED,22);
    bad += check(0,NOISE,120);
    bad += check(0,STEP,30);
    bad += check(0,FLAT,19);
    bad += check(0,NO_RED,19);
    for(int m=0;m<5;++m)bad+=stress(m);
    if (bad) return 1;
    PpgState s;
    ppg_reset(&s);
    for (unsigned i=0; i<1100; ++i) sample(&s,i,70,CLEAN);
    assert(abs(s.hr-70)<=2);
    for (unsigned i=1100; i<2000; ++i) sample(&s,i,103,CLEAN);
    assert(abs(s.hr-103)<=2);
    for (unsigned i=2000; i<2320; ++i) sample(&s,i,0,FLAT);
    assert(!s.hr && !s.spo2);
    for (unsigned i=2320; i<3400; ++i) sample(&s,i,83,CLEAN);
    assert(abs(s.hr-83)<=2);
    PulseSnapshot p=ppg_process(&s,(OpticalSample){250,300},34000);
    assert(!p.data.heart_rate && !p.data.finger_on && !p.data.spo2 && !s.candidate);
    for (unsigned i=0; i<1000; ++i) {
        p=sample(&s,i,65,CLEAN);
        if (i<700) assert(!p.data.heart_rate);
    }
    assert(abs(s.hr-65)<=2);
    puts("PASS rate sweep 40..200, alternating/missing pulses, drift, motion, noise, rate step and re-contact");
    return 0;
}
