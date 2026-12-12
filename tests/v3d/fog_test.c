/* MPL-2.0. Fog protocol snapshot and reciprocal-W without texture perspective. */
#define main legacyMain
#include "guest_test.c"
#undef main
static void fogHook(uint8_t* a)
{
    CHECK(v3d_guest_io.fog_used&&v3d_guest_io.draws==2);
    CHECK(le32(a+G_VERTEX+12)==0x3f000000);
    CHECK(le32(a+G_RECORD+12)==((V3D_GUEST_VA+G_FOG_CODE)|5));
    CHECK(le32(a+G_RECORD+16)==V3D_GUEST_VA+G_FOG_UNIFORM);
    CHECK(le32(a+G_FOG_UNIFORM)==0); // affine UV, while CS/VS keeps q for fog
    CHECK(le32(a+G_FOG_UNIFORM+20)==1);
    CHECK(le32(a+G_FOG_UNIFORM+128+20)==2);
}
static void factorHook(uint8_t* a)
{
    CHECK(v3d_guest_io.factor_used && v3d_guest_io.draws==1);
    CHECK(le32(a+G_FACTOR_VERTEX+12)==0x3f000000);
    CHECK(le32(a+G_FACTOR_VERTEX+52)==0x3e800000);
    const struct { const char* name;unsigned off,size; } files[]={
        {"bcl",G_BCL,v3d_guest_io.bcl_bytes},{"rcl",G_RCL,v3d_guest_io.rcl_bytes},
        {"record",G_RECORD,256},{"tile",G_TILE,128},{"uniform",G_MT_UNIFORM,128},
        {"fs",G_MT_CODE,v3d_guest_io.mt_code_bytes},{"vs",G_MT_VS+1024,1024},
        {"vertex",G_FACTOR_VERTEX,3*56}};
    for(unsigned i=0;i<sizeof(files)/sizeof(files[0]);i++) {
        char path[80];snprintf(path,sizeof(path),"factor-%s.bin",files[i].name);
        FILE* f=fopen(path,"wb");CHECK(f && fwrite(a+files[i].off,1,files[i].size,f)==files[i].size);fclose(f);
    }
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    unsigned target[]={0,64,64,256,1};CHECK(!raw(1,target,5));
    unsigned fog[]={1,0x3f800000,0,0x3e800000,0xff0000ff};CHECK(!raw(9,fog,5));
    unsigned state[17]={0};state[0]=129;state[8]=7;state[10]=1;state[12]=15;state[15]=state[16]=64;CHECK(!raw(6,state,17));
    for(unsigned i=0;i<3;i++) { enc_vertex((uint32_t*)(guest+0x4000+i*32),5+(i==1?50:0),5+(i==2?50:0),.5,.5,0,0,0xffff0000); }
    unsigned dr[]={0,3,0x4000,0,0};CHECK(!raw(7,dr,5));
    fog[0]=5;CHECK((raw(9,fog,5)&255)==RTG3D_BAD_VALUE);
    fog[0]=2;fog[3]=0x7fc00000;CHECK((raw(9,fog,5)&255)==RTG3D_BAD_VALUE);
    fog[3]=0x3e800000;CHECK(!raw(9,fog,5));CHECK(!raw(7,dr,5));job_hook=fogHook;CHECK(!raw(8,NULL,0));
    puts("PASS fog parser: validated parameters, per-draw uniforms, q preserved without perspective, private cache range");
    unsigned clear[]={3,0,0,64,64,0xff000000,0x3f800000};CHECK(!raw(2,clear,7));
    fog[0]=4;CHECK(!raw(9,fog,5));
    for(unsigned i=0;i<3;i++) *(uint32_t*)(guest+0x4000+i*32+28)=enc_be(0x3e800000);
    CHECK(!raw(7,dr,5));job_hook=factorHook;CHECK(!raw(8,NULL,0));
    *(uint32_t*)(guest+0x4000+28)=enc_be(0x7fc00000);CHECK((raw(7,dr,5)&255)==RTG3D_BAD_VALUE);
    puts("PASS GPU fog-factor: reserved wire word, finite bounds, distinct affine varying and cache handoff");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
