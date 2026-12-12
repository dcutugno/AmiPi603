/* MPL-2.0. Fog via the actual encoder/software; constant and interpolated reciprocal-W. */
#define main legacyMain
#include "enc-test.c"
#undef main
int main(void)
{
    guest=calloc(1,GUEST_BYTES);vram=malloc(RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    struct enc e;start(&e,640,480);unsigned s[17]={0};s[0]=1|128;s[8]=7;s[10]=1;s[12]=15;s[15]=640;s[16]=480;
    enc_state(&e,s);
    for(unsigned mode=1;mode<=3;mode++) {
        unsigned f[]={mode,0x3f800000,0,0x3e800000,0xff0000ff};enc_fog(&e,f);
        for(unsigned sample=0;sample<4;sample++) {
            float q=sample==0?1:sample==1?.5f:.25f;
            enc_clear(&e,3,0,0,640,480,0xff000000,1);
            uint32_t* p=enc_vertices(&e,0,3);CHECK(p);
            enc_vertex(p,100,100,.5, sample==3?1:q,0,0,0xffff0000);
            enc_vertex(p+8,240,100,.5,sample==3?.5f:q,0,0,0xffff0000);
            enc_vertex(p+16,100,300,.5,q,0,0,0xffff0000);CHECK(!enc_finish(&e));
            double w=sample==3?1-10.5/140*.5-10.5/200*.75:q;
            double factor=mode==1?w:exp(-pow(.25/w,mode==3?2:1));
            unsigned red=(unsigned)(255*factor+.5),blue=255-red;
            unsigned got=pixel(&e,110,110);CHECK(abs((int)((got>>16)&255)-(int)red)<=1&&abs((int)(got&255)-(int)blue)<=1);
        }
    }
    puts("PASS software fog: linear W, EXP/EXP2 distance, per-fragment interpolated W, encoder replay across FLUSH");
    unsigned factor_fog[]={4,0,0,0,0xff0000ff};enc_fog(&e,factor_fog);
    for (unsigned sample=0;sample<5;sample++) {
        enc_clear(&e,3,0,0,640,480,0xff000000,1);
        uint32_t* p=enc_vertices(&e,0,3);CHECK(p);
        for (unsigned i=0;i<3;i++) {
            enc_vertex(p+i*8,100+(i==1?140:0),100+(i==2?200:0),.5,i==1?.25:1,0,0,0xffff0000);
            union {float f;unsigned u;} f={sample<3?sample*.5f:sample==3?(float)i*.5f:2.f};
            p[i*8+7]=enc_be(f.u);
        }
        CHECK(!enc_finish(&e));
        double f=sample<3?sample*.5:sample==3?10.5/140*.5+10.5/200:1;
        unsigned got=pixel(&e,110,110),red=(unsigned)(f*255+.5);
        CHECK(abs((int)((got>>16)&255)-(int)red)<=1 && abs((int)(got&255)-(int)(255-red))<=1);
    }
    puts("PASS software fog-factor: endpoints, affine interpolation independent of W and screen Z, clamp after interpolation");
    rtg3dReset();free(guest);free(vram);return 0;
}
