/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include "rtg3d_protocol.h"

// Per stage: RGB op, alpha op, RGB A/B/C, alpha A/B/C, RGB scale, alpha scale, ARGB factor.
// Ops: disabled, A, B, C, A*B, A+B, A-B, A+B-.5, C*A+(1-C)*B, A*B+C, dot RGB, dot RGBA.
// Arguments: low 3 bits previous/diffuse/texture0/texture1/factor; bit3 alpha; bit4 complement.
static inline unsigned rtg3dCombineValid(const uint32_t* c)
{
    if (c[0] > RTG3D_HANDLES || !rtg3dFilterValid(c[1]) || c[2] > 1 || c[3] > 1) { return 0; }
    for (unsigned stage = 0; stage < 2; stage++) {
        const uint32_t* s = c + 4 + stage * 11;
        if (s[0] > 11 || s[1] > 9) { return 0; }
        for (unsigned i = 2; i < 8; i++) {
            if (s[i] > 28 || (s[i] & 7) > 4 || (i >= 5 && !(s[i] & 8))) { return 0; }
        }
        if ((s[8] != 1 && s[8] != 2 && s[8] != 4) || (s[9] != 1 && s[9] != 2 && s[9] != 4)) { return 0; }
    }
    return 1;
}
static inline void rtg3dCombineDefault(uint32_t* c)
{
    for (unsigned i = 0; i < RTG3D_COMBINE_WORDS; i++) { c[i] = 0; }
    for (unsigned stage = 0; stage < 2; stage++) {
        uint32_t* s = c + 4 + stage * 11;
        s[0] = s[1] = stage ? 0 : 4;
        s[2] = 0; s[3] = 2 + stage; s[4] = 4;
        s[5] = 8; s[6] = 10 + stage; s[7] = 12;
        s[8] = s[9] = 1; s[10] = 0xffffffff;
    }
}

static inline unsigned rtg3dCombineUses(const uint32_t* c, unsigned source)
{
    unsigned alive[2] = { 1, 1 };
    for (unsigned stage = 0; stage < 2; stage++) {
        const uint32_t* s = c + 4 + stage * 11;
        for (unsigned part = 0; part < 2; part++) {
            unsigned op = s[part]; alive[part] &= !!op;
            if (!alive[part] || (part && s[0] == 11 && alive[0])) { continue; }
            unsigned mask = op <= 3 ? 1u << (op - 1) : op == 8 || op == 9 ? 7 : 3;
            for (unsigned k = 0; k < 3; k++) {
                if ((mask & (1u << k)) && (s[2+3*part+k] & 7) == source) { return 1; }
            }
        }
    }
    return 0;
}
