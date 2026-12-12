/* MPL-2.0. Independent segment areas, sign rounding and frame-boundary writes. */
#include <assert.h>
#include <stdio.h>
#include "paula_model.h"
static struct PaulaModel m;
static uint8_t ram[16];
static void wr(uint64_t t, unsigned r, unsigned v) { paulaWrite(&m,t,0xdff000+r,v,2); }
int main(void)
{
    int16_t pcm[2];
    // Use a frame length divisible by four to exercise exact half ties.
    paulaInit(&m,ram,sizeof(ram),3600000);
    wr(0,0xa6,500); wr(0,0xa8,1); wr(0,0xaa,0x0100);
    wr(900000,0xa8,0); // level 2 for quarter-frame = +0.5 -> +1
    paulaBoxFrame(&m,pcm); assert(pcm[0] == 1 && !pcm[1]);
    wr(m.time,0xa8,1); wr(m.time,0x9e,0x8001); // mute attachment source
    paulaBoxFrame(&m,pcm); assert(!pcm[0]);
    paulaInit(&m,ram,sizeof(ram),3600000);
    wr(0,0xa6,500); wr(0,0xa8,1); wr(0,0xaa,0xff00);
    wr(900000,0xa8,0); paulaBoxFrame(&m,pcm); assert(pcm[0] == -1);
    // Four different levels in one frame, including a change exactly at its end.
    paulaInit(&m,ram,sizeof(ram),3600000);
    wr(0,0xa6,500); wr(0,0xa8,64); wr(0,0xaa,0x7f00);
    wr(900000,0xa8,32); wr(1800000,0xa8,16); wr(2700000,0xa8,8);
    wr(3600000,0xa8,0); paulaBoxFrame(&m,pcm);
    assert(pcm[0] == 7620 && !pcm[1]); // 127*2*(64+32+16+8)/4
    paulaBoxFrame(&m,pcm); assert(!pcm[0] && !m.area[0]);
    puts("PASS exact box areas: mid-frame VOL/ADK changes, boundary ordering, positive/negative half ties");
    return 0;
}
