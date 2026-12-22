/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. https://mozilla.org/MPL/2.0/.
*/
#pragma once

#include <stdint.h>
#include "config.h"

#if PPC_BOARD
#ifdef __cplusplus
extern "C" {
#endif

// Separate cache line: PPC publishes, housekeeper samples. PC/MSR are last-C samples, not live registers.
struct PPCHeartbeat {
    uint64_t ticks;
    uint32_t pc, msr, paused;
} __attribute__((aligned(64)));
extern struct PPCHeartbeat ppc_heartbeat;
#if PPC_IRQ_LAT
// raised: written by the board (any core) when the line goes up, cleared by the PPC core at vector selection.
// ee: of the samples in each bucket, those the dispatcher once found waiting with MSR[EE] clear.
struct PPCIrqLat {
    uint64_t raised;
    uint32_t bucket[6], ee[6], worst, worst_pc, worst_ee, waited_ee;
};
extern struct PPCIrqLat ppc_irq_lat;
extern uint32_t mmu_lat[4];             // MMU operations: count, ticks; tlbie alone: count, ticks
#endif
extern uint32_t* ppc_diagnostic_msr;
extern uint32_t ppc_host_fault_mask;

#if PPC_IRQ_TIMING
// One writer on the PPC core. The housekeeper only reads a sealed window.
enum { PPC_IRQ_N = 128 };
struct PPCIrqWindow {
    uint32_t count;
    uint32_t ticks[PPC_IRQ_N];
    // Single PPC writer. Identify the first arbitration that deferred this edge.
    uint64_t deferred;
#if PPC_IRQ_SPANS
    uint64_t seen_origin, seen_time;
    uint32_t seen_path, peak_seen, peak_path, peak_op, peak_arg, peak_overlap;
#endif
    uint32_t first_ticks, first_pc, first_flags;
    uint32_t peak, peak_first, peak_pc, peak_flags, blocked, masked;
};
extern struct PPCIrqWindow ppc_irq_ext, ppc_irq_dec;
extern uint64_t ppc_ext_edge, ppc_ext_observed, ppc_ext_taken, ppc_dec_due;

static inline __attribute__((always_inline)) uint64_t ppcIrqClock(void)
{
#ifdef PPC_IRQ_TEST_CLOCK
    return PPC_IRQ_TEST_CLOCK();
#else
    uint64_t now;
    __asm__ volatile("isb; mrs %0, CNTPCT_EL0" : "=r"(now) :: "memory");
    return now;
#endif
}

#if PPC_IRQ_SPANS
// On the PPC core only. Record long operations while collecting IRQ windows.
// The IRQ and mtdec paths never write the operation ring.
enum { PPC_IRQ_TIMER = 1, PPC_IRQ_MTDEC, PPC_IRQ_BRIDGE };
enum { PPC_SPAN_READ = 1, PPC_SPAN_WRITE, PPC_SPAN_MMU, PPC_SPAN_JIT };
struct PPCSpan {
    uint64_t start, end;
    uint32_t op, arg;
};
extern struct PPCSpan ppc_spans[8];
extern uint32_t ppc_span_next, ppc_span_active;

// The housekeeper advances the index. The PPC core seals older bins on
// its next DEC delivery. No reuse, no reader on the open bin.
enum { PPC_DEC_BINS = 14 };
struct PPCDecBin {
    uint32_t samples, peak, first, flags, pc, via, seen, op, arg, overlap;
};
extern struct PPCDecBin ppc_dec_bins[PPC_DEC_BINS];
extern uint32_t ppc_dec_sealed;

static inline __attribute__((always_inline)) void ppcIrqSeen(
    struct PPCIrqWindow *w, uint64_t origin, uint64_t now, uint32_t path)
{
    if (!origin || origin == w->seen_origin) return;
    w->seen_origin = origin;
    w->seen_time = now;
    w->seen_path = path;
}

static inline __attribute__((always_inline)) uint64_t ppcSpanStart(void)
{
    return __atomic_load_n(&ppc_span_active, __ATOMIC_RELAXED) ? ppcIrqClock() : 0;
}

static inline __attribute__((always_inline)) void ppcSpanEnd(uint64_t start, uint32_t op, uint32_t arg)
{
    if (!start) return;
    const uint64_t end = ppcIrqClock();
    if (end - start < 128) return;
    struct PPCSpan *s = &ppc_spans[ppc_span_next++ & 7];
    s->start = start;
    s->end = end;
    s->op = op;
    s->arg = arg;
}

static inline __attribute__((always_inline)) void ppcIrqPeak(struct PPCIrqWindow *w, uint64_t origin)
{
    const uint64_t end = origin + w->peak_first;
    w->peak_seen = w->peak_path = 0;
    if (origin == w->seen_origin && origin <= w->seen_time && w->seen_time <= end) {
        w->peak_seen = (uint32_t)(w->seen_time - origin);
        w->peak_path = w->seen_path;
    }
    w->peak_overlap = w->peak_arg = w->peak_op = 0;
    for (unsigned i = 0; i < 8; ++i) {
        const struct PPCSpan *s = &ppc_spans[i];
        const uint64_t lo = s->start > origin ? s->start : origin;
        const uint64_t hi = s->end < end ? s->end : end;
        if (hi > lo && hi - lo > w->peak_overlap) {
            w->peak_overlap = (uint32_t)(hi - lo);
            w->peak_op = s->op;
            w->peak_arg = s->arg;
        }
    }
}
#endif

enum { PPC_IRQ_MASKED = 1, PPC_IRQ_FAULT = 2, PPC_IRQ_EXTERNAL = 4 };
static inline __attribute__((always_inline)) void ppcIrqDefer(
    struct PPCIrqWindow *w, uint64_t origin, uint32_t pc, uint32_t flags)
{
    if (!origin || !flags || w->deferred == origin) return;
    if (__atomic_load_n(&w->count, __ATOMIC_ACQUIRE) >= PPC_IRQ_N) {
#if PPC_IRQ_SPANS
        if (w != &ppc_irq_dec || !__atomic_load_n(&ppc_span_active, __ATOMIC_ACQUIRE)) return;
#else
        return;
#endif
    }
    uint64_t delta = ppcIrqClock() - origin;
    if (delta > 0xffffffffu) return;
    w->deferred = origin;
    w->first_ticks = (uint32_t)delta;
    w->first_pc = pc;
    w->first_flags = flags;
}

static inline __attribute__((always_inline)) void ppcIrqSample(struct PPCIrqWindow *w, uint64_t origin, uint32_t pc)
{
    uint32_t n = __atomic_load_n(&w->count, __ATOMIC_ACQUIRE);
#if PPC_IRQ_SPANS
    const uint32_t bin = w == &ppc_irq_dec ? __atomic_load_n(&ppc_span_active, __ATOMIC_ACQUIRE) : 0;
    if (w == &ppc_irq_dec && (bin || __atomic_load_n(&ppc_dec_sealed, __ATOMIC_RELAXED)))
        __atomic_store_n(&ppc_dec_sealed, bin ? bin - 1 : (uint32_t)PPC_DEC_BINS, __ATOMIC_RELEASE);
    if (!origin || (!bin && n >= PPC_IRQ_N)) return;
#else
    if (!origin || n >= PPC_IRQ_N) return;
#endif
    uint64_t delta = ppcIrqClock() - origin;
    if (delta > 0xffffffffu) return;
    const uint32_t flags = w->deferred == origin ? w->first_flags : 0;
#if PPC_IRQ_SPANS
    if (bin) {
        struct PPCDecBin *b = &ppc_dec_bins[bin - 1];
        if (!b->samples++ || delta > b->peak) {
            struct PPCIrqWindow tmp;
            tmp.peak_first = flags ? w->first_ticks : (uint32_t)delta;
            tmp.seen_origin = w->seen_origin;
            tmp.seen_time = w->seen_time;
            tmp.seen_path = w->seen_path;
            ppcIrqPeak(&tmp, origin);
            b->peak = (uint32_t)delta;
            b->first = tmp.peak_first;
            b->flags = flags;
            b->pc = flags ? w->first_pc : pc;
            b->via = tmp.peak_path;
            b->seen = tmp.peak_seen;
            b->op = tmp.peak_op;
            b->arg = tmp.peak_arg;
            b->overlap = tmp.peak_overlap;
        }
    }
    if (n >= PPC_IRQ_N) return;
#endif
    w->ticks[n] = (uint32_t)delta;
    w->blocked += flags != 0;
    w->masked += (flags & PPC_IRQ_MASKED) != 0;
    if (!n || delta > w->peak) {
        w->peak = (uint32_t)delta;
        w->peak_first = flags ? w->first_ticks : (uint32_t)delta;
        w->peak_pc = flags ? w->first_pc : pc;
        w->peak_flags = flags;
#if PPC_IRQ_SPANS
        ppcIrqPeak(w, origin);
#endif
    }
    __atomic_store_n(&w->count, n+1, __ATOMIC_RELEASE);
}
#endif

static inline uint32_t ppcHostFaults(void)
{
    return __atomic_load_n(&ppc_host_fault_mask, __ATOMIC_ACQUIRE);
}

void ppcRecordHostFault(uint32_t core, uint32_t vector, uint64_t esr, uint64_t elr,
                        uint64_t far, uint64_t spsr, const uint64_t* frame, int fatal);
void ppcDiagnosticPoll(uint64_t now, uint64_t freq);

#ifdef __cplusplus
}
#endif
#endif
