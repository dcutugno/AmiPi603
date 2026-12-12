/* MPL-2.0. Deterministic nested core-2 timing, no hardware timing claim. */
#include <assert.h>
#include <stdio.h>
#include "audio_perf.h"
static uint64_t now;
uint64_t hdmiTestUs(void) { return now; }
static uint64_t value(const uint32_t* s,unsigned pair) { return ((uint64_t)s[2*pair]<<32)|s[2*pair+1]; }
int main(void)
{
    uint32_t s[AUDIO_PERF_WORDS]; audioPerfReset();
    now=10; unsigned v=audioPerfEnter(AP_V3D);
    now=30; unsigned y=audioPerfEnter(AP_YIELD); uint64_t begin=now;
    now=32; unsigned h=audioPerfEnter(AP_HDMI);
    now=35; unsigned p=audioPerfEnter(AP_PAULA); audioPerfBatch(192);
    now=45; audioPerfLeave(p); now=48; audioPerfLeave(h);
    now=50; audioPerfLeave(y); audioPerfYield(1,begin);
    now=60; audioPerfLeave(v); now=80; audioPerfYield(0,80);
    audioPerfIdle(2,8); audioPerfState(s);
    assert(value(s,0)==30 && value(s,1)==30 && value(s,2)==10 && value(s,3)==4 && value(s,4)==6 && value(s,5)==16);
    assert(value(s,6)==2 && value(s,7)==1 && value(s,8)==20 && value(s,9)==20 && value(s,10)==20);
    assert(value(s,11)==1 && value(s,12)==192 && value(s,13)==80);
    audioPerfReset(); now=90; audioPerfState(s); assert(value(s,13)==10 && !value(s,7));
    puts("PASS core-2 nested exclusive time, inclusive V3D yield total/max/last, sampled idle and reset"); return 0;
}
