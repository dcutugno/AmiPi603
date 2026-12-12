/* MPL-2.0. Actual guest primitive expansion through the encoder and software reference. */
#define main legacyMain
#include "enc-test.c"
#undef main
#include "../../drivers/warp3d/primitive.h"
static void expanded(struct enc* e,struct vx a,struct vx* b,float size)
{
    struct vx out[6];CHECK(primitiveQuad(&a,b,size,out));uint32_t* p=enc_vertices(e,0,6);CHECK(p);
    for(unsigned i=0;i<6;i++) { enc_vertex(p+i*8,out[i].x,out[i].y,out[i].z,out[i].q,out[i].u,out[i].v,out[i].argb); }
}
int main(void)
{
    guest=calloc(1,GUEST_BYTES);vram=malloc(RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    struct enc e;start(&e,640,480);unsigned s[17]={0};s[0]=1;s[8]=7;s[10]=1;s[12]=15;s[15]=640;s[16]=480;enc_state(&e,s);
    const float cases[][7]={{50,50,0,0,1,50,50},{50,50,0,0,8,50,50},{100,100,200,100,1,150,100},{100,100,200,200,3,150,150},{300,80,300,200,6,302,120}};
    for(unsigned c=0;c<5;c++) {
        const float* t=cases[c];struct vx a={t[0],t[1],.5,1,0,0,0xffff0000,0,0,1,1},b={t[2],t[3],.5,1,1,1,0xffff0000,0,0,1,1};
        enc_clear(&e,3,0,0,640,480,0xff000000,1);expanded(&e,a,c<2?0:&b,t[4]);CHECK(!enc_finish(&e));
        CHECK(pixel(&e,t[5],t[6])==0xffff0000);
        CHECK(pixel(&e,t[5]+10,t[6]+10)==(c==3?0xffff0000:0xff000000));
        CHECK(pixel(&e,t[5],t[6]+10)==0xff000000 || c==4);
    }
    struct vx a={10,10,.5,1,0,0,0xffffffff,0,0,1,1},b=a,out[6];
    CHECK(primitiveQuad(&a,&b,1,out));CHECK(!primitiveQuad(&a,&b,0,out));CHECK(!primitiveQuad(&a,&b,65,out));
    CHECK(!primitiveQuad(&a,&b,NAN,out));
    puts("PASS primitive expansion: points 1/8, horizontal/diagonal/vertical wide lines, inside/outside pixels, degenerate/invalid size");
    rtg3dReset();free(guest);free(vram);return 0;
}
