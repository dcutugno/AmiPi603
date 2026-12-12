/* MPL-2.0. Actual protocol parser and linked-QPU/XML fixtures for two texture units. */
#define main legacyMain
#include "guest_test.c"
#undef main
static unsigned fixture;
static void saveMt(const char* type,const void* p,unsigned bytes)
{
    char path[80];snprintf(path,sizeof(path),"mt-%u-%s.bin",fixture,type);
    FILE* f=fopen(path,"wb");CHECK(f&&fwrite(p,1,bytes,f)==bytes);fclose(f);
}
static void combineHook(uint8_t* a)
{
    CHECK(v3d_guest_io.mt_used&&v3d_guest_io.draws==1&&v3d_guest_io.mt_code_bytes<=4096);
    saveMt("bcl",a+G_BCL,v3d_guest_io.bcl_bytes);saveMt("rcl",a+G_RCL,v3d_guest_io.rcl_bytes);
    saveMt("record",a+G_RECORD,256);saveMt("uniform",a+G_MT_UNIFORM,128);
    saveMt("code",a+G_MT_CODE,v3d_guest_io.mt_code_bytes);saveMt("vs",a+G_MT_VS,1024);
    saveMt("vertices",a+G_MT_VERTEX,3*52);
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    unsigned target[]={0,64,64,256,1};CHECK(!raw(1,target,5));
    word(TEX,0xff804020);word(TEX+4,0xff4080c0);
    for(unsigned t=1;t<=2;t++) { unsigned tex[]={t,0,2,1,RTG3D_ARGB8,TEX,8};CHECK(!raw(3,tex,7)); }
    for(unsigned v=0;v<3;v++) {
        enc_vertex((uint32_t*)(guest+0x4000+v*44),8+(v==1?48:0),8+(v==2?48:0),.5,.5,.25,.75,0xffffffff);
        enc_vertex_dual((uint32_t*)(guest+0x4000+v*44),.625,.125,.25);
    }
    unsigned s[17]={0};s[0]=1|2|4|256|512;s[1]=1;s[8]=7;s[10]=1;s[12]=15;s[15]=s[16]=64;
    CHECK(!raw(6,s,17));unsigned c[26];rtg3dCombineDefault(c);c[0]=2;
    unsigned clear[]={3,0,0,64,64,0xff000000,0x3f800000};unsigned draw[]={0,3,0x4000,0,0};
    job_hook=combineHook;
    for(fixture=0;fixture<12;fixture++) {
        c[15]=fixture;c[16]=fixture<10?fixture:9;c[17]=16;c[18]=3;c[19]=4;
        c[20]=24;c[21]=11;c[22]=12;c[23]=2;c[24]=4;c[25]=0x80604020;
        CHECK(!raw(10,c,26));CHECK(!raw(2,clear,7));CHECK(!raw(11,draw,5));CHECK(!raw(8,NULL,0));
    }
    c[2]=2;CHECK((raw(10,c,26)&255)==RTG3D_BAD_VALUE);c[2]=0;
    c[17]=31;CHECK((raw(10,c,26)&255)==RTG3D_BAD_VALUE);
    CHECK((raw(7,draw,5)&255)==RTG3D_BAD_VALUE);
    word(0x4000+40,0x7fc00000);CHECK((raw(11,draw,5)&255)==RTG3D_BAD_VALUE);
    puts("PASS GPU two-TMU protocol: bounded 44-byte vertices, combiner validation, per-job linked programs and independent coordinate stream");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
