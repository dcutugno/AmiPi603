/* MPL-2.0. Texture dependency fences and visibility; actual parser, fake GPU worker. */
#define main legacyMain
#include "guest_test.c"
#undef main
static unsigned expected_texel;
static void beforeMutation(uint8_t* a)
{
    CHECK(le32(a+G_TEXTURE)==expected_texel); // Worker must see the old data before UPDATE/RELEASE.
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++)pages[i]=vram+i*4096;
    unsigned target[]={0,64,64,256,1};CHECK(!raw(1,target,5));
    word(TEX,0xffff0000);word(TEX+4,0xffff0000);
    unsigned create[]={1,0,2,1,RTG3D_ARGB8,TEX,8};CHECK(!raw(3,create,7));
    unsigned state[17]={0};state[0]=3;state[1]=1;state[2]=RTG3D_REPLACE;state[8]=7;state[10]=1;state[12]=15;state[15]=state[16]=64;
    CHECK(!raw(6,state,17));
    for(unsigned i=0;i<3;i++)enc_vertex((uint32_t*)(guest+0x4000+i*32),5+(i==1?50:0),5+(i==2?50:0),.5,1,0,0,0xffffffff);
    unsigned draw[]={0,3,0x4000,0,0};CHECK(!raw(7,draw,5));CHECK(jobs==0);
    create[0]=2;CHECK(!raw(3,create,7));CHECK(jobs==0);
    word(TEX,0xff0000ff);
    unsigned update[]={2,0,0,0,2,1,RTG3D_ARGB8,TEX,8};CHECK(!raw(4,update,9));CHECK(jobs==0);
    create[1]=1;create[2]=create[3]=1;create[6]=4;CHECK(!raw(3,create,7));CHECK(jobs==0); // unused chain migration
    unsigned handle=2;CHECK(!raw(5,&handle,1));CHECK(jobs==0);
    CHECK(le32(v3d_guest_io.arena+G_TEXTURE)==0xff0000ff);
    expected_texel=0xff0000ff;job_hook=beforeMutation;
    word(TEX,0xff00ff00);update[0]=1;CHECK(!raw(4,update,9));CHECK(jobs==1);
    expected_texel=0xff00ff00;CHECK(!raw(7,draw,5));CHECK(jobs==1);
    handle=1;CHECK(!raw(5,&handle,1));CHECK(jobs==2);
    job_hook=0;
    // A real visibility fence remains synchronous, regardless of preceding empty/unused operations.
    state[0]=1;CHECK(!raw(6,state,17));CHECK(!raw(7,draw,5));CHECK(jobs==2);
    CHECK(!raw(8,NULL,0));CHECK(jobs==3);CHECK(!raw(8,NULL,0));CHECK(jobs==3);
    rtg3dV3dStats();
    CHECK(strstr(stats_log,"SUBMIT buffers=15 ")); // Counts card round trips, not the three GPU jobs.
    CHECK(strstr(stats_log,"texture_deferred=4 "));
    CHECK(strstr(stats_log,"FORCED fence=1 target=0 texture=2 capacity=0 clear=0 stencil=0"));
    CHECK(strstr(stats_log,"deferred_buffers=3 "));
    // Unit 1 is also a dependency, even if a combiner happens not to use its sampled result.
    create[1]=0;create[2]=2;create[3]=1;create[6]=8;
    for(unsigned t=1;t<=2;t++){create[0]=t;CHECK(!raw(3,create,7));}
    unsigned combine[RTG3D_COMBINE_WORDS];rtg3dCombineDefault(combine);combine[0]=2;
    CHECK(!raw(RTG3D_SET_COMBINE,combine,RTG3D_COMBINE_WORDS));
    state[0]=RTG3D_GOURAUD|RTG3D_TEXTURE|RTG3D_COMBINE|RTG3D_TEXTURE1;state[1]=1;CHECK(!raw(6,state,17));
    for(unsigned i=0;i<3;i++) {
        uint32_t* v=(uint32_t*)(guest+0x4000+i*44);
        enc_vertex(v,5+(i==1?50:0),5+(i==2?50:0),.5,1,0,0,0xffffffff);enc_vertex_dual(v,.5,.5,1);
    }
    CHECK(!raw(RTG3D_DRAW_DUAL,draw,5));CHECK(jobs==3);
    update[0]=2;CHECK(!raw(4,update,9));CHECK(jobs==4);
    puts("PASS submit dependency includes TMU1 and resets after every completed job");
    puts("PASS submit ordering: unused texture create/update/mip migration/release deferred, referenced bytes preserved until fence, FLUSH visible and empty FLUSH no job");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
