/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. https://mozilla.org/MPL/2.0/.
*/
#pragma once

// log_ring/log_total belong to the platform or standalone diagnostics harness.
#include "ppc_diagnostics.h"

#if PPC_BOARD
struct PPCHeartbeat ppc_heartbeat;
#if PPC_IRQ_LAT
struct PPCIrqLat ppc_irq_lat;
volatile uint32_t rtg_lat[3];
uint32_t mmu_lat[4];
#endif
uint32_t* ppc_diagnostic_msr;
uint32_t ppc_host_fault_mask;

// First record on each core survives guest resets. No retained host-restart area exists in the linker script.
static struct HostFault {
    uint32_t claimed, core, vector, pc, msr;
    uint64_t esr, elr, far, spsr, x10, x12;
} host_fault[8];

// Also called from SError without a SIMD save: keep this entire path integer-only, lock-free and MMIO-free.
#if defined(__aarch64__)
#define DIAG_INTEGER __attribute__((target("general-regs-only")))
#else
#define DIAG_INTEGER
#endif
static DIAG_INTEGER char* diagText(char* out, const char* text)
{
    while (*text) {
        *out++ = *text++;
    }
    return out;
}

static DIAG_INTEGER char* diagHex(char* out, const char* name, uint64_t value, unsigned digits)
{
    out = diagText(out, name);
    while (digits) {
        *out++ = "0123456789abcdef"[(value >> (--digits * 4)) & 15];
    }
    return out;
}

static DIAG_INTEGER void diagLog(const char* text, uint32_t length)
{
    // Reserve the entire line, so even a crashed print_lock owner cannot block or interleave it.
    const uint32_t at = __atomic_fetch_add(&log_total, length, __ATOMIC_RELAXED);
    for (uint32_t i = 0; i < length; i++) {
#ifdef BCM2712
        /* The Pi 5 UART consumer must distinguish a reservation from published text. */
        __atomic_store_n(&log_ring[(at + i) % LOG_SIZE], text[i], __ATOMIC_RELEASE);
#else
        log_ring[(at + i) % LOG_SIZE] = text[i];
#endif
    }
#if PPC_WATCHDOG == 1
    log_to_memory(at + length - 1);
    if (length > 448) log_to_memory(at + length - 449);
#endif
    __atomic_thread_fence(__ATOMIC_RELEASE);
}

