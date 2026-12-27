#include "alg_ppg.h"
#include <math.h>
#include <string.h>

void ppg_reset(PpgState *s)
{
    memset(s, 0, sizeof(*s));
}

/* The original 100 Hz AC rings also serve the oxygen calculation. Only the
 * period estimator resamples to 25 Hz. All work buffers belong to this stream. */
enum { DECIM=4, N=PPG_WINDOW/DECIM, KMAX=39, KMIN=7, RADIUS=9, L=N-2*RADIUS, EDGES=N-5 };
/* Keep the ring layout, peak spacing and lag limits in sync with the sampler. */
#if PPG_HZ != 100u || PPG_WINDOW != 500u
#error Review period estimator dimensions when changing the PPG sampling rate
#endif
#define PERIOD_SCALE (60.0f*PPG_HZ/DECIM)

static float correlation(const float *x, const float *y, unsigned count)
{
    float xy=0,xx=0,yy=0;
    for(unsigned j=0;j<count;++j){
        xx+=x[j]*x[j]; yy+=y[j]*y[j]; xy+=x[j]*y[j];
    }
    return xx>0 && yy>0 ? xy/sqrtf(xx*yy) : 0;
}

/* Small amounts of clipping in the period search limit the influence of a
 * single motion transient. No modification of the samples used for SpO2. */
static int normalize(float *x, unsigned n)
{
    float m=0,ss=0,peak=0;
    for(unsigned j=0;j<n;++j)m+=x[j];
    m/=n;
    for(unsigned j=0;j<n;++j){
        x[j]-=m;
        ss+=x[j]*x[j];
        if(fabsf(x[j])>peak)peak=fabsf(x[j]);
    }
    if(ss<16.0f*n || peak*peak>0.17f*ss)return 0;
    float gain=sqrtf(n/ss);
    for(unsigned j=0;j<n;++j){
        float a=x[j]*gain;
        x[j]=a/sqrtf(1.0f+.2f*a*a);
    }
    return 1;
}


/* Second order Butterworth high pass, 0.80 Hz at 25 Hz. Apply in both
 * directions within a complete window, so no state crosses contact gaps. */
static void detrend(float *x)
{
    for(unsigned pass=0;pass<2;pass++){
        float last=x[pass?N-1:0], older=last, y1=0,y2=0;
        for(unsigned t=0;t<N;t++){
            unsigned i=pass?N-1-t:t;
            float raw=x[i];
            float y=0.867432004f*(raw-2*last+older)+1.717211835f*y1-0.752516182f*y2;
            older=last; last=raw; y2=y1; y1=y; x[i]=y;
        }
    }
}

/* Centered local mean removes slow contact-pressure drift. Compare both
 * the pulsatile signal and its slope so equal-height peaks are not required. */
static int periodicity(PpgState *s,const float *input,float *score,int collect,int high)
{
    float *x=s->work.bin,*wave=s->work.wave,*edge=s->work.edge;
    unsigned pos=s->head;
    for(unsigned j=0;j<N;++j){
        float sum=0;
        for(unsigned u=0;u<DECIM;++u){
            sum+=input[pos];
            if(++pos==PPG_WINDOW)pos=0;
        }
        x[j]=sum/DECIM;
    }
    if(high)detrend(x);
    for(unsigned t=0;t<L;++t){
        unsigned j=RADIUS+t;
        float sum=0;
        for(unsigned k=t;k<=t+2*RADIUS;++k)sum+=x[k];
        wave[t]=(x[j-1]+x[j]+x[j+1])/3.0f-sum/(2*RADIUS+1);
    }
    for(unsigned t=0;t<EDGES;++t){
        unsigned j=t+2;
        edge[t]=(x[j-2]+x[j-1]+x[j]-x[j+1]-x[j+2]-x[j+3])/3.0f;
    }
    if(high){
        /* Scale a pulse against nearby energy, with a floor tied to the
         * whole window. Do not amplify near-flat regions. */
        float total=0;
        for(unsigned j=0;j<EDGES;++j)total+=edge[j]*edge[j];
        if(total<16*EDGES)return 0;
        for(unsigned j=0;j<EDGES;++j){
            unsigned lo=j>12?j-12:0, hi=j+13<EDGES?j+13:EDGES;
            float energy=0;
            for(unsigned t=lo;t<hi;++t)energy+=edge[t]*edge[t];
            x[j]=sqrtf(total/(.1f*total+EDGES*energy/(hi-lo)));
        }
        for(unsigned j=0;j<EDGES;++j)edge[j]*=x[j];
        for(unsigned j=0;j<L;++j)wave[j]*=x[j+RADIUS-2];
    }
    if(!normalize(wave,L)||!normalize(edge,EDGES))return 0;
    if(collect){
        /* A periodic history must not keep a value alive after a flat tail. */
        float recent=0;
        for(unsigned j=EDGES-25;j<EDGES;++j)recent+=edge[j]*edge[j];
        if(recent<1.0f)return 0;
        /* Positive slope of absorbance corresponds to falling detector counts.
         * Keep one steep edge per refractory interval. */
        unsigned n=0;
        for(unsigned j=1;j<EDGES-1;++j){
            if(edge[j]<0.5f || edge[j]<=edge[j-1] || edge[j]<edge[j+1])continue;
            if(n && j-s->work.peaks[n-1]<7){
                if(edge[j]>edge[s->work.peaks[n-1]])s->work.peaks[n-1]=(uint8_t)j;
            }else if(n<sizeof(s->work.peaks))s->work.peaks[n++]=(uint8_t)j;
        }
        s->work.count=(uint8_t)n;
    }
    for(unsigned k=KMIN-1;k<=KMAX;++k){
        score[k]=.45f*correlation(wave,wave+k,L-k)+.55f*correlation(edge,edge+k,EDGES-k);
    }
    return 1;
}

