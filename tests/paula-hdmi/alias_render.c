/* MPL-2.0. Actual model box PCM alongside its old instantaneous output. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "paula_model.h"
int main(int argc, char** argv)
{
    assert(argc == 6);
    unsigned per = (unsigned)strtoul(argv[1],0,10), square = (unsigned)strtoul(argv[2],0,10);
    unsigned frames = (unsigned)strtoul(argv[3],0,10);
    FILE* out = fopen(argv[4],"wb"); assert(out);
    uint8_t ram[16]; struct PaulaModel m;
    for (unsigned i=0; i<16; i++) {
        int sample = square ? (i<8 ? 100 : -100) : (int)lround(100*sin(6.283185307179586*i/16));
        ram[i] = (uint8_t)sample;
    }
    paulaInit(&m,ram,sizeof(ram),(uint32_t)strtoul(argv[5],0,10));
    paulaWrite(&m,0,0xdff0a4,8,2); paulaWrite(&m,0,0xdff0a6,per,2);
    paulaWrite(&m,0,0xdff0a8,64,2); paulaWrite(&m,0,0xdff096,0x8201,2);
    assert(m.channel[0].period == per); // 113 must not silently become 124.
    for (unsigned i=0; i<frames+4096; i++) {
        int16_t pcm[2]; paulaBoxFrame(&m,pcm);
        int16_t point = (int16_t)(m.channel[0].sample*128);
        if (i>=4096) {
            fputc(point&255,out); fputc((uint16_t)point>>8,out);
            fputc(pcm[0]&255,out); fputc((uint16_t)pcm[0]>>8,out);
        }
    }
    fclose(out); return 0;
}
