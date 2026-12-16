/* MPL-2.0. Real guest encoder -> real GPU parser/list builder; fake worker, never a fake rasterizer. */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "rtg3d_v3d.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL guest line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
#define ARENA 0x200000u
#define TEX 0x100000u
static uint8_t* guest;
static uint8_t* vram;
static uint8_t* fake_pt;
static uint8_t* pages[4096];
static unsigned submits, jobs, cpu_jobs, fault, stalled, mapped = 1, capture;
static void depthCache(uintptr_t a, unsigned n, int clean) { (void)a; (void)n; (void)clean; }
struct V3dGuestIo v3d_guest_io;
static void (*job_hook)(uint8_t*);
static char stats_log[4096];
static unsigned stats_bytes;
void kprintf(const char* format, ...)
{
    va_list ap;va_start(ap,format);
    int n=vsnprintf(stats_log+stats_bytes,sizeof(stats_log)-stats_bytes,format,ap);va_end(ap);
    CHECK(n>=0&&(unsigned)n<sizeof(stats_log)-stats_bytes);stats_bytes+=(unsigned)n;
}
#define RTG3D_GUEST_PTR(ea) (guest + (ea))
#include "../../drivers/warp3d/enc.c"
uint64_t v3dHostTicks(void) { static uint64_t ticks; return ticks += stalled ? 1000000 : 1; }
static unsigned le32(const uint8_t* p) { return p[0] | p[1]<<8 | p[2]<<16 | (unsigned)p[3]<<24; }

