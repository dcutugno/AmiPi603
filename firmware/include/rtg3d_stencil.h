/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include "rtg3d_protocol.h"
static inline unsigned rtg3dStencilValid(const uint32_t* s)
{
    return s[0] <= 1 && s[1] <= 7 && s[2] <= 255 && s[3] <= 255 && s[4] <= 255 &&
           s[5] <= 7 && s[6] <= 7 && s[7] <= 7;
}
static inline unsigned rtg3dStencilOp(unsigned old, unsigned op, unsigned ref, unsigned mask)
{
    unsigned v = old;
    switch (op) {
        case 0: v = 0; break; case 2: v = ref; break;
        case 3: v = old < 255 ? old + 1 : 255; break;
        case 4: v = old ? old - 1 : 0; break;
        case 5: v = old ^ 255; break; case 6: v = (old + 1) & 255; break;
        case 7: v = (old - 1) & 255; break;
    }
    return (old & ~mask) | (v & mask);
}
// IO: clear=0, upload=1, read=2; x,y,w,h, sample bits, EA/value, mask EA, write mask.
static inline unsigned rtg3dStencilIoValid(const uint32_t* a, unsigned width, unsigned height)
{
    if (a[0] > 2 || a[1] > width || a[2] > height || a[3] > width-a[1] || a[4] > height-a[2] ||
        (a[5] != 8 && a[5] != 16 && a[5] != 32) || a[8] > 255) { return 0; }
    if (a[0] == 0) { return a[6] <= 255 && !a[7]; }
    uint64_t n = (uint64_t)a[3] * a[4];
    return (a[0] != 2 || (a[5] == 32 && !a[7])) &&
        (uint64_t)a[6] + n * (a[5]/8) <= UINT64_C(0x100000000) &&
        (!a[7] || (uint64_t)a[7] + n <= UINT64_C(0x100000000));
}
