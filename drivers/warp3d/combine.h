/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/.
 * API constants/semantics: Warp3D V5 SDK; implementation independently written. */
#pragma once
#include "rtg3d_combine.h"

static unsigned combineArg(uint32_t value, unsigned stage, unsigned alpha)
{
    unsigned complement = value >> 31; value &= 0x7fffffffu;
    unsigned group = value / 3, kind = value % 3, source;
    if (group == 0) source = 0;
    else if (group == 1) source = 1;
    else if (group == 2) source = stage + 2;
    else if (group == 3 || group == 4) source = group - 1;
    else if (group == 20) source = 4;
    else return 32;
    if (alpha && kind == 0) return 32; // No scalar interpretation of an explicit RGB operand.
    return source | ((kind == 1 || (kind == 2 && alpha)) ? 8 : 0) | (complement << 4);
}
static void combineEnvironment(uint32_t* s, unsigned stage, unsigned env)
{
    unsigned t = 2 + stage;
    s[0] = s[1] = 4; s[2] = 0; s[3] = t; s[4] = 4;
    s[5] = 8; s[6] = t | 8; s[7] = 12; s[8] = s[9] = 1;
    switch (env) {
        case W3D_REPLACE: s[0] = s[1] = 2; break;
        case W3D_DECAL: s[0] = 8; s[2] = t; s[3] = 0; s[4] = t | 8; s[1] = 1; break;
        case W3D_BLEND: s[0] = 8; s[2] = 4; s[3] = 0; s[4] = t; break;
        case W3D_ADD: s[0] = 5; break;
        case W3D_SUB: s[0] = 6; break;
        case W3D_OFF: s[0] = s[1] = 0; break;
    }
}
static uint32_t setCombine(uint32_t* current, const struct TagItem* tags)
{
    uint32_t next[RTG3D_COMBINE_WORDS];
    for (unsigned i = 0; i < RTG3D_COMBINE_WORDS; i++) next[i] = current[i];
    unsigned stage = 2, count = 0, models[2] = { 0, 0 };
    while (tags && tags->ti_Tag != TAG_DONE) {
        if (++count > 4096) return W3D_ILLEGALINPUT;
        uint32_t tag = tags->ti_Tag; uintptr_t data = tags->ti_Data; tags++;
        if (tag == TAG_IGNORE) continue;
        if (tag == TAG_MORE) { tags = (const struct TagItem *)(uintptr_t)data; continue; }
        if (tag == TAG_SKIP) { if (data > 4096-count) return W3D_ILLEGALINPUT; tags += data; count += data; continue; }
        if (tag == W3D_BLEND_STAGE) { if (data > 1) return W3D_ILLEGALINPUT; stage = data; continue; }
        if (stage > 1) return W3D_ILLEGALINPUT;
        uint32_t* s = next + 4 + stage * 11;
        if (tag == W3D_ENV_MODE) {
            if (data < W3D_REPLACE || data > W3D_OFF || models[stage] == 2) return W3D_ILLEGALINPUT;
            // combined BLEND lacks a specified factor source; ADD/SUB omit alpha semantics in the SDK PDF.
            // Explicit RGB/alpha combiners implement these formulas without guessing the combined shorthand.
            if (data == W3D_BLEND || data == W3D_ADD || data == W3D_SUB) return W3D_ILLEGALINPUT;
            models[stage] = 1; combineEnvironment(s, stage, data); continue;
        }
        if (models[stage] == 1) return W3D_ILLEGALINPUT;
        models[stage] = 2;
        if (tag >= W3D_COLOR_ARG_A && tag <= W3D_ALPHA_ARG_C) {
            unsigned i = tag - W3D_COLOR_ARG_A, arg = combineArg(data, stage, i >= 3);
            if (arg > 28) return W3D_ILLEGALINPUT;
            s[2+i] = arg;
        } else if (tag == W3D_COLOR_COMBINE || tag == W3D_ALPHA_COMBINE) {
            if (data > (tag == W3D_COLOR_COMBINE ? 11u : 9u)) return W3D_ILLEGALINPUT;
            s[tag == W3D_ALPHA_COMBINE] = data;
        } else if (tag == W3D_COLOR_SCALE || tag == W3D_ALPHA_SCALE) {
            if (data != 1 && data != 2 && data != 4) return W3D_ILLEGALINPUT;
            s[tag == W3D_COLOR_SCALE ? 8 : 9] = data;
        } else if (tag == W3D_BLEND_FACTOR) {
            const W3D_Color* color = (const W3D_Color *)(uintptr_t)data;
            if (!color || !(color->r >= 0 && color->r <= 1 && color->g >= 0 && color->g <= 1 &&
                           color->b >= 0 && color->b <= 1 && color->a >= 0 && color->a <= 1)) return W3D_ILLEGALINPUT;
            s[10] = argb(color->r, color->g, color->b, color->a);
        } else return W3D_ILLEGALINPUT;
    }
    if (!rtg3dCombineValid(next)) return W3D_ILLEGALINPUT;
    for (unsigned i = 0; i < RTG3D_COMBINE_WORDS; i++) current[i] = next[i];
    return W3D_SUCCESS;
}
