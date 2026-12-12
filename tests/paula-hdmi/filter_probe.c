/* MPL-2.0. Actual fixed-point firmware filters driven by analytical host tones. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "paula_filter.h"
int main(int argc, char** argv)
{
    if (argc == 1) {
        struct PaulaFilter f = {0}; int16_t pcm[2];
        for (unsigned i=0; i<10000; i++) {
            pcm[0]=10000; pcm[1]=0; paulaFilterFrame(&f,pcm,0);
        }
        for (unsigned i=0; i<10000; i++) {
            pcm[0]=10000; pcm[1]=0; paulaFilterFrame(&f,pcm,i&1);
            assert(abs(pcm[0]-10000)<=1 && !pcm[1]);
        }
        uint32_t random=1;
        for (unsigned i=0; i<100000; i++) {
            random=random*1664525u+1013904223u;
            pcm[0]=(int16_t)(random>>16); pcm[1]=-pcm[0];
            paulaFilterFrame(&f,pcm,i&1);
        }
        for (unsigned i=0; i<48000; i++) {
            pcm[0]=pcm[1]=0; paulaFilterFrame(&f,pcm,1);
        }
        assert(!pcm[0] && !pcm[1]);
        f=(struct PaulaFilter){0};
        for (unsigned i=0; i<100; i++) {
            pcm[0]=pcm[1]=32767; paulaFilterFrame(&f,pcm,1);
        }
        assert(f.clips>0);
        puts("PASS integer filters: silence/DC, warm LED switching, stereo isolation, full-scale stress, clipping counter, decay to zero");
        return 0;
    }
    assert(argc==4);
    unsigned hz=(unsigned)strtoul(argv[1],0,10), led=(unsigned)strtoul(argv[2],0,10);
    FILE* out=fopen(argv[3],"wb"); assert(out); struct PaulaFilter f={0};
    for (unsigned i=0; i<48000+4096; i++) {
        int16_t pcm[2]={(int16_t)lround(12000*sin(6.283185307179586*hz*i/48000)),0};
        paulaFilterFrame(&f,pcm,led); assert(!pcm[1]);
        if (i>=4096) { fputc(pcm[0]&255,out); fputc((uint16_t)pcm[0]>>8,out); }
    }
    assert(!f.clips); fclose(out); return 0;
}