static float support(const PpgState *s,float lag)
{
    unsigned n=s->work.count,hits=0;
    if(n<3 || EDGES-1-s->work.peaks[n-1]>1.6f*lag+2.0f)return 0;
    for(unsigned j=1;j<n;++j){
        int dt=s->work.peaks[j]-s->work.peaks[j-1];
        if(fabsf(dt-lag)<=0.18f*lag+0.5f)hits++;
    }
    return hits<2 ? 0 : hits/(float)(n-1);
}

/* A secondary notch may split one pulse into two edges. Count a pair
 * once when tracking or when the fundamental is unambiguous. */
static int tracked_edges(const PpgState *s,float period,int unambiguous)
{
    const uint8_t *p=s->work.peaks;
    unsigned n=s->work.count, hits=0, direct=0, slots=0;
    if(n<4 || EDGES-1-p[n-1]>1.5f*period)return 0;
    for(unsigned j=1;j<n;++j){
        float d=p[j]-p[j-1];
        ++slots;
        if(fabsf(d-period)<.18f*period+.5f){++hits;++direct;}
        else if(d<.78f*period && j+1<n &&
                fabsf((p[j+1]-p[j-1])-period)<.14f*period+.5f){
            ++hits; ++j;
        }
    }
    return (direct || unambiguous) && hits>=3 && (unambiguous ? 3*hits>=2*slots : 4*hits>=3*slots);
}

static uint16_t search_rate(PpgState *s,int high,uint16_t previous)
{
    float *ir=s->work.ir_score,*red=s->work.red_score;
    float best=0,lag=0;
    if(!periodicity(s,s->red_ac,red,0,high)||!periodicity(s,s->ir_ac,ir,1,high))return 0;
    for(int k=KMIN-1;k<=KMAX;++k)ir[k]=.7f*ir[k]+.3f*red[k];
    for(unsigned k=KMIN;k<KMAX;++k){
        float y=ir[k],l=ir[k-1],r=ir[k+1];
        if(y<.32f || y<=l || y<r || red[k]<.22f)continue;
        float offset=.5f*(l-r)/(l-2.0f*y+r);
        float period=k+offset;
        if(period<7.35f || period>37.95f)continue;
        float matches=support(s,period);
        int tracking=previous && fabsf(PERIOD_SCALE/period-previous)<.09f*previous+1;
        /* Near-perfect repetitions with a weak half-period correlation
         * can also establish the initial rate despite split slopes. */
        int unambiguous=high && y>.82f && red[k]>.75f && k>=14 &&
                         ir[k/2]<.20f && ir[(k+1)/2]<.20f;
        if(high && (tracking || unambiguous) && y>=.46f && red[k]>.32f &&
           tracked_edges(s,period,unambiguous)){
            if(matches<.65f)matches=.65f;
        }
        if(matches<.45f || (matches<.6f && y<.50f))continue;
        if(y<.38f && (!high || matches<.65f || red[k]<.30f))continue;
        if(high && period>30.0f && y<.55f)continue;
        float quality=y+.32f*matches;
        if(quality>best){
            best=quality;
            lag=period;
        }
    }
    if(!lag)return 0;
    return (uint16_t)(PERIOD_SCALE/lag+.5f);
}

/* Reject flat or broadband last seconds before considering the 5 s
 * history. Pair adjacent samples to cancel alternating 50 Hz pickup. */
