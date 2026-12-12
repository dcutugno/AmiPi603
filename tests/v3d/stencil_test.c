/* MPL-2.0. Real parser/worker S8 IO, Mesa packet fixtures. GPU rendering is not emulated. */
#define main legacyMain
#include "guest_test.c"
#undef main
static unsigned fixture;
static void saveStencil(const char* type,const void* p,unsigned bytes)
{
    char path[80];snprintf(path,sizeof(path),"stencil-%u-%s.bin",fixture,type);
    FILE* f=fopen(path,"wb");CHECK(f&&fwrite(p,1,bytes,f)==bytes);fclose(f);
}
static void stencilHook(uint8_t* a)
{
    saveStencil("bcl",a+G_BCL,v3d_guest_io.bcl_bytes);saveStencil("rcl",a+G_RCL,v3d_guest_io.rcl_bytes);
    saveStencil("tile",a+G_TILE,128);saveStencil("record",a+G_RECORD,256);
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++)pages[i]=vram+i*4096;
    unsigned target[]={0,64,64,256,1};CHECK(!raw(1,target,5));
    for(unsigned bits=8;bits<=32;bits*=2) {
        unsigned n=bits/8;for(unsigned i=0;i<6*n;i++)guest[4093+i]=(uint8_t)(i+11);
        for(unsigned i=0;i<6;i++)guest[8000+i]=i%3!=1;
        unsigned clear[]={0,0,0,64,64,8,0xa0,0,255};CHECK(!raw(13,clear,9));
        unsigned put[]={1,5,7,3,2,bits,4093,8000,15};CHECK(!raw(13,put,9));
        unsigned read[]={2,5,7,3,2,32,9000,0,255};CHECK(!raw(13,read,9));
        for(unsigned i=0;i<6;i++)CHECK(enc_be(*(uint32_t*)(guest+9000+4*i))==(0xa0|(guest[8000+i]?(guest[4093+(i+1)*n-1]&15):0)));
        CHECK(v3d_guest_io.arena[G_STENCIL+7*64+4]==0xa0&&v3d_guest_io.arena[G_STENCIL+7*64+8]==0xa0);
        put[1]=63;CHECK((raw(13,put,9)&255)==RTG3D_BAD_VALUE);
        put[1]=5;put[6]=0xfffffffe;CHECK((raw(13,put,9)&255)==RTG3D_BAD_VALUE);
    }
    puts("PASS GPU stencil IO: S8 private rows, 8/16/32 BE input, masks, BE32 readback, range/overflow preflight");
    for(unsigned v=0;v<3;v++)enc_vertex((uint32_t*)(guest+0x4000+v*32),8+(v==1?48:0),8+(v==2?48:0),.5,1,0,0,0xffffffff);
    unsigned s[17]={0};s[0]=1|8|16;s[7]=1;s[8]=7;s[10]=1;s[12]=15;s[15]=s[16]=64;CHECK(!raw(6,s,17));
    unsigned clear[]={3,0,0,64,64,0xff000000,0x3f800000};unsigned draw[]={0,3,0x4000,0,0};job_hook=stencilHook;
    for(fixture=0;fixture<8;fixture++) {
        unsigned st[]={1,fixture,0x6a,0xf3,0x5a,fixture,(fixture+1)%8,(fixture+2)%8};CHECK(!raw(12,st,8));
        CHECK(!raw(2,clear,7));CHECK(!raw(7,draw,5));CHECK(!raw(8,NULL,0));
    }
    puts("PASS GPU stencil render fixtures: all operations/comparisons, S8 load/store and record configuration");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
