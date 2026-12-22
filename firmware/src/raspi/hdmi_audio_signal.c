/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
// Independent arithmetic and wire-format implementation; hardware facts are
// listed in Drivers/PaulaHDMI/STAGE-B.md. No GPL implementation is incorporated.
#include "config.h"
#if PI5_PCM || (PPC_BOARD && PPC_HDMI_AUDIO) || defined(HDMI_AUDIO_HOST_TEST)
#include "hdmi_audio_signal.h"

int hdmiAudioAcr(uint32_t pixel_hz, uint32_t* n, uint32_t* cts)
{
    if (!n || !cts || pixel_hz < 20000000 || pixel_hz > 300000000) { return 0; }
    // HDMI 48 kHz: fs = fTMDS * N / (128 * CTS). The 25.175 MHz
    // table entry uses 6864/28125; other integer-kHz clocks use N=6144.
    *n = pixel_hz == 25175000 ? 6864 : 6144;
    *cts = ((uint64_t)pixel_hz * *n + 3072000) / 6144000;
    return *cts > 0 && *cts < (1u << 20);
}

uint32_t hdmiAudioPixelClock(uint32_t offset, uint32_t divider, uint32_t format,
                            uint32_t ctl0, uint32_t ctl1, uint32_t pdiv)
{
    // Invert the VC5 RM/PHY frequency relation. Accept only the documented
    // fixed-offset, doubled 54 MHz reference configuration. Other firmware
    // configurations require hardware investigation, never a guessed clock.
    unsigned div = (divider >> 8) & 255;
    if (!(offset & 0x80000000u) || !div || ((format >> 24) & 3) != 2 ||
        (ctl0 & 0x180) || !(ctl0 & 0x20) || !(ctl1 & 0x2000) || (pdiv & 15) != 1) { return 0; }
    uint64_t den = (UINT64_C(1) << 21) * 10 * div;
    uint64_t rate = ((uint64_t)(offset & 0x7fffffffu) * 54000000 + den / 2) / den;
    return rate >= 20000000 && rate <= 300000000 ? (uint32_t)rate : 0;
}

void hdmiAudioInfoframe(uint32_t packet[9])
{
    // Header occupies three bytes. Each subsequent pair of RAM words holds
    // seven payload bytes (4 + 3). PCM, two channels, 48 kHz, 16 bits, FL/FR.
    uint8_t bytes[14] = {0x84, 1, 10, 0, 0x11, 0x0d, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned sum = 0;
    for (unsigned i = 0; i < 14; i++) { sum += bytes[i]; }
    bytes[3] = (uint8_t)(0u - sum);
    for (unsigned i = 0; i < 9; i++) { packet[i] = 0; }
    packet[0] = bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16);
    for (unsigned i = 0; i < 11; i++) {
        unsigned word = 1 + (i / 7) * 2 + (i % 7 >= 4);
        unsigned shift = (i % 7 >= 4 ? i % 7 - 4 : i % 7) * 8;
        packet[word] |= (uint32_t)bytes[3 + i] << shift;
    }
}

unsigned hdmiAudioStatusBit(unsigned frame, unsigned channel)
{
    // IEC60958 consumer PCM, copyright not asserted, general category,
    // channel 1/2, 48 kHz, original 48 kHz, maximum 20 / actual 16 bits.
    uint8_t status[5] = {4, 0, (uint8_t)((channel + 1) << 4), 2, 0xd2};
    return frame < 40 ? (status[frame / 8] >> (frame % 8)) & 1 : 0;
}

uint32_t hdmiAudioSubframe(int16_t sample, unsigned frame, unsigned channel)
{
    uint32_t word = ((uint32_t)(uint16_t)sample << 12) |
                    (hdmiAudioStatusBit(frame % 192, channel) << 30);
    // Even parity over bits 4..31; low nibble is a MAI block marker,
    // not the physical SPDIF preamble. B marker 8 matches packet config.
    unsigned parity = 0;
    for (unsigned bit = 4; bit < 31; bit++) { parity ^= (word >> bit) & 1; }
    return word | (parity << 31) | (frame % 192 == 0 ? 8u : 0u);
}

