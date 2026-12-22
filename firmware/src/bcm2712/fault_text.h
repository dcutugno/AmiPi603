/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>

/* Core 2 only, after publication of a fatal record. Restrict the data-side
 * inspection to aligned A64 words between the bootstrap and the vectors.
 * Neither a guest address nor an arbitrary ELR can become a memory probe. */
static inline int pi5TextWord(uint64_t pc, uintptr_t first, uintptr_t limit, uint32_t *word)
{
    if (pc < first || pc >= limit || (pc & 3) || limit - pc < 4) return 0;
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)pc;
    /* Instructions are little-endian even on a big-endian data kernel. */
    *word = p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
    return 1;
}
