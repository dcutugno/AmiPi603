/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>
#define MMU_ACCESS 1
#define MMU_ISHARE 2
#define MMU_ALLOW_EL0 4
#define MMU_READ_ONLY 8
#define MMU_ATTR_CACHED 16
static inline void mmu_map(uint64_t a, uint64_t b, uint64_t c, unsigned d, unsigned e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; }
