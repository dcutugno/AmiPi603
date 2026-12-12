/* MPL-2.0. Driver residency manager through the real GPU pool/list builder, fake register service. */
#define main legacyMain
#include "guest_test.c"
#undef main
#define RESIDENCY_GPU
#include "../rtg3d/residency-cases.h"
static unsigned checked_jobs;
static void checkTexture(uint8_t* arena)
{
    unsigned texture_record = le32(arena+G_RECORD+128)-V3D_GUEST_VA;
    CHECK(texture_record>=G_TEXTURE && texture_record<G_TEXTURE+RTG3D_TEXTURE_BYTES);
    const unsigned samples[]={0xff0000ff,0xffff0000,0xff0000ff,0xffff0000,0xff0000ff,0xff0000ff};
    CHECK(checked_jobs<sizeof(samples)/sizeof(samples[0]));
    CHECK(le32(arena+texture_record)==samples[checked_jobs++]); /* RGBA red/blue at job execution */
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    struct enc e;enc_init(&e,guest+ARENA,ARENA,submit);enc_target(&e,1,0,64,64,256,RTG3D_BGRA8);
    job_hook=checkTexture;
    pendingEvictionCases(&e,0);pendingEvictionCases(&e,1);residencyCases(&e);CHECK(checked_jobs==6);
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
