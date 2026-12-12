/* MPL-2.0. The new w3dtest alpha/environment scenes through the real driver encoder and software reference. */
#define main legacyMain
#include "enc-test.c"
#undef main
static void fixedTriangle(struct enc* e,unsigned x,float z,unsigned color)
{
    uint32_t* p=enc_vertices(e,RTG3D_TRIANGLES,3);CHECK(p);
    enc_vertex(p,x,100,z,1,.5f,.5f,color);
    enc_vertex(p+8,x+140,100,z,1,.5f,.5f,color);
    enc_vertex(p+16,x,300,z,1,.5f,.5f,color);
}
int main(void)
{
    guest=calloc(1,GUEST_BYTES);vram=malloc(RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for (unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    struct enc e;start(&e,640,480);unsigned s[17];memcpy(s,e.state,sizeof(s));
    s[7]=RTG3D_LESS;s[9]=128;
    for (unsigned func=0;func<8;func++) {
        enc_clear(&e,3,0,0,640,480,0xff000000,1);
        s[0]=1|8|16|32;s[8]=func;enc_state(&e,s);
        for (unsigned i=0;i<3;i++) { fixedTriangle(&e,50+i*180,.25f,((64+i*64)<<24)|0xff0000); }
        if (func&1) { CHECK(!enc_finish(&e)); }
        s[0]=1|8|16;enc_state(&e,s);
        for (unsigned i=0;i<3;i++) { fixedTriangle(&e,50+i*180,.75f,0xff0000ff); }
        CHECK(!enc_finish(&e));
        for (unsigned i=0;i<3;i++) {
            int accepted=(func>>i)&1; // less/equal/greater truth table, independent of rasterizer compare().
            CHECK((pixel(&e,60+i*180,110)&0xffffff)==(accepted?0xff0000:0xff));
        }
    }
    puts("PASS extended w3dtest reference: 24 alpha/depth pixels, eight functions, rejects leave Z untouched across FLUSH");
    word(TEX,0x804080c0);CHECK(!enc_tex_create(&e,1,1,1,TEX));
    CHECK(!enc_tex_update(&e,1,0,0,1,1,RTG3D_ARGB8,TEX,4));
    for (unsigned env=0;env<4;env++) {
        for (unsigned atest=0;atest<2;atest++) {
            s[0]=1|2|8|16|(atest?32:0);s[1]=1;s[2]=env;s[3]=0xff20c040;s[8]=RTG3D_EQUAL;
            s[9]=env==RTG3D_MODULATE||env==RTG3D_BLEND?64:128;enc_state(&e,s);
            enc_clear(&e,3,0,0,640,480,0xff000000,1);
            fixedTriangle(&e,100,.25f,0x80804020);CHECK(!enc_finish(&e));
            const unsigned c[3]={128,64,32},t[3]={64,128,192},ec[3]={32,192,64};
            unsigned expected=0;
            for (unsigned i=0;i<3;i++) {
                unsigned v=env==0?t[i]:env==1?(c[i]*t[i]+127)/255:env==2?
                    (c[i]*127+t[i]*128+127)/255:(c[i]*(255-t[i])+ec[i]*t[i]+127)/255;
                expected=(expected<<8)|v;
            }
            CHECK((pixel(&e,110,110)&0xffffff)==expected);
        }
    }
    puts("PASS extended w3dtest reference: REPLACE/MODULATE/DECAL/BLEND colour and post-environment alpha, eight pixels");
    enc_clear(&e,3,0,0,640,480,0xff204060,1);CHECK(!enc_finish(&e));CHECK(pixel(&e,320,240)==0xff204060);
    puts("PASS extended w3dtest reference: clear-only visibility fence");
    rtg3dReset();free(guest);free(vram);return 0;
}
