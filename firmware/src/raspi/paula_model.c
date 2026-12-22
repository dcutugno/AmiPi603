/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "config.h"
#if PI5_PAULA || PPC_PAULA_HDMI || defined(PAULA_HOST_TEST)
#include "paula_model.h"

static uint32_t lengthWords(const struct PaulaChannel* c)
{
    return c->length ? c->length : 65536u;
}

static void trace(struct PaulaModel* m, unsigned ch, unsigned event, uint32_t addr, uint16_t value)
{
    if (m->trace) { m->trace(m->trace_context, m->time, ch, event, addr, value); }
}

static void output(struct PaulaModel* m, unsigned ch, unsigned low)
{
    struct PaulaChannel* c = &m->channel[ch];
    unsigned byte = (c->word >> (low ? 0 : 8)) & 255;
    c->sample = byte < 128 ? (int)byte : (int)byte - 256;
    c->low = low;
    c->state = low ? 3 : 2;
    c->transitions++;
    c->deadline = m->time + (uint64_t)c->period * PAULA_RATE;
    trace(m, ch, 1, c->pointer, (uint16_t)c->sample);
}

static void fetch(struct PaulaModel* m, unsigned ch)
{
    struct PaulaChannel* c = &m->channel[ch];
    uint32_t address = c->pointer & (PAULA_CHIP_BYTES - 2);
    if (address + 1 < m->chip_bytes) {
        c->word = ((uint16_t)m->chip[address] << 8) | m->chip[address + 1];
    } else {
        c->word = 0;
        m->shadow_misses++;
    }
    trace(m, ch, 0, address, c->word);
    c->words++;
    c->pointer = (address + 2) & (PAULA_CHIP_BYTES - 1);
    if (--c->remaining == 0) {
        c->pointer = c->location;
        c->remaining = lengthWords(c);
        c->loops++;
        m->intreq |= 0x80u << ch;
    }
}

static void restart(struct PaulaModel* m, unsigned ch)
{
    struct PaulaChannel* c = &m->channel[ch];
    c->pointer = c->location;
    c->remaining = lengthWords(c);
    c->state = 1;
    c->sample = 0;
    // Approximate PAL/NTSC audio DMA line slots. Phase is relative to enable,
    // not the physical beam. The initial fetch is discarded; the next loads LC.
    c->deadline = m->time + (uint64_t)(227 + 14 + ch * 2) * PAULA_RATE;
    c->resyncs++;
    m->resyncs++;
}

void paulaInit(struct PaulaModel* m, uint8_t* chip, uint32_t bytes, uint32_t clock_hz)
{
    *m = (struct PaulaModel){0};
    m->chip = chip;
    m->chip_bytes = bytes;
    m->clock_hz = clock_hz;
    m->output_mask = 15;
    for (unsigned ch = 0; ch < 4; ch++) {
        m->channel[ch].period = 65536;
        m->channel[ch].deadline = UINT64_MAX;
    }
}

// Integrate each constant segment BEFORE any sample, volume, DMA or mask change.
// Normal callers render each frame in order; one frame's area fits in 38 bits.
static void accumulate(struct PaulaModel* m, uint64_t end)
{
    if (m->discard_output) { m->time=end; return; }
    int mix[2] = {0, 0};
    for (unsigned ch = 0; ch < 4; ch++) {
        if ((m->output_mask & (1u << ch)) && !((m->adkcon | (m->adkcon >> 4)) & (1u << ch))) {
            mix[ch == 0 || ch == 3 ? 0 : 1] += m->channel[ch].sample * (int)m->channel[ch].volume * 2;
        }
    }
    int64_t duration = (int64_t)(end - m->time);
    m->area[0] += mix[0] * duration;
    m->area[1] += mix[1] * duration;
    m->time = end;
}

void paulaAdvance(struct PaulaModel* m, uint64_t time)
{
    if (time < m->time) { m->late_events++; return; }
    for (;;) {
        uint64_t next = UINT64_MAX;
        unsigned ch = 0;
        for (unsigned i = 0; i < 4; i++) {
            if (m->channel[i].deadline < next) { next = m->channel[i].deadline; ch = i; }
        }
        if (next > time || next == UINT64_MAX) { break; }
        accumulate(m, next);
        struct PaulaChannel* c = &m->channel[ch];
        if (c->state == 1) {
            trace(m, ch, 2, c->pointer, 0);
            c->state = 5;
            m->intreq |= 0x80u << ch;
            c->deadline += 227u * PAULA_RATE;
        } else if (c->state == 5) {
            fetch(m, ch);
            output(m, ch, 0);
        } else if (c->state == 2) {
            output(m, ch, 1);
        } else if (c->dma) {
            fetch(m, ch);
            output(m, ch, 0);
        } else if (m->intreq & (0x80u << ch)) {
            c->state = 0;
            c->sample = 0;
            c->deadline = UINT64_MAX;
        } else {
            c->word = c->data;
            m->intreq |= 0x80u << ch;
            output(m, ch, 0);
        }
    }
    accumulate(m, time);
}

