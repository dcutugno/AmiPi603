/* MPL-2.0. Actual driver expansion -> wire -> real GPU builder, with XML fixtures. */
#define main legacyMain
#include "guest_test.c"
#undef main
#include "../../drivers/warp3d/primitive.h"
static unsigned fixture;
static void primitiveSave(const char* type,const void* bytes,unsigned n)
{
    char name[80];snprintf(name,sizeof(name),"primitive-%u-%s.bin",fixture,type);
    FILE* f=fopen(name,"wb");CHECK(f);CHECK(fwrite(bytes,1,n,f)==n);fclose(f);
}
static void primitiveHook(uint8_t* a)
{
    CHECK(v3d_guest_io.draws==2&&v3d_guest_io.vertices==6);
    primitiveSave("bcl",a+G_BCL,v3d_guest_io.bcl_bytes);primitiveSave("rcl",a+G_RCL,v3d_guest_io.rcl_bytes);
    primitiveSave("tile",a+G_TILE,64);primitiveSave("record",a+G_RECORD,512);
    primitiveSave("vertices",a+G_VERTEX,240);
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    const float cases[][5]={{20,20,20,20,1},{20,20,20,20,8},{8,20,48,20,1},{8,8,48,48,4}};
    for(fixture=0;fixture<4;fixture++) {
        rtg3dV3dReset();unsigned target[]={0,64,64,256,1};CHECK(!raw(1,target,5));
        unsigned clear[]={3,0,0,64,64,0xff000000,0x3f800000};CHECK(!raw(2,clear,7));
        const float* c=cases[fixture];struct vx a={c[0],c[1],.5,1,0,0,0xffff0000,0,0,1,1},b={c[2],c[3],.5,1,0,0,0xffff0000,0,0,1,1},out[6];
        CHECK(primitiveQuad(&a,fixture<2?0:&b,c[4],out));
        for(unsigned i=0;i<6;i++) { enc_vertex((uint32_t*)(guest+0x4000+i*32),out[i].x,out[i].y,out[i].z,out[i].q,out[i].u,out[i].v,out[i].argb); }
        primitiveSave("input",guest+0x4000,192);
        unsigned dr[]={0,6,0x4000,0,0};CHECK(!raw(7,dr,5));job_hook=primitiveHook;CHECK(!raw(8,NULL,0));
    }
    puts("PASS expanded point/line wire frames: two GPU triangles, bounded jobs, BE vertex input snapshots");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
