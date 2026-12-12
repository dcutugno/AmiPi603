/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "audio_perf.h"
#if (PPC_BOARD && PPC_PAULA_HDMI) || defined(AUDIO_PERF_HOST_TEST)
// Core 2 only. Exclusive categories; nesting restores the caller's category.
// Time outside instrumented sections is OTHER, not falsely reported as idle.
static uint64_t totals[AP_CATEGORIES], last, epoch, hz;
static uint64_t checks, services, delay, maximum, latest, batches, frames;
static unsigned current, initialized;
uint64_t audioPerfNow(void)
{
#if defined(HDMI_AUDIO_HOST_TEST) || defined(AUDIO_PERF_HOST_TEST)
    extern uint64_t hdmiTestUs(void); hz=1000000; return hdmiTestUs();
#elif defined(PAULA_HOST_TEST)
    extern uint64_t paulaTestTicks(void), paulaTestFrequency(void);
    hz=paulaTestFrequency(); return paulaTestTicks();
#else
    uint64_t t;
    if (!hz) { __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(hz)); }
    __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(t)); return t;
#endif
}
static void charge(uint64_t now) { totals[current]+=now-last; last=now; }
unsigned audioPerfEnter(unsigned category)
{
    uint64_t now=audioPerfNow();
    if (!initialized) { last=epoch=now; initialized=1; }
    charge(now); unsigned previous=current; current=category; return previous;
}
void audioPerfLeave(unsigned previous) { charge(audioPerfNow()); current=previous; }
void audioPerfYield(unsigned serviced, uint64_t start)
{
    checks++;
    if (!serviced) { return; }
    services++; latest=audioPerfNow()-start; delay+=latest;
    if (latest>maximum) { maximum=latest; }
}
void audioPerfIdle(uint64_t elapsed,unsigned weight) { totals[AP_IDLE]+=elapsed*weight; }
void audioPerfBatch(unsigned count) { batches++; frames+=count; }
static uint64_t us(uint64_t t) { return hz ? (t/hz)*1000000+(t%hz)*1000000/hz : 0; }
static void pair(uint32_t* p,uint64_t v) { p[0]=(uint32_t)(v>>32); p[1]=(uint32_t)v; }
void audioPerfState(uint32_t state[AUDIO_PERF_WORDS])
{
    uint64_t now=audioPerfNow();
    if (!initialized) { last=epoch=now; initialized=1; }
    charge(now);
    for (unsigned i=0;i<AP_CATEGORIES;i++) { pair(state+2*i,us(totals[i])); }
    pair(state+12,checks); pair(state+14,services); pair(state+16,us(delay));
    pair(state+18,us(maximum)); pair(state+20,us(latest));
    pair(state+22,batches); pair(state+24,frames); pair(state+26,us(now-epoch));
}
void audioPerfReset(void)
{
    for (unsigned i=0;i<AP_CATEGORIES;i++) { totals[i]=0; }
    checks=services=delay=maximum=latest=batches=frames=0;
    initialized=1; last=epoch=audioPerfNow(); // Preserve a possibly active caller category.
}
#endif
