/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. https://mozilla.org/MPL/2.0/.
*/
#pragma once

// Included only by rc.c and the standalone diagnostics harness. log_ring/log_total belong to that caller.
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
        log_ring[(at + i) % LOG_SIZE] = text[i];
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

DIAG_INTEGER void ppcDiagnosticPoll(uint64_t now, uint64_t freq)
{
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
        *out++ = '\n';
        diagLog(line, out - line);
        reported = 1;
    }
}
#endif
