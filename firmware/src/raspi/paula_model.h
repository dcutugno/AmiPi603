/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include <stdint.h>
#include "paula_filter.h"

#define PAULA_RATE 48000u
#define PAULA_PAL_HZ 3546895u
#define PAULA_NTSC_HZ 3579545u
#define PAULA_CHIP_BYTES 0x200000u
#define PAULA_MIN_PERIOD 113u

// Time unit: 1/(CCK frequency * 48000) seconds. A CCK is 48000 units;
// one PCM frame is clock_hz units. No floating point or cumulative rounding.
struct PaulaChannel {
    uint32_t location, pointer, length, remaining, period, volume;
    uint16_t data, word;
    unsigned state, dma, low;
    int sample;
    uint64_t deadline, words, loops, transitions, resyncs;
};
struct PaulaModel {
    uint8_t* chip;
    uint32_t chip_bytes, clock_hz;
    uint16_t dmacon, adkcon, intreq, intena;
    unsigned output_mask, led_filter, discard_output;
    struct PaulaFilter filter;
    uint64_t time, frame_time, frames, writes, shadow_misses, modulation_writes;
    uint64_t period_clamps, resyncs, late_events;
    int64_t area[2]; // Mixed PCM level * elapsed time since the last frame boundary.
    struct PaulaChannel channel[4];
    // Optional host trace: event 0=DMA fetch, 1=output transition, 2=dummy fetch.
    void (*trace)(void*, uint64_t, unsigned, unsigned, uint32_t, uint16_t);
    void* trace_context;
};
void paulaInit(struct PaulaModel* model, uint8_t* chip, uint32_t bytes, uint32_t clock_hz);
void paulaAdvance(struct PaulaModel* model, uint64_t time);
void paulaWrite(struct PaulaModel* model, uint64_t time, uint32_t address, uint32_t value, unsigned bytes);
// Raw exact box stage, also used to isolate resampling in host measurements.
void paulaBoxFrame(struct PaulaModel* model, int16_t pcm[2]);
void paulaFrame(struct PaulaModel* model, int16_t pcm[2]);
