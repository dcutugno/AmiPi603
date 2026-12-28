/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#if PI5_BLACKBOX
#include <stdint.h>
#define BB_FN static inline __attribute__((always_inline))
#define BB_R(v) __atomic_load_n(&(v),__ATOMIC_ACQUIRE)
#define BB_W(v,x) __atomic_store_n(&(v),(x),__ATOMIC_RELEASE)
struct BlackBox {
    uint32_t beat[4],owner[3],since[3],wait[4],start[4],sd,usb;
    uint32_t n,e,pc[256],vec[16],at[16];
};
#ifdef __cplusplus
extern "C" {
#endif
extern struct BlackBox rdbb;
#ifdef __cplusplus
}
#endif
#ifndef BB_HOST
BB_FN unsigned bb_cpu(void) {
    uint64_t id; asm volatile("mrs %0,mpidr_el1":"=r"(id));
    return (id|(id>>8))&3;
}
BB_FN uint32_t bb_now(void) {
    uint64_t t; asm volatile("mrs %0,cntpct_el0":"=r"(t)); return t>>10;
}
#endif
BB_FN void bb_beat(void) { BB_W(rdbb.beat[bb_cpu()],bb_now()); }
BB_FN void bb_pc(uint32_t pc) {
    uint32_t n=BB_R(rdbb.n);
    BB_W(rdbb.pc[n&255],pc); BB_W(rdbb.n,n+1); bb_beat();
}
BB_FN void bb_vector(uint32_t v,uint32_t pc) {
    uint32_t e=BB_R(rdbb.e);
    BB_W(rdbb.vec[e&15],v); BB_W(rdbb.at[e&15],pc); BB_W(rdbb.e,e+1);
}
BB_FN int bb_take(volatile void *p,unsigned k) {
    unsigned c=bb_cpu();
    if (__atomic_test_and_set(p,__ATOMIC_ACQUIRE)) {
        if (BB_R(rdbb.wait[c])!=k+1) {
            BB_W(rdbb.start[c],bb_now()); BB_W(rdbb.wait[c],k+1);
        }
        return 1;
    }
    BB_W(rdbb.wait[c],0); BB_W(rdbb.since[k],bb_now()); BB_W(rdbb.owner[k],c+1);
    return 0;
}
BB_FN void bb_cancel(void) { BB_W(rdbb.wait[bb_cpu()],0); }
BB_FN void bb_drop(volatile void *p,unsigned k) {
    BB_W(rdbb.owner[k],0); __atomic_clear(p,__ATOMIC_RELEASE);
}
BB_FN unsigned bb_waiters(void) {
    unsigned mask=0;
    for(unsigned i=0;i<4;i++) if(BB_R(rdbb.wait[i])) mask|=1u<<i;
    return mask;
}
/* Non-blocking snapshot. A changing ring is flagged, never retried on the TX path. */
#define BB_WORDS 320
static inline void bb_snapshot(uint32_t *a,uint32_t seq,uint32_t hz) {
    bb_beat();
    a[0]=0x42425831; a[1]=seq; a[2]=hz;
    a[3]=BB_R(rdbb.n); a[4]=BB_R(rdbb.e);
    for(unsigned i=0;i<4;i++) {
        a[5+i]=BB_R(rdbb.beat[i]); a[9+i]=BB_R(rdbb.wait[i]); a[13+i]=BB_R(rdbb.start[i]);
    }
    for(unsigned i=0;i<3;i++) {
        a[17+i]=BB_R(rdbb.owner[i]); a[20+i]=BB_R(rdbb.since[i]);
    }
    a[23]=BB_R(rdbb.sd); a[24]=BB_R(rdbb.usb);
    for(unsigned i=0;i<256;i++) a[32+i]=BB_R(rdbb.pc[i]);
    for(unsigned i=0;i<16;i++) {
        a[288+2*i]=BB_R(rdbb.vec[i]); a[289+2*i]=BB_R(rdbb.at[i]);
    }
    a[25]=BB_R(rdbb.n); a[26]=BB_R(rdbb.e); a[27]=bb_now();
    for(unsigned i=28;i<32;i++) a[i]=0;
}
#else
#define bb_take(p,k) __atomic_test_and_set(p,__ATOMIC_ACQUIRE)
#define bb_drop(p,k) __atomic_clear(p,__ATOMIC_RELEASE)
#define bb_cancel() ((void)0)
#endif
