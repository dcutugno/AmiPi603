/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#pragma once
#include <stdint.h>

/* Keep BPPC physical and guest addresses identical for SDMA. The low alias
 * used by Pi 4 would overwrite BL31 and break subsequent PSCI calls. */
#define PI5_BPPC_BASE 0x40000000ULL
#define PI5_SD_HOST   0xffffffa000fff000ULL
#define PI5_SD_CLOCK  200000000u

static inline int pi5_board_fits(uint64_t base, uint64_t size, uint64_t bytes)
{
    return base <= PI5_BPPC_BASE && PI5_BPPC_BASE - base <= size &&
           bytes <= size - (PI5_BPPC_BASE - base);
}

/* The extra memory of the PPC lies in what is left of the first block, clear of the Pi's low megabytes. */
static inline int pi5_extra_fits(uint64_t base, uint64_t size, uint64_t pa, uint64_t bytes)
{
    return pa >= base && pa >= 0x04000000ULL && bytes <= base + size - pa && pa <= base + size;
}

static inline unsigned pi5_boot_core(unsigned index)
{
    /* Service the board and fan first, then SD, then PPC. */
    return index == 0 ? 2 : index == 1 ? 1 : 3;
}

/* Wait for release so a held keyboard chord cannot trigger a reset loop.
 * Discard samples from a reset driven by the board itself. */
static inline int pi5_reset_released(uint32_t *samples, int active, int ignore)
{
    if (!active || ignore) {
        int reset = !ignore && *samples == 8;
        *samples = 0;
        return reset;
    }
    if (*samples < 8) ++*samples;
    return 0;
}

static inline unsigned pi5_cpu(uint64_t mpidr)
{
    return (mpidr >> 8) & 3u;
}
