/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>
/* Three consecutive L3 tables for the bootstrap VA. Preserve physical
 * addresses and MAIR, shareability and access flags of the L2 blocks.
 * Only entire firmware text pages are RO. Stack below boot stays RW. */
enum { PI5_GUARD_PAGES = 3*512 };
static inline int pi5TextMap(uint64_t *table, uint64_t pa, uint64_t start, uint64_t end)
{
    if ((pa & 0x1fffff) || start != 0x80000 || end < 0x200000 ||
        end > PI5_GUARD_PAGES*4096u) return 0;
    for (unsigned i=0; i<PI5_GUARD_PAGES; ++i) {
        uint64_t off=(uint64_t)i*4096;
        uint64_t attr=MMU_ACCESS|MMU_ISHARE|MMU_ATTR_CACHED|MMU_DIR;
        if (off>=start && off+4096<=end) attr|=MMU_READ_ONLY;
        table[i]=(pa+off)|attr;
    }
    return 1;
}
