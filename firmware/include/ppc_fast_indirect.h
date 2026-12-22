/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#pragma once

#include <stdint.h>
#include "config.h"

// Host-endian data appended to an exit. Only the PPC core writes it; executable bytes never change.
struct PPCFastMemo {
    uint64_t key; // generation in high 32 bits, aligned guest PC | EPOCH IR/PR bits in low 32 bits; 1 is the poison.
    // Known limit: 1 also equals generation 0 (the wrap latch) at PC 0 with IR on, reachable only after 2^32 invalidations.
    uintptr_t arm;
    uintptr_t helper;
    uintptr_t bridge;
    uint32_t event;
    uint32_t watch;
    uintptr_t stats;
};

// Stable word order for RC 'F', bridge dumps and the QEMU harness. Do not reorder.
enum {
    PPC_FI_ATTEMPTS,
    PPC_FI_TRANSFERS,
    PPC_FI_INT,
    PPC_FI_HCALL,
    PPC_FI_MSR,
    PPC_FI_VECTOR_LOW,
    PPC_FI_VECTOR_HIGH,
    PPC_FI_EVENT,
    PPC_FI_WATCH,
    PPC_FI_BUDGET,
    PPC_FI_MISS,
    PPC_FI_NULL,
    PPC_FI_EPOCH,
    PPC_FI_GENERATION,
    PPC_FI_MODE,
    PPC_FI_C_TURNS,
    PPC_FI_C_LAST_PC,
    PPC_FI_C_LRU_HIT,
    PPC_FI_C_HASH_HIT,
    PPC_FI_C_SLOW,
    PPC_FI_C_VERIFY,
    PPC_FI_C_TRANSLATE,
    // Samples, not counters: the last INT64 rejection and the latest fallback.
    PPC_FI_INT_HIGH,
    PPC_FI_INT_LOW,
    PPC_FI_LAST_PC,
    PPC_FI_LAST_REASON,
    // Appended counters: keep the original 26-word prefix stable.
    PPC_FI_MEMO_HITS,
    PPC_FI_MEMO_MISSES,
    PPC_FI_GEN_CODE,
    PPC_FI_GEN_TLB,
    PPC_FI_GEN_MODE,
    PPC_FI_GEN_UNIT,
    PPC_FI_C_WATCH,
    PPC_FI_WORDS
};

#if PPC_FAST_INDIRECT_STATS
#ifdef __cplusplus
extern "C" {
#endif
// Single writer (PPC core), read-only observers. Counters wrap modulo 2^32; never reset remotely.
extern volatile uint32_t ppc_fast_indirect_stats[PPC_FI_WORDS];
#ifdef __cplusplus
}
#endif
#endif
