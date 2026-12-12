/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#pragma once
#include <stdint.h>
#define HDMI_AUDIO_RATE 48000u
#define HDMI_AUDIO_RING_WORDS 256u
struct HdmiTone { unsigned frame, phase; };
struct HdmiRing {
    uint32_t words[HDMI_AUDIO_RING_WORDS];
    unsigned read, count;
    uint64_t fed, shortages, underruns;
};
int hdmiAudioAcr(uint32_t pixel_hz, uint32_t* n, uint32_t* cts);
uint32_t hdmiAudioPixelClock(uint32_t offset, uint32_t divider, uint32_t format,
                            uint32_t ctl0, uint32_t ctl1, uint32_t pdiv);
void hdmiAudioInfoframe(uint32_t packet[9]);
unsigned hdmiAudioStatusBit(unsigned frame, unsigned channel);
uint32_t hdmiAudioSubframe(int16_t sample, unsigned frame, unsigned channel);
void hdmiAudioTone(struct HdmiTone* tone, int16_t pcm[2]);
int hdmiAudioRingPush(struct HdmiRing* ring, uint32_t word);
uint32_t hdmiAudioRingPop(struct HdmiRing* ring);
void hdmiAudioAccountErrors(struct HdmiRing* ring, uint32_t errors);
