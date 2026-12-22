/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#pragma once
#include "ppc_platform.h"

/* CPU 0 (68k) and CPU 3 (PPC) share one PIO command stream, DMA read
 * cursor and chip cache. Wide/unaligned accesses call narrower ones. */
static uint32_t pi5_owner, pi5_depth;

static inline unsigned pi5_take(unsigned core)
{
    const unsigned me = core + 1;
    if (__atomic_load_n(&pi5_owner, __ATOMIC_RELAXED) == me) {
        ++pi5_depth;
        return me;
    }
    unsigned expected = 0;
    while (!__atomic_compare_exchange_n(&pi5_owner, &expected, me, 0,
                                         __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        expected = 0;
        __asm__ volatile("yield");
    }
    pi5_depth = 1;
    return me;
}

static inline void pi5_release(unsigned *guard)
{
    (void)guard;
    if (--pi5_depth == 0) __atomic_store_n(&pi5_owner, 0, __ATOMIC_RELEASE);
}

#define PI5_GUARD() \
    uint64_t mpidr; \
    __asm__ volatile("mrs %0, MPIDR_EL1" : "=r"(mpidr)); \
    unsigned bus_guard __attribute__((cleanup(pi5_release))) = pi5_take(pi5_cpu(mpidr))
