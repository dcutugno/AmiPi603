/* MPL-2.0. Exercise the real protocol parser; worker checks transfers, not rasterization.
 * XML/float oracle in window_check.py independently checks the clear geometry and lists. */
#define main legacyMain
#include "guest_test.c"
#undef main

static unsigned fmt, bpp, pitch, offset, bx, by, bw, bh, load_expected, fixture, fixture_id;
static uint8_t* snapshot;
static uint8_t videoRead(unsigned address) { return pages[address/4096][address%4096]; }
static void videoWrite(unsigned address, uint8_t value) { pages[address/4096][address%4096]=value; }
static unsigned pattern(unsigned x, unsigned y, unsigned byte) { return (x*7+y*13+byte*47+19)&255; }
static void windowSave(const char* type, const void* p, unsigned bytes)
{
    char name[100];snprintf(name,sizeof(name),"window-%u-%s.bin",fixture_id,type);
    FILE* f=fopen(name,"wb");CHECK(f);CHECK(fwrite(p,1,bytes,f)==bytes);CHECK(!fclose(f));
}
static void windowHook(uint8_t* a)
{
    CHECK(v3d_guest_io.color_bpp==bpp);
    CHECK(v3d_guest_io.color_x==bx&&v3d_guest_io.color_y==by);
    CHECK(v3d_guest_io.color_w==bw&&v3d_guest_io.color_h==bh);
    CHECK(v3d_guest_io.color_pitch==1024*bpp);
    for (unsigned y=by;y<by+bh;y++) {
        for (unsigned x=bx;x<bx+bw;x++) {
            for (unsigned c=0;c<bpp;c++) {
                unsigned at=y*1024*bpp+x*bpp+c;
                uint8_t expected=load_expected?videoRead(offset+y*pitch+x*bpp+(fmt==2?(c^1):c)):0xa6;
                CHECK(a[at]==expected);
                a[at]=pattern(x,y,c); // Simulated DMA payload only; no simulated rasterization.
            }
        }
    }
    // CPU input must never include pixels outside the dirty area, even on a shared edge cache line.
    if (bx) { CHECK(a[by*1024*bpp+(bx-1)*bpp]==0xa6); }
    if (bx+bw<1024) { CHECK(a[by*1024*bpp+(bx+bw)*bpp]==0xa6); }
    if (fixture) {
        windowSave("bcl",a+G_BCL,v3d_guest_io.bcl_bytes);
        windowSave("rcl",a+G_RCL,v3d_guest_io.rcl_bytes);
        windowSave("tile",a+G_TILE,64);
        windowSave("record",a+G_RECORD,v3d_guest_io.draws*256);
        windowSave("vertices",a+G_VERTEX,v3d_guest_io.vertices*40);
    }
}
static void setup(unsigned format)
{
    job_hook=NULL;rtg3dV3dReset();fmt=format;bpp=fmt==1?4:2;pitch=1024*bpp+12;offset=4096-bpp;
    unsigned target_args[]={offset,1024,768,pitch,fmt};CHECK(!raw(RTG3D_SET_TARGET,target_args,5));
    // Establish a stored depth image and stable RCL clear defaults before the job under test.
    unsigned prime[]={3,0,0,1024,768,0xff000000,0x3f800000};CHECK(!raw(2,prime,7));CHECK(!raw(8,NULL,0));
    memset(v3d_guest_io.arena+G_COLOR,0xa6,8*1024*1024);
    for (unsigned i=0;i<RTG3D_VIDEO_BYTES;i++) { vram[i]=(i*29+11)&255; }
    fixture=0;job_hook=windowHook;
}
static void complete(void)
{
    // Concurrent 2D activity outside the draw region, after queuing commands and before FLUSH.
    videoWrite(offset+20*pitch+20*bpp,0x5c);
    if (load_expected) { videoWrite(offset+by*pitch+bx*bpp,0x42); }
    memcpy(snapshot,vram,RTG3D_VIDEO_BYTES);
    unsigned before=jobs;CHECK(!raw(8,NULL,0));CHECK(jobs==before+1);
    for (unsigned y=by;y<by+bh;y++) {
        for (unsigned x=bx;x<bx+bw;x++) {
            for (unsigned c=0;c<bpp;c++) {
                unsigned ea=offset+y*pitch+x*bpp+c;
                unsigned physical=(unsigned)(pages[ea/4096]-vram)+ea%4096;
                snapshot[physical]=pattern(x,y,fmt==2?(c^1):c);
            }
        }
    }
    CHECK(!memcmp(snapshot,vram,RTG3D_VIDEO_BYTES)); // Includes all row padding, pages and other windows.
}
static void setWindowState(unsigned x,unsigned y,unsigned w,unsigned h)
{
    unsigned s[17]={0};s[0]=RTG3D_GOURAUD|RTG3D_DEPTH_TEST|RTG3D_DEPTH_WRITE|RTG3D_BLEND_ENABLE;
    s[7]=RTG3D_LESS;s[8]=RTG3D_ALWAYS;s[10]=6;s[11]=7;s[12]=11;
    s[13]=x;s[14]=y;s[15]=w;s[16]=h;CHECK(!raw(6,s,17));
}
static void smallTriangle(unsigned x,unsigned y,unsigned size)
{
    for (unsigned c=0;c<3;c++) {
        enc_vertex((uint32_t*)(guest+0x4000+32*c),(float)(x+(c==1?size:0)),
            (float)(y+(c==2?size:0)),.5f,1,0,0,0xffffffff);
    }
    unsigned d[]={RTG3D_TRIANGLES,3,0x4000,0,0};CHECK(!raw(7,d,5));
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=malloc(RTG3D_VIDEO_BYTES);snapshot=malloc(RTG3D_VIDEO_BYTES);
    CHECK(guest&&vram&&snapshot);
    // Noncontiguous but valid page table: crossing a guest page cannot use the next host pointer.
    for (unsigned i=0;i<4096;i++) { pages[i]=vram+((i*17)%4096)*4096; }
    for (unsigned format=0;format<3;format++) {
        for (unsigned flags=1;flags<=3;flags++) {
            setup(format);setWindowState(180,100,310,320);
            smallTriangle(200,120,30);
            unsigned a[]={flags,173,91,327,336,0x804080c0,0x3e800000};
            if (flags==3) {
                a[0]=1;CHECK(!raw(2,a,7));a[0]=2;CHECK(!raw(2,a,7));
            } else { CHECK(!raw(2,a,7)); }
            smallTriangle(200,120,30);
            bx=173;by=91;bw=327;bh=336;load_expected=1;
            fixture=1;fixture_id=format*3+flags-1;complete();
        }
    }
    setup(0);
    word(TEX,0xffff0000);word(TEX+4,0xff00ff00);
    unsigned texture_args[]={1,0,2,1,RTG3D_ARGB8,TEX,8};CHECK(!raw(3,texture_args,7));
    unsigned texture_state[17]={0};texture_state[0]=95;texture_state[1]=1;texture_state[2]=RTG3D_MODULATE;
    texture_state[7]=RTG3D_LESS;texture_state[8]=RTG3D_ALWAYS;
    texture_state[10]=6;texture_state[11]=7;texture_state[12]=11;
    texture_state[13]=180;texture_state[14]=100;texture_state[15]=310;texture_state[16]=320;
    CHECK(!raw(6,texture_state,17));smallTriangle(200,120,30);
    unsigned textured_clear[]={3,173,91,327,336,0x804080c0,0x3e800000};CHECK(!raw(2,textured_clear,7));
    smallTriangle(200,120,30);bx=173;by=91;bw=327;bh=336;load_expected=1;
    fixture=1;fixture_id=12;complete();
    puts("PASS window DRAW/CLEAR/DRAW: colour/depth/both, state/texture restored, three native/BE formats, XML fixtures");
    puts("PASS window transfers: 327x336 dirty bounds only, latest 2D data, noncontiguous pages, padding and neighbors untouched");
    for (unsigned format=0;format<3;format++) {
        setup(format);setWindowState(173,91,327,336);
        unsigned a[]={3,173,91,327,336,0xff123456,0x3f800000};CHECK(!raw(2,a,7));
        smallTriangle(200,120,30);
        bx=173;by=91;bw=327;bh=336;load_expected=0;complete();
        setup(format);setWindowState(0,0,1024,768);
        a[0]=2;CHECK(!raw(2,a,7)); // Depth-only first does not touch colour.
        a[0]=1;CHECK(!raw(2,a,7)); // Leading colour clear covers the final dirty box.
        smallTriangle(200,120,30);
        bx=173;by=91;bw=327;bh=336;load_expected=0;complete();
        setup(format);setWindowState(0,0,1024,768);
        CHECK(!raw(2,a,7));smallTriangle(600,500,30);
        bx=173;by=91;bw=458;bh=440;load_expected=1;complete(); // Enlarged box requires original guest colour.
    }
    puts("PASS leading rectangle colour clear skips guest load only when it covers final dirty bounds; depth-only retains colour");
    for (unsigned flags=1;flags<=3;flags++) {
        setup(0);setWindowState(400,400,1,1); // CLEAR ignores this unrelated guest scissor.
        unsigned a[]={flags,1023,767,100,100,0x804080c0,0x3e800000};CHECK(!raw(2,a,7));
        unsigned masked[17]={0};masked[7]=7;masked[8]=7;masked[10]=1;
        masked[13]=1023;masked[14]=767;masked[15]=1;masked[16]=1;
        CHECK(!raw(6,masked,17));smallTriangle(1023,767,1);
        bx=1023;by=767;bw=1;bh=1;load_expected=flags==2;
        fixture=1;fixture_id=9+flags-1;complete();
        unsigned before=jobs;a[1]=1024;CHECK(!raw(2,a,7));CHECK(!raw(8,NULL,0));CHECK(jobs==before);
        a[1]=3;a[3]=0;CHECK(!raw(2,a,7));CHECK(!raw(8,NULL,0));CHECK(jobs==before);
        a[0]=0;CHECK((raw(2,a,7)&255)==RTG3D_BAD_VALUE);
    }
    puts("PASS clear clipping: right/bottom half-open 1-pixel edge, zero-size/outside no-op, guest scissor ignored");
    setup(1);setWindowState(210,130,4,5);
    smallTriangle(200,120,30);
    bx=210;by=130;bw=4;bh=5;load_expected=1;complete();
    unsigned no_job=jobs;setWindowState(400,400,0,20);smallTriangle(200,120,30);
    CHECK(!raw(8,NULL,0));CHECK(jobs==no_job);
    setWindowState(400,400,10,20);smallTriangle(200,120,30);
    CHECK(!raw(8,NULL,0));CHECK(jobs==no_job);
    puts("PASS draw-only dirty bounds intersect scissor; empty and disjoint scissors submit no job");
    setup(0);job_hook=NULL;
    setWindowState(0,0,1024,768);
    unsigned full[]={3,0,0,1024,768,0xff000000,0x3f800000};CHECK(!raw(2,full,7));CHECK(!raw(8,NULL,0));
    CHECK(!v3d_guest_io.bcl_bytes&&!v3d_guest_io.draws); // Clear-only CPU fence, without shaders.
    for (unsigned i=0;i<512;i++) { smallTriangle(10,10,1); }
    unsigned before=jobs,rect[]={3,173,91,327,336,0,0x3f800000};CHECK(!raw(2,rect,7));
    CHECK(jobs==before+1);smallTriangle(200,120,1);CHECK(!raw(8,NULL,0));CHECK(jobs==before+2);
    CHECK(v3d_guest_io.draws==2&&v3d_guest_io.vertices==9);
    CHECK(v3d_guest_io.arena[G_TILE+1]==30); // Colour/depth LOAD survives capacity split.
    smallTriangle(10,10,1);before=jobs;CHECK(!raw(2,full,7));CHECK(jobs==before+1);
    CHECK(!raw(8,NULL,0));CHECK(jobs==before+1&&!v3d_guest_io.draws);
    puts("PASS full clear fast path and ordered flush; rectangle clear at record capacity splits with depth preservation");
    unsigned unsupported_state[17]={0};unsupported_state[0]=1024;
    CHECK((raw(6,unsupported_state,17)&255)==RTG3D_BAD_VALUE);
    unsigned line[]={RTG3D_LINES,2,0x4000,0,0};CHECK((raw(7,line,5)&255)==RTG3D_UNSUPPORTED);
    rtg3dV3dStats();
    CHECK(strstr(stats_log,"UNSUPPORTED command=6 count=0\n"));
    CHECK(strstr(stats_log,"UNSUPPORTED command=7 count=1\n"));
    CHECK(strstr(stats_log,"UNSUPPORTED command=2 count=0\n"));
    unsigned long long full_count,rect_count,pixels_in,pixels_out;
    const char* counts=strstr(stats_log,"clears_full=");CHECK(counts);
    CHECK(sscanf(counts,"clears_full=%llu clears_rect=%llu pixels_in=%llu pixels_out=%llu",
        &full_count,&rect_count,&pixels_in,&pixels_out)==4);
    CHECK(full_count>0&&rect_count>0&&pixels_out>pixels_in&&pixels_in>0);
    puts("PASS backend status: full/rectangle clears, transferred pixels and unsupported returns by opcode");
    free(snapshot);free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);
    return 0;
}
