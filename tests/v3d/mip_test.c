/* MPL-2.0. Native-chain migration, upload/update, holes and XML sampler fixtures. */
#define main legacyMain
#include "guest_test.c"
#undef main
static unsigned filter_fixture;
static void mipHook(uint8_t* a)
{
    char name[64];
    if (filter_fixture) { snprintf(name,sizeof(name),"mip-filter-%u-record.bin",filter_fixture); }
    else { snprintf(name,sizeof(name),"mip-record.bin"); }
    FILE* f=fopen(name,"wb");CHECK(f);CHECK(fwrite(a+G_RECORD,1,256,f)==256);fclose(f);
}
static unsigned hole_last;
static void holeHook(uint8_t* a)
{
    CHECK((a[G_RECORD+128+15]&15)==hole_last);
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for (unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    unsigned target[]={0,64,64,256,1};CHECK(!raw(1,target,5));
    struct V3dMip layout[RTG3D_LEVELS];unsigned size=v3dMipLayout(64,64,layout);
    for (unsigned level=0;level<=6;level++) {
        unsigned w=64>>level;
        for (unsigned i=0;i<w*w;i++) { word(TEX+i*4,0xff000000|((level+1)*25<<16)|i); }
        unsigned a[]={1,level,w,w,RTG3D_ARGB8,TEX,w*4};CHECK(!raw(3,a,7));
    }
    // Initial base occupied 4 pages. First mip allocates a separate whole chain, then frees old base.
    unsigned base=4*4096;
    for (unsigned level=0;level<=6;level++) {
        unsigned w=64>>level;
        for (unsigned y=0;y<w;y++) { for(unsigned x=0;x<w;x++) {
            unsigned argb=0xff000000|((level+1)*25<<16)|(y*w+x);
            unsigned rgba=(argb&0xff00ff00)|((argb&255)<<16)|((argb>>16)&255);
            CHECK(le32(v3d_guest_io.arena+G_TEXTURE+base+v3dMipOffset(layout+level,x,y))==rgba);
        } }
    }
    word(TEX,0xffabcdef);unsigned update[]={1,3,1,1,1,1,RTG3D_ARGB8,TEX,4};CHECK(!raw(4,update,9));
    CHECK(le32(v3d_guest_io.arena+G_TEXTURE+base+v3dMipOffset(layout+3,1,1))==0xffefcdab);
    for(unsigned i=0;i<3;i++) { enc_vertex((uint32_t*)(guest+0x4000+i*32),5+(i==1?50:0),5+(i==2?50:0),.5,1,i==1,i==2,0xffffffff); }
    unsigned state[17]={0};state[0]=3;state[1]=1;state[4]=27;state[8]=7;state[10]=1;state[12]=15;state[15]=state[16]=64;
    CHECK(!raw(6,state,17));unsigned dr[]={0,3,0x4000,0,0};CHECK(!raw(7,dr,5));job_hook=mipHook;CHECK(!raw(8,NULL,0));
    CHECK(v3d_guest_io.texture_bytes>=size);
    for (filter_fixture=16;filter_fixture<=27;filter_fixture++) {
        state[4]=filter_fixture;CHECK(!raw(6,state,17));CHECK(!raw(7,dr,5));CHECK(!raw(8,NULL,0));
    }
    unsigned release[]={1};CHECK(!raw(5,release,1));
    unsigned a[]={1,0,64,64,RTG3D_ARGB8,TEX,256};CHECK(!raw(3,a,7));
    CHECK(le32(v3d_guest_io.arena+G_TEXTURE)==0xffefcdab); // All pages freed; first-fit starts at zero again.
    unsigned gap[]={1,2,16,16,RTG3D_ARGB8,TEX,64};CHECK(!raw(3,gap,7));
    job_hook=holeHook;hole_last=0;CHECK(!raw(7,dr,5));CHECK(!raw(8,NULL,0));
    unsigned fill[]={1,1,32,32,RTG3D_ARGB8,TEX,128};CHECK(!raw(3,fill,7));
    hole_last=2;CHECK(!raw(7,dr,5));CHECK(!raw(8,NULL,0));
    puts("PASS mip parser: all levels, base migration preserved, subimage update, whole-chain release/reuse, holes clamp max level");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
