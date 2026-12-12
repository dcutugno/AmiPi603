/* MPL-2.0. Driver residency manager through the real software backend. */
#define main legacyMain
#include "enc-test.c"
#undef main
#include "residency-cases.h"
int main(void)
{
    guest=calloc(1,GUEST_BYTES);vram=malloc(RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    struct enc e;start(&e,64,64);
    pendingEvictionCases(&e,0);pendingEvictionCases(&e,1);residencyCases(&e);
    free(guest);free(vram);return 0;
}