static uint8_t* translateGpu(unsigned va, unsigned bytes, int write)
{
    CHECK(bytes && (uint64_t)va + bytes <= UINT64_C(0x100000000));
    unsigned offset = va - V3D_GUEST_VA;
    CHECK(va >= V3D_GUEST_VA && offset < V3D_GUEST_BYTES && bytes <= V3D_GUEST_BYTES - offset);
    for (unsigned page=va/4096;page<=(va+bytes-1)/4096;page++) {
        unsigned pte=le32(fake_pt+page*4);
        CHECK(pte & (1u<<28)); CHECK(!write || (pte & (1u<<29)));
        CHECK((pte&0xffffff)==(0x76000000u/4096+page-V3D_GUEST_VA/4096));
    }
    return v3d_guest_io.arena+offset;
}
static void save(const char* type, const void* p, unsigned bytes)
{
    char name[100]; snprintf(name,sizeof(name),"guest-%u-%s.bin",jobs,type);
    FILE* f = fopen(name,"wb"); CHECK(f); CHECK(fwrite(p,1,bytes,f)==bytes); CHECK(!fclose(f));
}
void v3dHostWait(void)
{
    if (stalled || v3d_guest_io.request != 1) { return; }
    v3d_guest_io.result = fault ? RTG3D_GPU_ERROR : 0;
    if (v3d_guest_io.op == 1) {
        v3d_guest_io.arena = calloc(1,V3D_GUEST_BYTES);
        v3d_guest_io.cpu = calloc(1,v3d_guest_io.cpu_bytes);
        CHECK(v3d_guest_io.arena && v3d_guest_io.cpu);
        fake_pt=calloc(1,4*1024*1024);CHECK(fake_pt);
        for (unsigned page=0;page<V3D_GUEST_BYTES/4096;page++) {
            CHECK(!v3dEncodePte(fake_pt+(V3D_GUEST_VA/4096+page)*4,0x76000000u+page*4096,1));
        }
        CHECK(!le32(fake_pt+(V3D_GUEST_VA/4096-1)*4));
        CHECK(!le32(fake_pt+((V3D_GUEST_VA+V3D_GUEST_BYTES)/4096)*4));
        v3d_guest_io.frequency = 1000000;
    } else if (!fault && v3d_guest_io.op == 4) {
        v3dStencilIo(&v3d_guest_io, depthCache);
    } else if (!fault && v3d_guest_io.op == 3) {
        v3dClearDepth(&v3d_guest_io, depthCache); cpu_jobs++;
    } else if (!fault) {
        uint8_t* a = v3d_guest_io.arena;
        CHECK(v3d_guest_io.bcl_bytes<65536 && v3d_guest_io.rcl_bytes<4096);
        CHECK(v3d_guest_io.image_bytes<=8*1024*1024);
        translateGpu(V3D_GUEST_VA+G_RCL,v3d_guest_io.rcl_bytes,0);
        translateGpu(V3D_GUEST_VA+G_COLOR,v3d_guest_io.image_bytes,1);
        translateGpu(V3D_GUEST_VA+G_DEPTH,v3d_guest_io.image_bytes*4/v3d_guest_io.color_bpp,1);
        if (v3d_guest_io.bcl_bytes) {
            translateGpu(V3D_GUEST_VA+G_BCL,v3d_guest_io.bcl_bytes,0);
            translateGpu(V3D_GUEST_VA+G_POOL,2*1024*1024,1);
            translateGpu(V3D_GUEST_VA+G_TSDA,128*1024,1);
            for (unsigned i=0;i<v3d_guest_io.draws;i++) {
                uint8_t* r=translateGpu(V3D_GUEST_VA+G_RECORD+i*256,256,0);
                unsigned attributes = 36;
#if PI5_V3D
                attributes = 32;
#endif
                for (unsigned word=8;word<attributes;word+=4) { translateGpu(le32(r+word)&~7u,4,0); }
                for (unsigned attr=0;attr<3;attr++) {
                    unsigned pointer=le32(r+attributes+attr*16),last=le32(r+attributes+12+attr*16);
                    translateGpu(pointer+last*40,attr==2?8:16,0);
                }
            }
        }
        if (capture) {
            save("bcl",a+G_BCL,v3d_guest_io.bcl_bytes);
            save("rcl",a+G_RCL,v3d_guest_io.rcl_bytes);
            save("tile",a+G_TILE,64);
            save("record",a+G_RECORD,256);
            save("vertices",a+G_VERTEX,120);
            save("texture",a+G_TEXTURE,4096);
        }
        // Deliberately write only a known marker, to check copyback/byte order. NO render emulation.
        if (job_hook) { job_hook(a); }
        if (v3d_guest_io.color_bpp == 2) { a[0]=0; a[1]=0xf8; }
        else { a[0]=0; a[1]=0; a[2]=255; a[3]=255; }
        v3d_guest_io.bin_ticks=10; v3d_guest_io.render_ticks=20;
        jobs++;
    }
    v3d_guest_io.request = 3;
}
static void* mapGuest(uint32_t ea, int write) { (void)write; return mapped && ea < 4*1024*1024 ? guest+ea : NULL; }
static uint32_t submit(uint32_t ea, uint32_t bytes)
{
    submits++;
    return rtg3dV3dExecute(ea,bytes,mapGuest,pages);
}
static void word(unsigned ea, unsigned v)
{
    guest[ea]=v>>24; guest[ea+1]=v>>16; guest[ea+2]=v>>8; guest[ea+3]=v;
}
static void tri(struct enc* e)
{
    uint32_t* p=enc_vertices(e,RTG3D_TRIANGLES,3); CHECK(p);
    enc_vertex(p,64,48,.5f,1,0,0,0xffffffff);
    enc_vertex(p+8,576,48,.5f,1,1,0,0xffffffff);
    enc_vertex(p+16,64,432,.5f,1,0,1,0xffffffff);
}
static unsigned raw(unsigned op,const unsigned* a,unsigned n)
{
    word(0,op); word(4,n+2);
    for (unsigned i=0;i<n;i++) { word(8+i*4,a[i]); }
    return submit(0,(n+2)*4);
}
int main(void)
{
    guest=calloc(1,4*1024*1024); vram=calloc(1,RTG3D_VIDEO_BYTES); CHECK(guest&&vram);
    for (unsigned i=0;i<4096;i++) { pages[i]=vram+i*4096; }
    v3d_guest_io.claim=2;CHECK((raw(8,NULL,0)&255)==RTG3D_BUSY);v3d_guest_io.claim=0;
    struct enc e;
    enc_init(&e,guest+ARENA,ARENA,submit);
    enc_target(&e,1,0,640,480,2560,RTG3D_BGRA8);
    word(TEX,0xffff0000); word(TEX+4,0xff00ff00);
    CHECK(enc_tex_create(&e,1,2,1,TEX)==0);
    CHECK(enc_tex_update(&e,1,0,0,2,1,RTG3D_ARGB8,TEX,8)==0);
    uint32_t s[RTG3D_STATE_WORDS]; memcpy(s,e.state,sizeof(s));
    s[0]|=RTG3D_TEXTURE; s[1]=1; enc_state(&e,s);
    // Same acceptance frames and encoder input as tests/rtg3d/enc-test.c, with explicit visibility boundary.
    capture=1;
    for (unsigned frame=0;frame<2;frame++) {
        if (frame) {
            word(TEX,0x0000ffff); word(TEX+4,0xffff00ff);
            CHECK(enc_tex_update(&e,1,0,0,2,1,RTG3D_RGBA8,TEX,8)==0);
        }
        enc_clear(&e,3,0,0,640,480,0xff000000,1);
        tri(&e);
        unsigned before=jobs;
        CHECK(!enc_flush(&e)); CHECK(jobs==before); // command arena can be recycled before rendering.
        CHECK(!enc_finish(&e)); CHECK(jobs==before+1);
        CHECK(vram[0]==0&&vram[1]==0&&vram[2]==255&&vram[3]==255);
        uint8_t* t=v3d_guest_io.arena+G_TEXTURE;
        CHECK(le32(t)==(frame?0xffff0000:0xff0000ff));
        CHECK(le32(t+4)==(frame?0xff00ffff:0xff00ff00));
        uint8_t* v=v3d_guest_io.arena+G_VERTEX;
        CHECK(le32(v)==0x42800000&&le32(v+4)==0x42400000&&le32(v+8)==0x3f000000);
        CHECK(le32(v+12)==0x3f800000&&le32(v+16)==0x3f800000);
    }
    puts("PASS GPU parser recorded driver A/B frames: deferred FLUSH, owned vertices, RGBA UIF upload, copyback");
    capture=0;
    // Every texture format, including a pixel crossing a guest page boundary.
    const unsigned formats[]={0,1,2,3,4,5,6,7,8};
    const unsigned bytes[]={4,4,2,2,2,2,1,1,2};
    const unsigned expected[]={0xffff0000,0x000000ff,0xff0000ff,0xffc51c00,0xff0000ff,0xff0000ff,
                                0xfff8f8f8,0xf8ffffff,0x00f8f8f8};
    for (unsigned i=0;i<9;i++) {
        guest[4095]=i==0?255:i==1?255:i==4?0xfc:i==5?0xff:0xf8;
        guest[4096]=i<2?0:0;guest[4097]=0;guest[4098]=i==1?0:255;
        unsigned a[]={2,0,1,1,formats[i],4095,bytes[i]};
        CHECK(!raw(RTG3D_TEXTURE_CREATE,a,7));
        CHECK(le32(v3d_guest_io.arena+G_TEXTURE+4096)==expected[i]);
        unsigned release[]={2}; CHECK(!raw(RTG3D_TEXTURE_RELEASE,release,1));
    }
    puts("PASS GPU texture formats and page-crossing preflight");

    enc_init(&e,guest+ARENA,ARENA,submit);
    enc_target(&e,1,0,640,480,2560,RTG3D_BGRA8);
    s[0]=RTG3D_GOURAUD|RTG3D_TEXTURE|RTG3D_DEPTH_TEST|RTG3D_DEPTH_WRITE|RTG3D_PERSPECTIVE;
    s[1]=1;s[2]=RTG3D_MODULATE;enc_state(&e,s);
    for (unsigned batch=0;batch<2;batch++) {
        unsigned before=jobs;
        enc_clear(&e,3,0,0,640,480,0xff000000,1);
        unsigned n=batch?900:400;
        for (unsigned i=0;i<n;i++) {
            uint32_t* p=enc_vertices(&e,RTG3D_TRIANGLES,3);CHECK(p);
            enc_vertex(p,10,10,.5f,1,0,0,0xffffffff);
            enc_vertex(p+8,70,10,.5f,.5f,1,0,0xffffffff);
            enc_vertex(p+16,10,70,.5f,2,0,1,0xffffffff);
        }
        CHECK(!enc_finish(&e));CHECK(jobs==before+(batch?2:1));
        CHECK(le32(v3d_guest_io.arena+G_VERTEX+40+12)==0x3f000000);
    }
    puts("PASS GPU batching: 400 triangles one job; 900 split at capacity, perspective q retained");
    // First vertex supplies flat colour, for indexed strips and fans as in the software backend.
    s[0]=0;CHECK(!raw(6,s,17));
    for (unsigned i=0;i<4;i++) {
        uint32_t* p=(uint32_t*)(guest+0x4000+i*32);
        enc_vertex(p,20+(i&1)*10,20+(i/2)*10,.25f,.5f,0,0,i?0xff00ff00:0xffff0000);
        guest[0x5000+2*i]=0;guest[0x5001+2*i]=i;
    }
    for (unsigned primitive=RTG3D_STRIP;primitive<=RTG3D_FAN;primitive++) {
        unsigned d[]={primitive,4,0x4000,4,0x5000};
        CHECK(!raw(7,d,5));
        uint8_t* v=v3d_guest_io.arena+G_VERTEX;
        CHECK(le32(v+12)==0x3f800000); // affine override
        for (unsigned c=0;c<3;c++) { CHECK(le32(v+c*40+16)==0x3f800000&&le32(v+c*40+20)==0); }
        CHECK(le32(v+120+16)==(primitive==RTG3D_FAN?0x3f800000:0));
        CHECK(!raw(8,NULL,0));
    }
    puts("PASS GPU indexed strips/fans, provoking colour replication and affine q override");
    unsigned target[]={0,640,480,1280,RTG3D_TARGET_RGB565_BE}; CHECK(!raw(1,target,5));
    memset(vram,0,RTG3D_VIDEO_BYTES); vram[2]=0x07;vram[3]=0xe0;
    unsigned clear_depth[]={2,0,0,640,480,0,0x3f800000};CHECK(!raw(2,clear_depth,7));
    CHECK(!raw(8,NULL,0)); CHECK(vram[0]==0&&vram[1]==0&&vram[2]==7&&vram[3]==0xe0);
    puts("PASS GPU RGB565_BE load/store and unchanged neighboring pixel");
    unsigned bad_target[]={RTG3D_VIDEO_BYTES-2,640,480,1280,2};CHECK((raw(1,bad_target,5)&255)==RTG3D_BAD_VALUE);
    unsigned rect[]={1,1,0,639,480,0,0};CHECK(!raw(2,rect,7));CHECK(!raw(8,NULL,0));
    s[0]|=RTG3D_ALPHA_TEST;s[8]=RTG3D_LESS;CHECK(!raw(6,s,17));
    s[0]&=~RTG3D_ALPHA_TEST;CHECK(!raw(6,s,17));
    unsigned dr[]={RTG3D_LINES,2,0x4000,0,0};CHECK((raw(7,dr,5)&255)==RTG3D_UNSUPPORTED);
    dr[0]=RTG3D_TRIANGLES;dr[1]=3;dr[2]=0xfffffff0;CHECK((raw(7,dr,5)&255)==RTG3D_BAD_VALUE);
    mapped=0;CHECK((submit(0,8)&255)==RTG3D_UNMAPPED);mapped=1;
    CHECK(!raw(2,clear_depth,7)); uint8_t* old=pages[0]; pages[0]=NULL;
    CHECK((raw(8,NULL,0)&255)==RTG3D_UNMAPPED); pages[0]=old;CHECK(!raw(8,NULL,0));
    puts("PASS GPU invalid lengths/addresses/states and pending video page identity validation");

    uint32_t seed=0x5badbeef;
    for (unsigned trial=0;trial<10000;trial++) {
        unsigned n=2+trial%18;
        for (unsigned k=0;k<n;k++) { seed=seed*1664525u+1013904223u;word(k*4,seed); }
        if (trial&1) { word(0,1+trial%8);word(4,n); }
        unsigned status=submit(0,n*4);
        CHECK((status&255)<=RTG3D_BUSY);
    }
    CHECK(!raw(1,target,5));
    unsigned dr_bad[]={RTG3D_TRIANGLES,3,0x4000,0,0};
    word(0x4000,0x7fc00000);CHECK((raw(7,dr_bad,5)&255)==RTG3D_BAD_VALUE);
    word(0x4000,0x46000000);CHECK((raw(7,dr_bad,5)&255)==RTG3D_UNSUPPORTED);
    unsigned duplicate[]={1,0,2,1,RTG3D_ARGB8,TEX,8};CHECK((raw(3,duplicate,7)&255)==RTG3D_BAD_HANDLE);
    puts("PASS GPU 10000 malformed buffers; NaN/guard-band rejection and occupied texture handle");

    rtg3dV3dReset();CHECK(!raw(1,target,5));
    unsigned missing_target[]={4096,640,480,1280,2};
    uint8_t* saved_page=pages[1];pages[1]=NULL;
    CHECK((raw(1,missing_target,5)&255)==RTG3D_UNMAPPED);pages[1]=saved_page;
    CHECK(!raw(2,clear_depth,7));CHECK(!raw(8,NULL,0)); // Old target survived.
    unsigned clear_color[]={1,0,0,640,480,0xff00ff00,0};
    saved_page=pages[0];pages[0]=NULL;
    CHECK((raw(2,clear_color,7)&255)==RTG3D_UNMAPPED);pages[0]=saved_page;
    vram[2]=0x00;vram[3]=0x1f; // Blue 565_BE must be loaded; failed green CLEAR must not survive.
    for (unsigned i=0;i<3;i++) {
        enc_vertex((uint32_t*)(guest+0x4000+i*32),20+(i==1?20:0),20+(i==2?20:0),.5f,1,0,0,0xffffffff);
    }
    unsigned valid_draw[]={RTG3D_TRIANGLES,3,0x4000,0,0};CHECK(!raw(7,valid_draw,5));

    CHECK(!raw(8,NULL,0));CHECK(v3d_guest_io.arena[G_TILE+1]==30); // Colour LOAD, not failed CLEAR.
    puts("PASS GPU failed CLEAR/SET_TARGET preflight preserves previous target and deferred clear state");
    CHECK(!raw(2,clear_depth,7));fault=1;CHECK((raw(8,NULL,0)&255)==RTG3D_GPU_ERROR);fault=0;
    CHECK((raw(2,clear_depth,7)&255)==RTG3D_NO_TARGET);CHECK(!raw(1,target,5));
    CHECK(!raw(2,clear_depth,7));CHECK(!raw(8,NULL,0));
    puts("PASS GPU worker failure discards job and requires SET_TARGET before retry");
    CHECK(!raw(2,clear_depth,7));stalled=1;CHECK((raw(8,NULL,0)&255)==RTG3D_GPU_ERROR);
    CHECK(v3d_guest_io.abandoned);CHECK((raw(8,NULL,0)&255)==RTG3D_GPU_ERROR);
    puts("PASS GPU bounded worker timeout poisons retained buffers; no late guest access or replay");
    puts("PASS GPU fake MMU: private arena PTEs, unmapped guards, job/record address spans; console ownership refusal");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);
    return 0;
}
