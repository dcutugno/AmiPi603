/* MPL-2.0. Stencil API wire semantics against independent integer reference. */
#define main legacyMain
#include "enc-test.c"
#undef main
static unsigned getWord(unsigned ea) { return (unsigned)guest[ea]<<24|guest[ea+1]<<16|guest[ea+2]<<8|guest[ea+3]; }
static unsigned reference(unsigned old,unsigned op,unsigned ref) {
    switch(op) {case 0:return 0;case 1:return old;case 2:return ref;case 3:return old==255?255:old+1;
    case 4:return old?old-1:0;case 5:return old^255;case 6:return (old+1)&255;default:return (old-1)&255;}
}
int main(void)
{
    guest=calloc(1,GUEST_BYTES);vram=malloc(RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++)pages[i]=vram+i*4096;
    struct enc e;start(&e,64,64);
    uint32_t s[17];memcpy(s,e.state,sizeof(s));s[0]=1|8|16;s[7]=7;enc_state(&e,s);
    for(unsigned op=0;op<8;op++)for(unsigned branch=0;branch<3;branch++)for(unsigned initial=0;initial<=255;initial+=255) {
        unsigned io[9]={0,0,0,64,64,8,initial,0,255};CHECK(!enc_stencil_io(&e,io));
        unsigned st[8]={1,branch==0?0:7,0x6a,255,0x5a,op,op,op};enc_stencil(&e,st);
        s[7]=branch==1?0:7;enc_state(&e,s);
        enc_clear(&e,3,0,0,64,64,0xff000000,1);
        triangle(&e,8,8,56,8,8,56,0xffff0000);
        unsigned read[9]={2,12,12,1,1,32,0x100,0,255};CHECK(!enc_stencil_io(&e,read));
        unsigned want=(initial&~0x5a)|(reference(initial,op,0x6a)&0x5a);
        CHECK(getWord(0x100)==want);
        CHECK((pixel(&e,12,12)&0xffffff)==(branch==2?0xff0000:0));
    }
    puts("PASS software stencil: eight operations, sfail/zfail/zpass, saturation/wrap, write mask, colour/depth gating across fences");
    for(unsigned func=0;func<8;func++)for(unsigned ref=9;ref<=11;ref++) {
        unsigned io[9]={0,0,0,64,64,8,10,0,255};CHECK(!enc_stencil_io(&e,io));
        unsigned st[8]={1,func,ref,255,255,1,1,1};enc_stencil(&e,st);s[7]=7;enc_state(&e,s);
        enc_clear(&e,3,0,0,64,64,0xff000000,1);triangle(&e,8,8,56,8,8,56,0xffff0000);CHECK(!enc_finish(&e));
        int accepted[]={0,ref<10,ref==10,ref<=10,ref>10,ref!=10,ref>=10,1};
        CHECK((pixel(&e,12,12)&0xffffff)==(accepted[func]?0xff0000:0));
    }
    puts("PASS software stencil: all eight comparisons use reference versus stored value");
    for(unsigned bits=8;bits<=32;bits*=2) {
        unsigned n=bits/8;for(unsigned i=0;i<6*n;i++)guest[4093+i]=(uint8_t)(i+11);
        guest[8000]=1;guest[8001]=0;guest[8002]=1;guest[8003]=1;guest[8004]=0;guest[8005]=1;
        unsigned clear[9]={0,0,0,64,64,8,0xa0,0,255};CHECK(!enc_stencil_io(&e,clear));
        unsigned put[9]={1,5,7,3,2,bits,4093,8000,15};CHECK(!enc_stencil_io(&e,put));
        unsigned read[9]={2,5,7,3,2,32,9000,0,255};CHECK(!enc_stencil_io(&e,read));
        for(unsigned i=0;i<6;i++)CHECK(getWord(9000+4*i)==(0xa0|(guest[8000+i]?(guest[4093+(i+1)*n-1]&15):0)));
    }
    puts("PASS software stencil IO: BE 8/16/32-bit images, masked spans, page crossings and BE32 readback");

    unsigned clear_st[9]={0,0,0,64,64,8,7,0,255};CHECK(!enc_stencil_io(&e,clear_st));
    unsigned st[8]={1,7,0x6a,255,255,2,2,2};enc_stencil(&e,st);
    s[0]=1|8|16|32;s[7]=7;s[8]=0;enc_state(&e,s);
    triangle(&e,8,8,56,8,8,56,0xffff0000);
    unsigned read_st[9]={2,12,12,1,1,32,0x100,0,255};CHECK(!enc_stencil_io(&e,read_st));
    CHECK(getWord(0x100)==7);
    puts("PASS software alpha-discard suppresses stencil operations before depth testing");
    free(guest);free(vram);return 0;
}
