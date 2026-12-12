/* MPL-2.0. Independent input/output assertions for the listen-only model. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "paula_model.h"
static uint8_t ram[PAULA_CHIP_BYTES];
static struct PaulaModel m;
static void wr(unsigned reg, unsigned v) { paulaWrite(&m, m.time, 0xdff000 + reg, v, 2); }
static void at(uint64_t cck) { paulaAdvance(&m, cck * PAULA_RATE); }
static void init(void) { memset(ram, 0, sizeof(ram)); paulaInit(&m, ram, sizeof(ram), PAULA_PAL_HZ); }
static void setup(unsigned ch, unsigned length, unsigned period)
{
    wr(0xa0 + ch * 16, 0); wr(0xa2 + ch * 16, 0x100);
    wr(0xa4 + ch * 16, length); wr(0xa6 + ch * 16, period); wr(0xa8 + ch * 16, 64);
}
int main(void)
{
    int16_t pcm[2];
    init(); for (unsigned i = 0; i < 48000; i++) { paulaBoxFrame(&m, pcm); assert(!pcm[0] && !pcm[1]); }
    for (unsigned ch = 0; ch < 4; ch++) {
        init(); setup(ch, 1, 1000); wr(0xaa + 16 * ch, 0x7f80);
        paulaBoxFrame(&m, pcm); unsigned side = ch == 0 || ch == 3 ? 0 : 1;
        assert(pcm[side] == 16256 && pcm[1-side] == 0);
        at(1000); assert(m.channel[ch].sample == -128);
        at(2000); assert(m.channel[ch].state == 0);
    }
    init(); setup(0, 2, 200); ram[0x100] = 0x12; ram[0x101] = 0x80;
    ram[0x102] = 0x34; ram[0x103] = 0x56; wr(0x96, 0x8201);
    at(241); assert(m.channel[0].state == 5); at(468); assert(m.channel[0].sample == 0x12);
    wr(0x96, 0x8201); assert(m.channel[0].resyncs == 1); // redundant set does not restart real DMA
    paulaWrite(&m, 568ull * PAULA_RATE, 0x101, 0x7f, 1); // latched low byte survives RAM edit
    at(668); assert(m.channel[0].sample == -128);
    // LC/LEN remain next-loop latches while the current block finishes.
    wr(0xa2, 0x200); wr(0xa4, 1); ram[0x200] = 0x65;
    at(868); assert(m.channel[0].sample == 0x34 && m.channel[0].pointer == 0x200);
    at(1268); assert(m.channel[0].sample == 0x65);
    wr(0x96, 1); at(1668); assert(!m.channel[0].state);
    wr(0x96, 0x8001); at(2136); assert(m.channel[0].sample == 0x65);
    puts("PASS silence, four channel impulses/stereo, signed big-endian bytes, startup states, DMA off/on, next-loop LC/LEN");
    init(); setup(0, 1, 200); wr(0xaa, 0x7f80); at(100); wr(0xa6, 400); wr(0xa8, 32);
    assert(m.channel[0].deadline == 200 * PAULA_RATE);
    m.frame_time = m.time; m.area[0] = m.area[1] = 0; paulaBoxFrame(&m, pcm); assert(pcm[0] == 8128 && pcm[1] == 0);
    at(200);
    assert(m.channel[0].sample == -128 && m.channel[0].deadline == 600 * PAULA_RATE);
    wr(0x9c, 0x80); wr(0xaa, 0x1234); at(600); assert(m.channel[0].sample == 0x12);
    assert(m.intreq & 0x80); at(1400); assert(!m.channel[0].state);
    wr(0xa6, 1); assert(m.channel[0].period == PAULA_MIN_PERIOD && m.period_clamps == 1);
    wr(0xa6, 0); assert(m.channel[0].period == 65536);
    wr(0xa8, 0x80); assert(m.channel[0].volume == 0); wr(0xa8, 0x7f); assert(m.channel[0].volume == 64);
    wr(0x9e, 0x8011); assert(m.modulation_writes == 1 && m.adkcon == 17);
    wr(0x9e, 0x11); assert(!m.adkcon);
    puts("PASS mid-byte PER/VOL latches, manual DAT/INTREQ handshake, period 0/1 clamp, volume bits, modulation detection");
    init(); setup(0, 0, 124); wr(0x96, 0x8201); at(468 + 248ull * 65535);
    assert(m.channel[0].words == 65536 && m.channel[0].loops == 1);
    assert(m.channel[0].pointer == 0x100 && m.channel[0].remaining == 65536);
    paulaWrite(&m, m.time, 0x100, 0x01234567, 4); assert(ram[0x100] == 1 && ram[0x103] == 0x67);
    paulaWrite(&m, m.time, 0x101, 0xab, 1); assert(ram[0x101] == 0xab);
    m.chip_bytes = 16; at(468 + 248ull * 65536); assert(m.shadow_misses == 1);
    puts("PASS zero LEN=65536 words, long sample >64 KB, shadow writes/lanes and missing RAM accounting");
    init(); setup(0, 2, 428); setup(1, 2, 428);
    wr(0x96, 0x8203); at(100); wr(0x96, 0x8201);
    assert(m.channel[0].resyncs == 1 && m.channel[1].resyncs == 1);
    wr(0x96, 1); wr(0x96, 0x8001);
    assert(m.channel[0].resyncs == 2 && m.channel[1].resyncs == 1);
    wr(0x96, 0x200); wr(0x96, 0x8200);
    assert(m.channel[0].resyncs == 3 && m.channel[1].resyncs == 2);
    wr(0x96, 0x8203); assert(m.resyncs == 5);
    puts("PASS channel and master DMA enable edges; redundant set bits never resync");
    // Five minutes of 50 Hz DMA enable edges, with LC/LEN programming between notes.
    // Check an independent absolute-time period equation after every tick.
    for (unsigned clock = 0; clock < 2; clock++) {
        init(); m.clock_hz = clock ? PAULA_NTSC_HZ : PAULA_PAL_HZ;
        setup(0, 32, 428); wr(0x96, 0x8201);
        uint64_t max_error = 0;
        for (unsigned frame = 0; frame < 300 * PAULA_RATE; frame++) {
            if (!(frame % 960)) { wr(0x96, 1); wr(0xa2, 0x100); wr(0xa4, 32); wr(0x96, 0x8001); }
            paulaBoxFrame(&m, pcm);
            uint64_t anchor = (uint64_t)(frame / 960) * 960 * m.clock_hz;
            uint64_t first = anchor + 468ull * PAULA_RATE;
            if (m.time >= first) {
                uint64_t next = first + ((m.time - first) / (428 * PAULA_RATE) + 1) * (428 * PAULA_RATE);
                uint64_t err = m.channel[0].deadline > next ? m.channel[0].deadline - next : next - m.channel[0].deadline;
                if (err > max_error) { max_error = err; }
                assert(err == 0);
            }
        }
        assert(m.frame_time == 300ull * m.clock_hz * PAULA_RATE && !m.late_events);
        printf("PASS 300 s %s 50 Hz DMA enable-edge resync: 14400000 PCM frames, max deadline drift=%llu time units, resyncs=%llu\n",
               clock ? "NTSC" : "PAL", (unsigned long long)max_error, (unsigned long long)m.resyncs);
    }
    return 0;
}
