/* MPL-2.0. Timestamped write-stream runner, deliberately not a MOD player. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "paula_model.h"
static void trace(void* ctx, uint64_t time, unsigned ch, unsigned event, uint32_t addr, uint16_t data)
{
    fprintf(ctx, "%" PRIu64 ",%u,%u,%06x,%04x\n", time, ch, event, addr, data);
}
int main(int argc, char** argv)
{
    if (argc != 5) { return 2; }
    FILE* events = fopen(argv[1], "r"); FILE* out = fopen(argv[2], "wb"); FILE* log = fopen(argv[3], "w");
    char box_name[4096]; snprintf(box_name,sizeof(box_name),"%s.box",argv[2]);
    FILE* box = fopen(box_name,"wb");
    uint8_t* ram = calloc(PAULA_CHIP_BYTES, 1); struct PaulaModel m;
    if (!events || !out || !log || !box || !ram) { return 3; }
    paulaInit(&m, ram, PAULA_CHIP_BYTES, PAULA_PAL_HZ); m.trace = trace; m.trace_context = log;
    uint64_t t; unsigned a, v, bytes; int more = fscanf(events, "%" SCNu64 " %x %x %u", &t, &a, &v, &bytes) == 4;
    unsigned frames = (unsigned)strtoul(argv[4], NULL, 10);
    for (unsigned i = 0; i < frames; i++) {
        while (more && t * PAULA_RATE <= m.frame_time + m.clock_hz) {
            paulaWrite(&m, t * PAULA_RATE, a, v, bytes);
            more = fscanf(events, "%" SCNu64 " %x %x %u", &t, &a, &v, &bytes) == 4;
        }
        int16_t pcm[2]; paulaBoxFrame(&m, pcm);
        for (unsigned j = 0; j < 2; j++) { fputc(pcm[j] & 255, box); fputc((uint16_t)pcm[j] >> 8, box); }
        paulaFilterFrame(&m.filter, pcm, m.led_filter);
        for (unsigned j = 0; j < 2; j++) { fputc(pcm[j] & 255, out); fputc((uint16_t)pcm[j] >> 8, out); }
    }
    int bad = !!m.late_events || !!m.shadow_misses;
    fclose(events); fclose(box); fclose(out); fclose(log); free(ram); return bad;
}
