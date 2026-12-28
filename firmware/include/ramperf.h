/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include "ramblack.h"
#include <stdint.h>
/* One writer (PPC core) per field. Mailbox/UDP readers never clear counters.
   Single-word samples are atomic. Adjacent words can straddle an event. */
enum { RD_MAGIC, RD_I, RD_LOAD, RD_STORE, RD_TLBIE, RD_CODE, RD_COMPILES,
       RD_JIT_LO, RD_JIT_HI, RD_DEC, RD_DEC_MAX, RD_DEC_LATE, RD_EXT,
       RD_HZ, RD_DSI, RD_ISI,
#if PI5_RAMCOST
       RD_X, RD_INV_LO, RD_INV_HI, RD_FILL_LO, RD_FILL_HI, RD_ABORT_LO, RD_ABORT_HI,
       RD_LAST, RD_QUICK, RD_REUSE, RD_FILLS, RD_LOOPS, RD_PC_A, RD_PC_B,
#endif
       RD_WORDS };
struct RamPerf { uint32_t v[RD_WORDS]; uint64_t ticks, due;
#if PI5_RAMCOST
    uint64_t elapsed[3];
#endif
 };
#ifdef __cplusplus
extern "C" {
#endif
extern struct RamPerf rd_perf;
#ifdef __cplusplus
}
#endif
#define RD_INLINE static inline __attribute__((always_inline))
RD_INLINE uint32_t rd_get(unsigned i)
{
#if PI5_RAMCOST
    if (i==RD_X) return 0x52445831u;
    if (i>=RD_INV_LO && i<=RD_ABORT_HI) {
        unsigned n=i-RD_INV_LO;
        return __atomic_load_n(rd_perf.elapsed+n/2,__ATOMIC_RELAXED) >> ((n&1)*32);
    }
#endif
    if (i==RD_MAGIC) return 0x52445031u;
    if (i==RD_JIT_LO || i==RD_JIT_HI)
        return __atomic_load_n(&rd_perf.ticks,__ATOMIC_RELAXED) >> (i==RD_JIT_LO ? 0 : 32);
    return __atomic_load_n(rd_perf.v+i,__ATOMIC_RELAXED);
}
RD_INLINE void rd_put(unsigned i,uint32_t x) { __atomic_store_n(rd_perf.v+i,x,__ATOMIC_RELAXED); }
RD_INLINE void rd_inc(unsigned i) { rd_put(i,rd_get(i)+1); }
RD_INLINE void rd_compile(uint32_t ticks)
{
    rd_inc(RD_COMPILES);
    __atomic_store_n(&rd_perf.ticks,__atomic_load_n(&rd_perf.ticks,__ATOMIC_RELAXED)+ticks,__ATOMIC_RELAXED);
}
RD_INLINE void rd_deadline(uint64_t due) { __atomic_store_n(&rd_perf.due,due,__ATOMIC_RELAXED); }
RD_INLINE void rd_delivery(uint64_t now,uint32_t hz)
{
    uint64_t due=__atomic_load_n(&rd_perf.due,__ATOMIC_RELAXED);
    rd_put(RD_HZ,hz);
    if (!due || due>now || !hz) return;
    uint64_t diff=now-due;
    uint32_t delay=diff>UINT32_MAX ? UINT32_MAX : (uint32_t)diff;
    rd_inc(RD_DEC);
    if (delay>rd_get(RD_DEC_MAX)) rd_put(RD_DEC_MAX,delay);
    if (diff*1000>=hz) rd_inc(RD_DEC_LATE);
}
RD_INLINE void rd_vector(uint32_t vector)
{
    if (vector==0x1000) rd_inc(RD_I);
    if (vector==0x1100) rd_inc(RD_LOAD);
    if (vector==0x1200) rd_inc(RD_STORE);
    if (vector==0x500) rd_inc(RD_EXT);
    if (vector==0x300) rd_inc(RD_DSI);
    if (vector==0x400) rd_inc(RD_ISI);
}
#if PI5_RAMCOST
RD_INLINE void rd_add(unsigned n,uint64_t delta)
{
    uint64_t *p=rd_perf.elapsed+n;
    __atomic_store_n(p,__atomic_load_n(p,__ATOMIC_RELAXED)+delta,__ATOMIC_RELAXED);
}
struct RdTrace { uint64_t at; uint32_t previous, older, streak, msr; };
/* One probe per millisecond at most. A pair of identical PCs also
   qualifies. Break the streak across gaps and changed execution modes. */
RD_INLINE void rd_probe(struct RdTrace *t,uint64_t now,uint32_t period,uint32_t pc,uint32_t msr)
{
    uint64_t gap=now-t->at;
    if (!period || gap<period) return;
#if PI5_BLACKBOX
    bb_pc(pc);
#endif
    if (!t->at || gap>4ULL*period || t->msr!=msr) t->streak=1;
    else if (t->streak<2 || pc!=t->older) t->streak=2;
    else if (t->streak<64 && ++t->streak==64) {
        rd_put(RD_PC_A,t->previous);
        rd_put(RD_PC_B,pc);
        rd_inc(RD_LOOPS);
    }
    t->at=now; t->older=t->previous; t->previous=pc; t->msr=msr;
}
#if defined(__cplusplus) && defined(__aarch64__)
RD_INLINE uint64_t rd_clock()
{
    uint64_t t;
    __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(t)::"memory");
    return t;
}
struct RdTimer {
    unsigned n;
    uint64_t start;
    explicit RdTimer(unsigned slot) : n(slot), start(slot<3 ? rd_clock() : 0) {}
    ~RdTimer() { if (n<3) rd_add(n,rd_clock()-start); }
};
#endif
#endif
#undef RD_INLINE
