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
