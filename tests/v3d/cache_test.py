#!/usr/bin/env python3
"""MPL-2.0. Compile the actual worker's isolated cache helper with recorded cache operations.
No register access: the rest of the bare-metal worker cannot execute on the host.
"""
import os
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
source = (root/'firmware/src/raspi/v3d.c').read_text()
start = source.index('static void guestColorCache(')
end = source.index('\nstatic void guestDepthCache(', start)
helper = source[start:end]
wrapper = source[source.index('#if PPC_HDMI_AUDIO\nstatic void audioCache'):source.index('\nstatic void barrier(void)')]
test = r'''
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "v3d_job.h"
struct V3dGuestIo v3d_guest_io;
static unsigned count, operation, expected_operation, yields;
#define AUDIO_YIELD() (++yields)
static uint8_t seen[131072], expected[131072];
static void record(uintptr_t start, uint32_t bytes, unsigned op) {
    assert(op==expected_operation); assert(bytes);
    uintptr_t offset=start-(uintptr_t)v3d_guest_io.arena;
    assert(offset<8*1024*1024 && bytes<=8*1024*1024-offset);
    for (unsigned line=offset/64;line<=(offset+bytes-1)/64;line++) {
        assert(!seen[line]);seen[line]=1;
    }
    count++; operation=op;
}
void arm_flush_cache(uintptr_t a,uint32_t n) { record(a,n,0); }
void arm_dcache_invalidate(uintptr_t a,uint32_t n) { record(a,n,1); }
WRAPPER
HELPER
int main(void) {
    v3d_guest_io.arena=malloc(8*1024*1024);assert(v3d_guest_io.arena);
    const unsigned cases[][6]={
        {640,480,0,0,640,480}, {1024,768,173,91,327,336},
        {1024,768,1023,767,1,1}, {641,479,0,0,641,479},
        {1920,1080,0,0,1920,1080}, {1024,768,0,15,1024,1}
    };
    for (unsigned c=0;c<sizeof(cases)/sizeof(cases[0]);c++) {
        const unsigned* t=cases[c];
        for (unsigned bpp=2;bpp<=4;bpp+=2) {
            v3d_guest_io.color_pitch=((t[0]+63)/64)*64*bpp;
            v3d_guest_io.color_x=t[2];v3d_guest_io.color_y=t[3];
            v3d_guest_io.color_w=t[4];v3d_guest_io.color_h=t[5];v3d_guest_io.color_bpp=bpp;
            memset(expected,0,sizeof(expected));
            // Independent oracle enumerates pixels and their cache lines, not helper spans.
            for (unsigned y=t[3];y<t[3]+t[5];y++) {
                for (unsigned x=t[2];x<t[2]+t[4];x++) {
                    unsigned byte=y*v3d_guest_io.color_pitch+x*bpp;
                    expected[byte/64]=1;
                }
            }
            for (expected_operation=0;expected_operation<=1;expected_operation++) {
                memset(seen,0,sizeof(seen));count=yields=0;
                guestColorCache(expected_operation);
                assert(operation==expected_operation);
                unsigned spans=(!t[2]&&t[4]*bpp==v3d_guest_io.color_pitch)?1:t[5];
                unsigned bytes=t[4]*bpp*(spans==1?t[5]:1);
                assert(count==spans*(PPC_HDMI_AUDIO?(bytes+32767)/32768:1));
                assert(yields==(PPC_HDMI_AUDIO?count:0));
                assert(!memcmp(expected,seen,sizeof(expected)));
            }
        }
    }
    free(v3d_guest_io.arena);
    puts("PASS GPU colour cache: actual worker helper, 12 native/odd/window spans, edge lines, identical cache-line coverage; audio ON chunks <=32KiB with yields, OFF coalesced");
    return 0;
}
'''.replace('HELPER', helper).replace('WRAPPER',wrapper)
with tempfile.TemporaryDirectory(prefix='v3d-cache-') as tmp:
    tmp = pathlib.Path(tmp)
    (tmp/'test.c').write_text(test)
    for feature in (0,1):
        subprocess.run([os.environ.get('CC','cc'), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
            f'-DPPC_HDMI_AUDIO={feature}', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-I'+str(root/'firmware/include'), '-I'+str(root/'firmware/src/raspi'),
            str(tmp/'test.c'), '-o', str(tmp/'test')], check=True)
        subprocess.run([str(tmp/'test')], check=True)