static uint16_t setClear(uint16_t old, uint16_t value)
{
    return value & 0x8000 ? old | (value & 0x7fff) : old & ~value;
}

static void registerWrite(struct PaulaModel* m, unsigned reg, uint16_t value)
{
    if (reg == 0x96) {
        m->dmacon = setClear(m->dmacon, value);
        for (unsigned ch = 0; ch < 4; ch++) {
            struct PaulaChannel* c = &m->channel[ch];
            unsigned on = !!((m->dmacon & 0x200) && (m->dmacon & (1u << ch)));
            // Only a rising edge of channel-enable AND master DMAEN starts DMA.
            if (on && !c->dma) {
                restart(m, ch);
            } else if (!on && (c->state == 1 || c->state == 5)) {
                c->state = 0;
                c->deadline = UINT64_MAX;
            }
            c->dma = on;
        }
    } else if (reg == 0x9a) {
        m->intena = setClear(m->intena, value);
    } else if (reg == 0x9c) {
        m->intreq = setClear(m->intreq, value);
    } else if (reg == 0x9e) {
        m->adkcon = setClear(m->adkcon, value);
        if (m->adkcon & 255) { m->modulation_writes++; }
    } else if (reg >= 0xa0 && reg < 0xe0) {
        unsigned ch = (reg - 0xa0) / 16;
        struct PaulaChannel* c = &m->channel[ch];
        switch (reg & 15) {
            case 0: c->location = (c->location & 0xffff) | ((uint32_t)(value & 31) << 16); break;
            case 2: c->location = (c->location & 0x1f0000) | (value & 0xfffe); break;
            case 4: c->length = value; break;
            case 6:
                c->period = value ? value : 65536u;
                if (c->period < PAULA_MIN_PERIOD) { c->period = PAULA_MIN_PERIOD; m->period_clamps++; }
                break;
            case 8: c->volume = value & 64 ? 64 : value & 63; break;
            case 10:
                c->data = value;
                if (!c->dma && !c->state && !(m->intreq & (0x80u << ch))) {
                    c->word = value;
                    m->intreq |= 0x80u << ch;
                    output(m, ch, 0);
                }
                break;
            default: break;
        }
    }
}

void paulaWrite(struct PaulaModel* m, uint64_t time, uint32_t address, uint32_t value, unsigned bytes)
{
    paulaAdvance(m, time);
    m->writes++;
    address &= 0xffffff;
    if (bytes != 1 && bytes != 2 && bytes != 4) { m->shadow_misses++; return; }
    if (address == 0xbfe001 && bytes == 1) {
        m->led_filter = !(value & 2);
    } else if (address < PAULA_CHIP_BYTES) {
        for (unsigned i = 0; i < bytes; i++) {
            if (address + i < m->chip_bytes) { m->chip[address + i] = value >> (8 * (bytes - i - 1)); }
            else { m->shadow_misses++; }
        }
    } else if ((address & 0xfff000) == 0xdff000) {
        // Custom byte writes replicate the byte on both lanes on the Amiga bus.
        if (bytes == 1) { registerWrite(m, address & 0x1fe, (value & 255) * 0x101); }
        else {
            for (unsigned i = 0; i < bytes; i += 2) {
                registerWrite(m, (address + i) & 0x1fe, value >> (8 * (bytes - i - 2)));
            }
        }
    }
}

void paulaBoxFrame(struct PaulaModel* m, int16_t pcm[2])
{
    m->frame_time += m->clock_hz;
    paulaAdvance(m, m->frame_time);
    for (unsigned side = 0; side < 2; side++) {
        // Round to nearest integer PCM value; exact half cases go away from zero.
        int64_t area = m->area[side];
        int64_t half = m->clock_hz / 2;
        pcm[side] = (int16_t)((area + (area < 0 ? -half : half)) / m->clock_hz);
        m->area[side] = 0;
    }
    m->frames++;
}
void paulaFrame(struct PaulaModel* m, int16_t pcm[2])
{
    paulaBoxFrame(m, pcm);
    paulaFilterFrame(&m->filter, pcm, m->led_filter);
}
#endif
