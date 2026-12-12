/* MPL-2.0. Mip/filter scenes through the actual wire encoder and software reference. */
#define main legacyMain
#include "enc-test.c"
#undef main
static void mipTriangle(struct enc* e,float span)
{
    enc_clear(e,3,0,0,640,480,0xff000000,1);
    uint32_t* p=enc_vertices(e,0,3);CHECK(p);
    enc_vertex(p,100,100,.5,1,0,0,0xffffffff);
    enc_vertex(p+8,164,100,.5,1,span,0,0xffffffff);
    enc_vertex(p+16,100,164,.5,1,0,span,0xffffffff);
    CHECK(!enc_finish(e));
}
int main(void)
{
    guest=calloc(1,GUEST_BYTES);vram=malloc(RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for (unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    struct enc e;start(&e,640,480);
    const unsigned colors[]={0xffff0000,0xff00ff00,0xff0000ff,0xffffff00,0xffff00ff,0xff00ffff,0xffffffff};
    for(unsigned l=0;l<=6;l++) {
        unsigned w=64>>l;
        for(unsigned i=0;i<w*w;i++) { word(TEX+i*4,colors[l]); }
        CHECK(!enc_tex_create_level(&e,1,l,w,w,TEX));
        CHECK(!enc_tex_update_level(&e,1,l,0,0,w,w,RTG3D_ARGB8,TEX,w*4));
    }
    unsigned s[17]={0};s[0]=3;s[1]=1;s[8]=7;s[10]=1;s[12]=15;s[15]=640;s[16]=480;
    for(unsigned min=0;min<6;min++) for(unsigned mag=0;mag<2;mag++) {
        unsigned mip=min<2?0:(min&1?2:1),linear=min==1||min>=4;
        s[4]=16|mag|(linear<<1)|(mip<<2);enc_state(&e,s);mipTriangle(&e,4);
        CHECK(pixel(&e,110,110)==(min<2?colors[0]:colors[2]));
    }
    s[4]=27;enc_state(&e,s);mipTriangle(&e,5.65685425f);
    unsigned value=pixel(&e,110,110);
    for(unsigned c=0;c<3;c++) { unsigned b=(value>>(c*8))&255;CHECK(b>=127&&b<=128); }
    for(unsigned i=0;i<256;i++) { word(TEX+i*4,0xff00ffff); }
    CHECK(!enc_tex_update_level(&e,1,2,0,0,16,16,RTG3D_ARGB8,TEX,64));mipTriangle(&e,4);
    CHECK(pixel(&e,110,110)==0xff00ffff);
    puts("PASS software mip: six min x two mag filters, LOD2 and trilinear LOD2.5, per-level update through encoder");
    rtg3dReset();free(guest);free(vram);return 0;
}
