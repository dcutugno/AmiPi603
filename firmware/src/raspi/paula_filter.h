/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include <stdint.h>
struct PaulaFilterChannel {
    int32_t fixed_x, fixed_y;
    int32_t x1, x2, y1, y2;
};
struct PaulaFilter {
    struct PaulaFilterChannel channel[2];
    uint64_t clips;
};
// 48 kHz, coefficients Q2.30, histories in PCM * 4096. No FP/SIMD.
void paulaFilterFrame(struct PaulaFilter* filter, int16_t pcm[2], unsigned led_on);
