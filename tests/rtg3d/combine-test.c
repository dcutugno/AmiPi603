/* MPL-2.0. Two independent texture arrays through the real wire encoder/software backend. */
#define main legacyMain
#include "enc-test.c"
#undef main
#include "rtg3d_combine.h"
int main(void)
{
    guest=calloc(1,GUEST_BYTES);vram=malloc(RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    struct enc e;start(&e,640,480);
    unsigned colors[2]={0xff804020,0xff4080c0};
    for(unsigned t=0;t<2;t++) {
        word(TEX,colors[t]);CHECK(!enc_tex_create(&e,t+1,1,1,TEX));
        CHECK(!enc_tex_update(&e,t+1,0,0,1,1,RTG3D_ARGB8,TEX,4));
    }
    unsigned c[26];rtg3dCombineDefault(c);c[0]=2;c[15]=c[16]=4;
    unsigned s[17]={0};s[0]=1|2|4|256|512;s[1]=1;s[8]=7;s[10]=1;s[12]=15;s[15]=640;s[16]=480;
    enc_state(&e,s);
    for(unsigned op=1;op<=9;op++) {
        c[15]=op;c[16]=4;c[17]=0;c[18]=3;c[19]=4;c[25]=0xff808080;enc_combine(&e,c);
        enc_clear(&e,3,0,0,640,480,0xff000000,1);
        uint32_t* p=enc_vertices(&e,0,3);CHECK(p);
        for(unsigned v=0;v<3;v++) {
            enc_vertex(p+11*v,100+(v==1?100:0),100+(v==2?100:0),.5,.5,0,0,0xffffffff);
            enc_vertex_dual(p+11*v,v==1?1:0,v==2?1:0,v==1?.25:1);
        }
        CHECK(!enc_finish(&e));unsigned got=pixel(&e,110,110);
        for(unsigned k=0;k<3;k++) {
            unsigned shift=16-8*k;double a=((colors[0]>>shift)&255)/255.,b=((colors[1]>>shift)&255)/255.,f=128/255.;
            double values[]={0,a,b,f,a*b,a+b,a-b,a+b-.5,f*a+(1-f)*b,a*b+f};
            double value=values[op];if(value<0)value=0;if(value>1)value=1;
            CHECK(abs((int)((got>>shift)&255)-(int)(value*255+.5))<=1);
        }
    }
    puts("PASS software two-TMU: variable vertex stride, independent q1, nine combiners and snapshot replay through FLUSH");
    rtg3dReset();free(guest);free(vram);return 0;
}
