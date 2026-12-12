/* MPL-2.0. Integer-only encoder cases; independent semantic packet expectations in guest_check.py. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "v3d_job.h"
#include "rtg3d_protocol.h"
static void save(unsigned n,const char* type,const void* p,unsigned bytes)
{
    char name[100];snprintf(name,sizeof(name),"job-%u-%s.bin",n,type);
    FILE* f=fopen(name,"wb");assert(f);assert(fwrite(p,1,bytes,f)==bytes);assert(!fclose(f));
}
int main(void)
{
    uint8_t* a=calloc(1,V3D_GUEST_BYTES);assert(a);
    for (unsigned i=0;i<24;i++) {
        struct V3dJob j={0};j.width=i&1?641:1920;j.height=i&1?479:1080;
        j.pitch=((j.width+63)&~63u)*(i%3==1?4:2);j.color=0xff000000;j.depth=0x3f800000;j.clear=i%4;j.color_format=i%3;
        uint32_t s[17]={0};s[0]=1|(i%3?2:0)|8|16|64;s[2]=i%2;s[4]=i%2;s[5]=i%2;s[6]=(i/2)%2;
        s[7]=i%8;s[10]=i%11;s[11]=(i+1)%11;s[12]=i%16;s[15]=1920;s[16]=1080;
        v3dJobStart(a,&j);
        if (i!=23) { v3dJobDraw(a,&j,s,(struct V3dJobTexture){0,2,1,0},0,3); }
        v3dJobFinish(a,&j);
        save(i,"bcl",a+G_BCL,j.bcl_bytes);save(i,"rcl",a+G_RCL,j.rcl_bytes);
        save(i,"tile",a+G_TILE,j.tile_bytes);save(i,"record",a+G_RECORD,i==23?0:256);
    }
    for (unsigned i=0;i<40;i++) {
        struct V3dJob j={0};j.width=640;j.height=480;j.pitch=2560;j.color_format=1;j.clear=3;
        j.color=0xff000000;j.depth=0x3f800000;
        unsigned kind=i/8;uint32_t s[17]={0};s[0]=1|8|16|32|(kind?2:0);
        s[2]=kind==2?0:kind==1?1:kind?kind-1:0;s[3]=0x805020c0;
        s[7]=1;s[8]=i%8;s[9]=(i*7)%256;s[10]=1;s[12]=15;s[15]=640;s[16]=480;
        v3dJobStart(a,&j);v3dJobDraw(a,&j,s,(struct V3dJobTexture){0,2,1,0},0,3);v3dJobFinish(a,&j);
        save(24+i,"bcl",a+G_BCL,j.bcl_bytes);save(24+i,"rcl",a+G_RCL,j.rcl_bytes);
        save(24+i,"tile",a+G_TILE,j.tile_bytes);save(24+i,"record",a+G_RECORD,256);
    }
    save(64,"programs",a+G_CODE,G_CODE_BYTES);
    for(unsigned c=0;c<30;c++) {
        unsigned kind=c/6, mode=c%3+1, alpha=(c/3)%2;
        struct V3dJob j={0};j.width=640;j.height=480;j.pitch=2560;j.color_format=1;j.clear=3;
        j.color=0xff000000;j.depth=0x3f800000;j.fog[0]=mode;j.fog[1]=0x3f800000;j.fog[3]=0x3e800000;j.fog[4]=0xff204060;
        uint32_t s[17]={0};s[0]=1|8|16|128|(kind?2:0)|(alpha?32:0);s[2]=kind==2?0:kind==1?1:kind?kind-1:0;
        s[3]=0x805020c0;s[7]=1;s[8]=4;s[9]=128;s[10]=1;s[12]=15;s[15]=640;s[16]=480;
        v3dJobStart(a,&j);v3dJobDraw(a,&j,s,(struct V3dJobTexture){0,2,1,0},0,3);v3dJobFinish(a,&j);
        save(65+c,"bcl",a+G_BCL,j.bcl_bytes);save(65+c,"rcl",a+G_RCL,j.rcl_bytes);
        save(65+c,"tile",a+G_TILE,j.tile_bytes);save(65+c,"record",a+G_RECORD,256);
        save(65+c,"uniform",a+G_FOG_UNIFORM,128);
    }
    save(95,"programs",a+G_FOG_CODE,G_FOG_CODE_BYTES);
    free(a);puts("PASS GPU job capacity and 24 packet oracle fixtures");return 0;
}