static int live_signal(const FilterState *f)
{
    unsigned i=f->cursor;
    float energy=0, rough=0, last=0;
    for(unsigned j=0;j<BASELINE_LEN/2;++j){
        float x=(float)f->dc_ring[i];
        if(++i==BASELINE_LEN)i=0;
        x=(x+f->dc_ring[i])*.5f-f->dc;
        if(++i==BASELINE_LEN)i=0;
        energy+=x*x;
        if(j)rough+=(x-last)*(x-last);
        last=x;
    }
    return energy>12.0f*12.0f*(BASELINE_LEN/2) && rough<.55f*energy;
}

/* Do not publish an isolated rate. Require consecutive, compatible windows,
 * and forget both the candidate and the displayed value on loss of signal. */
static void evaluate(PpgState *s)
{
    uint16_t prior=s->candidate, previous=s->hr;
    s->candidate=0;

    s->hr = 0;
    s->spo2 = 0;
    if(!live_signal(&s->ir))return;
    float r0 = 0, i0 = 0;
    for (unsigned j = 0; j < PPG_WINDOW; ++j) {
        r0 += s->red_ac[j];
        i0 += s->ir_ac[j];
    }
    r0 /= PPG_WINDOW;
    i0 /= PPG_WINDOW;
    float rr = 0, ii = 0, ri = 0, peak = 0;
    for (unsigned j = 0; j < PPG_WINDOW; ++j) {
        float r = s->red_ac[j] - r0;
        float i = s->ir_ac[j] - i0;
        rr += r*r;
        ii += i*i;
        ri += r*i;
        if (fabsf(i) > peak) peak = fabsf(i);
    }
    float ir_rms = sqrtf(ii / PPG_WINDOW);
    if (ir_rms < 15.0f || ir_rms < 0.00018f*s->ir.dc ||
        ir_rms > 0.12f*s->ir.dc || peak > 4.5f*ir_rms) return;
    s->candidate=search_rate(s,0,previous);
    /* Preserve clear low-rate pulses. Retry on the drift-rejected path
     * only when the original signal lacks a supported peak. */
    if(!s->candidate)s->candidate=search_rate(s,1,previous);
    if(!s->candidate || !prior ||
       fabsf((float)s->candidate-prior) > 0.12f*prior+2.0f)return;
    s->hr=(uint16_t)((s->candidate+prior+1u)/2u);
    if(previous && fabsf((float)s->hr-previous)<0.12f*previous)
        s->hr=(uint16_t)((s->hr*2u+previous+1u)/3u);
    /* Require correlated wavelengths and stable pulsation before reporting R.
     * This empirical course curve is not a calibration for this breakout. */
    if (ir_rms < 0.00035f*s->ir.dc || ir_rms > .025f*s->ir.dc || s->red.dc < 1000.0f || rr < 100.0f*PPG_WINDOW ||
        ri < 0.80f*sqrtf(rr*ii)) return;
    float ratio = sqrtf(rr / ii) * (s->ir.dc / s->red.dc);
    if (ratio < 0.35f || ratio > 1.40f) return;
    float pct = (-45.06f * ratio + 30.354f) * ratio + 94.845f;
    if (pct >= 1.0f && pct <= 100.0f) s->spo2 = (uint8_t)(pct + 0.5f);
}

PulseSnapshot ppg_process(PpgState *s, OpticalSample sample, uint32_t ms)
{
    PulseSnapshot out = {0};
    out.data.timestamp = ms;
    out.raw = sample;
    out.flags = STATUS_MAX;
    /* A clipped channel or a break in contact invalidates the current estimate.
     * Never carry a measurement through a gap to a new finger. */
    if (sample.ir >= 262140u || sample.red >= 262140u || sample.ir < FINGER_THRESHOLD) {
        if (s->finger || s->contact_count) ppg_reset(s);
        return out;
    }
    if (!s->finger && ++s->contact_count >= 5u) s->finger = true;
    if (!s->finger) return out;
    out.data.finger_on = true;
    out.ac_red = filter_push(&s->red, sample.red);
    out.ac_ir = filter_push(&s->ir, sample.ir);
    if (s->ir.count < BASELINE_LEN) return out;
    s->red_ac[s->head] = out.ac_red;
    s->ir_ac[s->head] = out.ac_ir;
    s->head = (s->head+1u) % PPG_WINDOW;
    if (s->filled < PPG_WINDOW) ++s->filled;
    if (++s->step >= PPG_HZ) {
        s->step = 0;
        if (s->filled == PPG_WINDOW) evaluate(s);
    }
    out.data.heart_rate = s->hr;
    out.data.spo2 = s->spo2;
    if (s->hr) out.flags |= STATUS_HR;
    if (s->spo2) out.flags |= STATUS_SPO2;
    return out;
}
