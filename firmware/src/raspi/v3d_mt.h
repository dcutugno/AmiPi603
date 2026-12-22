/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#if PI5_V3D
#include "../bcm2712/v71_mt.h"
#else
#include "v3d_mt_blocks.h"
#endif

static uint8_t* mtEmit(uint8_t* p, unsigned block)
{
    const struct V3dMtBlock* b = v3d_mt_blocks + block;
    for (unsigned i = 0; i < b->count; i++) {
        uint64_t word = v3d_mt_words[b->offset + i];
        v3dStoreLe32(p, word); v3dStoreLe32(p + 4, word >> 32); p += 8;
    }
    return p;
}
static unsigned mtArgument(unsigned arg, unsigned channel, unsigned slot)
{
    return V3D_MT_ARG_0_0_0 + arg * 12 + channel * 3 + slot;
}
static uint8_t* mtOutput(uint8_t* p, unsigned scale, unsigned channel)
{
    p = mtEmit(p, scale == 4 ? V3D_MT_SCALE4 : scale == 2 ? V3D_MT_SCALE2 : V3D_MT_SCALE1);
    return mtEmit(p, V3D_MT_OUT0 + channel);
}
static inline unsigned mtProgram(uint8_t* arena, struct V3dJob* j, const uint32_t* combine, unsigned dual, unsigned fog, unsigned alpha, unsigned factor, unsigned textured)
{
    // no shader cache yet; at most 512 programs, each proven by the host generator to fit 4096 bytes.
    unsigned offset = j->mt_code_bytes;
    uint8_t* p = arena + G_MT_CODE + offset;
    p = mtEmit(p, factor ? V3D_MT_HEAD_FACTOR0 + (dual ? 2 : textured) : dual ? V3D_MT_HEAD1 : V3D_MT_HEAD0);
    unsigned alive[2] = { 1, 1 };
    for (unsigned stage = 0; stage < 2; stage++) {
        const uint32_t* s = combine + 4 + stage * 11;
        p = mtEmit(p, V3D_MT_FACTOR);
        for (unsigned part = 0; part < 2; part++) {
            unsigned op = s[part]; alive[part] &= !!op;
            if (!alive[part]) { continue; }
            if (!part && op >= 10) {
                p = mtEmit(p, V3D_MT_DOT_START);
                for (unsigned ch = 0; ch < 3; ch++) {
                    for (unsigned k = 0; k < 2; k++) { p = mtEmit(p, mtArgument(s[2+k], ch, k)); }
                    p = mtEmit(p, V3D_MT_DOT_ADD);
                }
                for (unsigned ch = 0; ch < (op == 11 ? 4u : 3u); ch++) {
                    p = mtEmit(p, V3D_MT_DOT_RESULT); p = mtOutput(p, s[8], ch);
                }
            } else if (!(part && s[0] == 11 && alive[0])) {
                for (unsigned ch = part ? 3 : 0; ch < (part ? 4u : 3u); ch++) {
                    for (unsigned k = 0; k < 3; k++) { p = mtEmit(p, mtArgument(s[2+3*part+k], ch, k)); }
                    p = mtEmit(p, V3D_MT_OP1 + op - 1); p = mtOutput(p, s[8+part], ch);
                }
            }
        }
    }
    if (fog) { p = mtEmit(p, factor ? V3D_MT_FOG_FACTOR : V3D_MT_FOG); }
    p = mtEmit(p, alpha ? V3D_MT_ALPHA : V3D_MT_TAIL);
    j->mt_code_bytes = ((unsigned)(p - arena - G_MT_CODE) + 63) & ~63u;
    while (p < arena + G_MT_CODE + j->mt_code_bytes) { v3dStoreLe32(p, 0); p += 4; }
    j->mt_used = 1;
    return V3D_GUEST_VA + G_MT_CODE + offset;
}
