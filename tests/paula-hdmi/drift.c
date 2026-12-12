/* MPL-2.0. Five-minute repetition of the actual MOD generator's event stream.
 * Independent absolute-time byte-edge oracle; no waveform/model reuse. */
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "paula_model.h"
struct Event { uint64_t time; uint32_t address, value; unsigned bytes; };
int main(int argc, char** argv)
{
    assert(argc == 3);
    FILE* f = fopen(argv[1], "r"); assert(f);
    struct Event* events = calloc(100000, sizeof(*events)); assert(events);
    unsigned count = 0;
    while (count < 100000 && fscanf(f,"%" SCNu64 " %x %x %u",&events[count].time,&events[count].address,
           &events[count].value,&events[count].bytes) == 4) { count++; }
    fclose(f); assert(count && count < 100000);
    uint8_t* ram = calloc(PAULA_CHIP_BYTES, 1); assert(ram);
    struct PaulaModel m; paulaInit(&m, ram, PAULA_CHIP_BYTES, PAULA_PAL_HZ);
    uint64_t cycle_frames = strtoull(argv[2], NULL, 10), cycle_time = cycle_frames*m.clock_hz;
    uint64_t anchor[4] = {0}, max_error = 0, checks = 0, epoch = 0;
    unsigned index = 0;
    for (unsigned frame = 0; frame < 300*PAULA_RATE; frame++) {
        uint64_t next = m.frame_time + m.clock_hz;
        for (;;) {
            if (index == count) { index = 0; epoch += cycle_time; }
            struct Event* e = &events[index]; uint64_t time = epoch + e->time*PAULA_RATE;
            if (time > next) { break; }
            if (!epoch || e->address >= PAULA_CHIP_BYTES) {
                uint64_t before[4];
                for (unsigned ch=0; ch<4; ch++) { before[ch] = m.channel[ch].resyncs; }
                paulaWrite(&m,time,e->address,e->value,e->bytes);
                for (unsigned ch=0; ch<4; ch++) {
                    if (before[ch] != m.channel[ch].resyncs) { anchor[ch] = time; }
                }
            }
            index++;
        }
        int16_t pcm[2]; paulaFrame(&m,pcm);
        for (unsigned ch=0; ch<4; ch++) {
            struct PaulaChannel* c = &m.channel[ch];
            uint64_t first = anchor[ch] + (468ull+2*ch)*PAULA_RATE;
            if (c->dma && m.time >= first) {
                uint64_t period = (uint64_t)c->period*PAULA_RATE;
                uint64_t expected = first + ((m.time-first)/period+1)*period;
                uint64_t error = c->deadline > expected ? c->deadline-expected : expected-c->deadline;
                if (error > max_error) { max_error = error; }
                assert(error == 0); checks++;
            }
        }
    }
    assert(!m.late_events && !m.shadow_misses && m.frames == 14400000);
    printf("PASS MOD stream 300s: frames=%" PRIu64 " resyncs=%" PRIu64 " checked_edges=%" PRIu64
           " max_deadline_drift=%" PRIu64 " time units, no late events\n",m.frames,m.resyncs,checks,max_error);
    free(events); free(ram); return 0;
}