static const int16_t sine[256] = {
    0, 202, 404, 605, 807, 1008, 1208, 1407, 1606, 1803, 2000, 2195, 2389, 2582, 2773, 2962,
    3150, 3335, 3519, 3701, 3880, 4057, 4231, 4403, 4573, 4739, 4903, 5064, 5221, 5376, 5527, 5675,
    5820, 5961, 6099, 6232, 6362, 6489, 6611, 6729, 6844, 6954, 7060, 7161, 7259, 7352, 7440, 7525,
    7604, 7679, 7750, 7815, 7876, 7933, 7984, 8031, 8073, 8110, 8142, 8169, 8191, 8208, 8221, 8228,
    8231, 8228, 8221, 8208, 8191, 8169, 8142, 8110, 8073, 8031, 7984, 7933, 7876, 7815, 7750, 7679,
    7604, 7525, 7440, 7352, 7259, 7161, 7060, 6954, 6844, 6729, 6611, 6489, 6362, 6232, 6099, 5961,
    5820, 5675, 5527, 5376, 5221, 5064, 4903, 4739, 4573, 4403, 4231, 4057, 3880, 3701, 3519, 3335,
    3150, 2962, 2773, 2582, 2389, 2195, 2000, 1803, 1606, 1407, 1208, 1008, 807, 605, 404, 202,
    0, -202, -404, -605, -807, -1008, -1208, -1407, -1606, -1803, -2000, -2195, -2389, -2582, -2773, -2962,
    -3150, -3335, -3519, -3701, -3880, -4057, -4231, -4403, -4573, -4739, -4903, -5064, -5221, -5376, -5527, -5675,
    -5820, -5961, -6099, -6232, -6362, -6489, -6611, -6729, -6844, -6954, -7060, -7161, -7259, -7352, -7440, -7525,
    -7604, -7679, -7750, -7815, -7876, -7933, -7984, -8031, -8073, -8110, -8142, -8169, -8191, -8208, -8221, -8228,
    -8231, -8228, -8221, -8208, -8191, -8169, -8142, -8110, -8073, -8031, -7984, -7933, -7876, -7815, -7750, -7679,
    -7604, -7525, -7440, -7352, -7259, -7161, -7060, -6954, -6844, -6729, -6611, -6489, -6362, -6232, -6099, -5961,
    -5820, -5675, -5527, -5376, -5221, -5064, -4903, -4739, -4573, -4403, -4231, -4057, -3880, -3701, -3519, -3335,
    -3150, -2962, -2773, -2582, -2389, -2195, -2000, -1803, -1606, -1407, -1208, -1008, -807, -605, -404, -202
};

void hdmiAudioTone(struct HdmiTone* tone, int16_t pcm[2])
{
    unsigned channel = tone->frame / HDMI_AUDIO_RATE;
    pcm[0] = pcm[1] = 0;
    pcm[channel] = sine[(tone->phase * 256) / HDMI_AUDIO_RATE];
    tone->phase = (tone->phase + (channel ? 660 : 440)) % HDMI_AUDIO_RATE;
    if (++tone->frame == 2 * HDMI_AUDIO_RATE) { tone->frame = 0; }
}

int hdmiAudioRingPush(struct HdmiRing* ring, uint32_t word)
{
    if (ring->count == HDMI_AUDIO_RING_WORDS) { return 0; }
    ring->words[(ring->read + ring->count++) % HDMI_AUDIO_RING_WORDS] = word;
    return 1;
}

uint32_t hdmiAudioRingPop(struct HdmiRing* ring)
{
    uint32_t word;
    if (!ring->count) {
        ring->shortages++;
        word = hdmiAudioSubframe(0, (ring->fed / 2) % 192, ring->fed & 1);
    } else {
        word = ring->words[ring->read];
        ring->read = (ring->read + 1) % HDMI_AUDIO_RING_WORDS;
        ring->count--;
    }
    ring->fed++;
    return word;
}

void hdmiAudioAccountErrors(struct HdmiRing* ring, uint32_t errors)
{
    // One observed batch of sticky underrun/late flags, acknowledged by the
    // caller with W1C after every observation. Multiple lost samples may merge.
    if (errors & 0x8004) { ring->underruns++; }
}
#endif
