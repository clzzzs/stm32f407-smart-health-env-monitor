#include "a_quality.h"
#include <math.h>
#include <string.h>
#define FILTER_N 4
static uint32_t moving_average(uint32_t input,
                               uint32_t buffer[FILTER_N],
                               uint8_t *index,
                               uint8_t *count,
                               uint64_t *sum)
{
  *sum -= buffer[*index];
  buffer[*index] = input;
  *sum += input;
  *index = (uint8_t)((*index + 1) % FILTER_N);
  if (*count < FILTER_N)
  {
    (*count)++;
  }
  return (uint32_t)(*sum / *count);
}

static int32_t remove_baseline(uint32_t input,
                               int32_t *baseline,
                               uint8_t *initialized)
{
  if (*initialized == 0)
  {
    *baseline = (int32_t)input;
    *initialized = 1;
  }
  *baseline += ((int32_t)input - *baseline) / 32;
  return (int32_t)input - *baseline;
}

typedef struct
{
  float hp_x_prev;
  float hp_y_prev;
  float lp_y_prev;
} PpgBandpass;

static float ppg_bandpass(float input, PpgBandpass *filter)
{
  const float hp_alpha = 0.888f;  /* 高通约 0.5 Hz，采样率 25 Hz */
  const float lp_alpha = 0.501f;  /* 低通约 4 Hz，采样率 25 Hz */
  float hp = hp_alpha * (filter->hp_y_prev + input - filter->hp_x_prev);
  filter->hp_x_prev = input;
  filter->hp_y_prev = hp;
  float output = filter->lp_y_prev + lp_alpha * (hp - filter->lp_y_prev);
  filter->lp_y_prev = output;
  return output;
}

#define SAMPLE_RATE_HZ       25U
#define VOFA_MODE 1U
#define SETTLE_N (2U*SAMPLE_RATE_HZ)
/* 手指检测：进入/退出阈值与连续样本数（依据正式 PCB 采样数据设定） */
#define FINGER_ENTER_IR     50000U
#define FINGER_EXIT_IR      20000U
#define FINGER_ENTER_COUNT  5U
#define FINGER_EXIT_COUNT   3U
/* MAX30102 超过 2 s 没有新样本 -> 判定采集失效 */
#define MAX_SAMPLE_TIMEOUT_MS  2000U
/* DHT20 采集周期 2 s，超过 3 倍周期没有成功更新 -> 温湿度数据失效 */
#define DHT_VALID_TIMEOUT_MS   6000U
#define SPO2_WINDOW_SAMPLES  100U
#define SPO2_DC_MIN             50000U
#define SPO2_DC_SPAN_PERCENT    20U

/* First differences suppress drift. 200 samples at 25 Hz. */
#define HR_N 200U
static uint16_t pulse_period_rate(const float *x)
{
  float r[39] = {0};
  float energy=0.0f, largest=0.0f, best=0.0f;
  unsigned i,k;
  for (i=1;i<HR_N;i++)
  {
    float d=x[i]-x[i-1];
    energy+=d*d;
    if (d*d>largest) largest=d*d;
  }
  if (energy<200.0f || largest>0.12f*energy) return 0U;
  for (k=9;k<=38;k++)
  {
    float ab=0.0f,aa=0.0f,bb=0.0f;
    for (i=k+1;i<HR_N;i++)
    {
      float a=x[i]-x[i-1], b=x[i-k]-x[i-k-1];
      ab+=a*b; aa+=a*a; bb+=b*b;
    }
    if (aa>0.0f && bb>0.0f) r[k]=ab/sqrtf(aa*bb);
    if (k>=10 && k<=37 && r[k]>best) best=r[k];
  }
  /* Prefer the first strong local maximum over its multiples. */
  for (k=10;k<=37;k++)
  {
    if (r[k]>=0.40f && r[k]>=0.85f*best &&
        r[k]>r[k-1] && r[k]>=r[k+1])
      return (uint16_t)((60U*SAMPLE_RATE_HZ+k/2)/k);
  }
  return 0U;
}

/* ---- DHT20 温湿度：分阶段轮询，避免阻塞 MAX30102 采样 ---- */
/* 4:1 decimation feeds A's independent 25 Hz autocorrelation estimator.
 * Avoid filling primary gaps with an uncorroborated rate. */
static struct {
    PpgBandpass bp;
    uint32_t sum4, buf[FILTER_N];
    uint64_t total;
    int32_t baseline;
    uint8_t n, idx, cnt, init;
    uint16_t size, rate;
    float window[HR_N];
} q;
void Quality_Reset(void){memset(&q,0,sizeof(q));}
uint16_t Quality_Update(uint32_t ir, int finger)
{
    if(!finger){if(q.n||q.init) Quality_Reset();return 0;}
    q.sum4+=ir;
    if(++q.n==4){
        uint32_t avg=moving_average(q.sum4/4,q.buf,&q.idx,&q.cnt,&q.total);
        q.sum4=q.n=0;
        q.window[q.size++]=ppg_bandpass((float)remove_baseline(avg,&q.baseline,&q.init),&q.bp);
        if(q.size==HR_N){
            q.rate=pulse_period_rate(q.window);
            q.size-=SAMPLE_RATE_HZ;
            memmove(q.window,q.window+SAMPLE_RATE_HZ,sizeof(float)*q.size);
        }
    }
    return q.rate;
}