DIAG_INTEGER void ppcRecordHostFault(uint32_t core, uint32_t vector, uint64_t esr, uint64_t elr,
                                    uint64_t far, uint64_t spsr, const uint64_t* frame, int fatal)
{
    struct HostFault* record = &host_fault[(core & 3) + (fatal ? 4 : 0)];
    uint32_t expected = 0;
    if (fatal) {
        __atomic_fetch_or(&ppc_host_fault_mask, 1u << (core & 3), __ATOMIC_RELEASE);
    }
    if (!__atomic_compare_exchange_n(&record->claimed, &expected, 1, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
        return;
    }
    record->core = core;
    record->vector = vector;
    record->esr = esr;
    record->elr = elr;
    record->far = far;
    record->spsr = spsr;
    record->pc = core == 3 ? (uint32_t)frame[18] : __atomic_load_n(&ppc_heartbeat.pc, __ATOMIC_RELAXED);
    uint32_t* msr = __atomic_load_n(&ppc_diagnostic_msr, __ATOMIC_ACQUIRE);
    record->msr = msr ? __atomic_load_n(msr, __ATOMIC_RELAXED) : 0;
    record->x10 = frame[10];
    record->x12 = frame[12];
    char line[320];
    char* out = diagText(line, "\n[HOST-FAULT]");
    out = diagHex(out, " core=", core, 1);
    out = diagHex(out, " vector=", vector, 4);
    out = diagHex(out, " fatal=", fatal, 1);
    out = diagHex(out, " ESR=", esr, 16);
    out = diagHex(out, " ELR=", elr, 16);
    out = diagHex(out, " FAR=", far, 16);
    out = diagHex(out, " SPSR=", spsr, 8);
    out = diagHex(out, core == 3 ? " PPC-x18=" : " PPC-last-C-PC=", record->pc, 8);
    out = diagHex(out, " PPC-MSR=", record->msr, 8);
    out = diagHex(out, " x10=", record->x10, 16);
    out = diagHex(out, " x12=", record->x12, 16);
    *out++ = '\n';
    diagLog(line, out - line);
    __atomic_store_n(&record->claimed, 2, __ATOMIC_RELEASE);
}

#if PPC_IRQ_TIMING
// Start only after boot. Cap telemetry at four windows per source.
struct PPCIrqWindow ppc_irq_ext = { .count = PPC_IRQ_N+1 }, ppc_irq_dec = { .count = PPC_IRQ_N+1 };
uint64_t ppc_ext_edge, ppc_ext_observed, ppc_ext_taken, ppc_dec_due;

#if PPC_IRQ_SPANS
struct PPCSpan ppc_spans[8];
uint32_t ppc_span_next, ppc_span_active, ppc_dec_sealed;
struct PPCDecBin ppc_dec_bins[PPC_DEC_BINS];

static DIAG_INTEGER void decReport(void)
{
    static unsigned sent;
    const unsigned stop = __atomic_load_n(&ppc_dec_sealed, __ATOMIC_ACQUIRE);
    while (sent < stop) {
        const struct PPCDecBin *b = &ppc_dec_bins[sent++];
        char line[160];
        char *out = diagHex(line, "[DLY] bin=", sent, 2);
        out = diagHex(out, " n=", b->samples, 8);
        out = diagHex(out, " max=", b->peak, 8);
        out = diagHex(out, " pre=", b->first, 8);
        out = diagHex(out, " f=", b->flags, 1);
        out = diagHex(out, " pc=", b->pc, 8);
        out = diagHex(out, " via=", b->via, 1);
        out = diagHex(out, " seen=", b->seen, 8);
        out = diagHex(out, " op=", b->op, 1);
        out = diagHex(out, " at=", b->arg, 8);
        out = diagHex(out, " dt=", b->overlap, 8);
        *out++ = '\n';
        diagLog(line, out-line);
    }
}
#endif

static DIAG_INTEGER void irqReport(struct PPCIrqWindow *w, const char *label, unsigned *round, uint64_t freq)
{
    unsigned n = __atomic_load_n(&w->count, __ATOMIC_ACQUIRE);
    if (*round >= 4 || n < PPC_IRQ_N) return;
    if (n == PPC_IRQ_N) {
        // The producer waits at count == N. Sort only on the housekeeper core.
        for (unsigned i=1; i<PPC_IRQ_N; i++) {
            uint32_t x = w->ticks[i];
            unsigned j = i;
            while (j && w->ticks[j-1] > x) {
                w->ticks[j] = w->ticks[j-1];
                --j;
            }
            w->ticks[j] = x;
        }
        char line[160];
        char *out = diagHex(line, label, ++*round, 1);
        out = diagHex(out, " hz=", freq, 8);
        out = diagHex(out, " n=", PPC_IRQ_N, 4);
        out = diagHex(out, " p50=", w->ticks[63], 8);
        out = diagHex(out, " p95=", w->ticks[121], 8);
        out = diagHex(out, " max=", w->ticks[127], 8);
        *out++ = '\n';
        diagLog(line, out-line);
        out = diagHex(line, w == &ppc_irq_ext ? "[WAIT] EXT r=" : "[WAIT] DEC r=", *round, 1);
        out = diagHex(out, " blocked=", w->blocked, 4);
        out = diagHex(out, " masked=", w->masked, 4);
        out = diagHex(out, " before=", w->peak_first, 8);
        out = diagHex(out, " after=", w->peak - w->peak_first, 8);
        out = diagHex(out, " flags=", w->peak_flags, 1);
        out = diagHex(out, " pc=", w->peak_pc, 8);
#if PPC_IRQ_SPANS
        out = diagHex(out, " via=", w->peak_path, 1);
        out = diagHex(out, " seen=", w->peak_seen, 8);
        out = diagHex(out, " op=", w->peak_op, 1);
        out = diagHex(out, " at=", w->peak_arg, 8);
        out = diagHex(out, " dt=", w->peak_overlap, 8);
#endif
        *out++ = '\n';
        diagLog(line, out-line);
    }
    if (*round < 4) {
        w->blocked = w->masked = 0;
        __atomic_store_n(&w->count, 0, __ATOMIC_RELEASE);
    }
}
#endif

DIAG_INTEGER void ppcDiagnosticPoll(uint64_t now, uint64_t freq)
{
#if PPC_IRQ_TIMING
    static uint64_t next;
    static unsigned ext_round, dec_round;
    if (!next) next = now + 35 * freq;
#if PPC_IRQ_SPANS
    static unsigned epoch;
    decReport();
    if (now >= next && (epoch <= PPC_DEC_BINS || ext_round < 4 || dec_round < 4)) {
#else
    if (now >= next && (ext_round < 4 || dec_round < 4)) {
#endif
        next = now + 3 * freq;
        irqReport(&ppc_irq_ext, "\n[IRQ] EXT round=", &ext_round, freq);
        irqReport(&ppc_irq_dec, "\n[IRQ] DEC round=", &dec_round, freq);
#if PPC_IRQ_SPANS
        if (epoch <= PPC_DEC_BINS) {
            ++epoch;
            __atomic_store_n(&ppc_span_active, epoch <= PPC_DEC_BINS ? epoch : 0, __ATOMIC_RELEASE);
        }
#endif
    }
#endif
    static uint64_t observed;
    static int reported;
    const uint64_t ticks = __atomic_load_n(&ppc_heartbeat.ticks, __ATOMIC_ACQUIRE);
    if (!ticks || __atomic_load_n(&ppc_heartbeat.paused, __ATOMIC_ACQUIRE) || ticks != observed) {
        observed = ticks;
        reported = 0;
        return;
    }
    // A long C operation and a healthy indirect-only EE=0 loop can both trigger this evidence, not a diagnosis.
    if (!reported && now >= ticks && now - ticks >= 5 * freq) {
        char line[128];
        char* out = diagText(line, "\n[PPC-HEARTBEAT] no C turn for >=5s");
        out = diagHex(out, " last-C-PC=", __atomic_load_n(&ppc_heartbeat.pc, __ATOMIC_RELAXED), 8);
        out = diagHex(out, " last-C-MSR=", __atomic_load_n(&ppc_heartbeat.msr, __ATOMIC_RELAXED), 8);
#if USER_HOST
        {
            extern volatile uint32_t ppc_io_mark, user_host_mark, user_host_stage;
            out = diagHex(out, " io=", ppc_io_mark, 8);
            out = diagHex(out, " host=", user_host_mark, 8);
            out = diagHex(out, "/", user_host_stage, 1);
        }
#endif
        *out++ = '\n';
        diagLog(line, out - line);
        reported = 1;
    }
}
#endif
