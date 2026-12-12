/* MPL-2.0. Clear-only visibility fences, including private depth and later GPU work. */
#define main legacyMain
#include "guest_test.c"
#undef main
static unsigned readVideo(unsigned at) { return pages[at/4096][at%4096]; }
int main(void)
{
    CHECK(rtg3dV3dQuery(RTG3D_QUERY_CAPS)==1019);
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for (unsigned i=0;i<4096;i++) { pages[i]=vram+((i*17)%4096)*4096; }
    for (unsigned fmt=0;fmt<3;fmt++) {
        rtg3dV3dReset();unsigned bpp=fmt==1?4:2,pitch=128*bpp+12,offset=4096-bpp;
        unsigned target[]={offset,128,96,pitch,fmt};CHECK(!raw(1,target,5));
        memset(vram,0xa6,RTG3D_VIDEO_BYTES);
        unsigned color[]={1,7,9,65,41,0xff123456,0};
        unsigned depth[]={2,7,9,65,41,0,0x3e800000};
        unsigned before=jobs, cpus=cpu_jobs;
        CHECK(!raw(2,color,7));CHECK(!raw(2,depth,7));CHECK(!raw(8,NULL,0));
        CHECK(jobs==before&&cpu_jobs==cpus+1&&v3d_guest_io.clear_count==1);
        CHECK(v3d_guest_io.draws==1&&v3d_guest_io.vertices==6); // Two clears merged into one quad.
        unsigned rgb=((18*31+127)/255)<<11|((52*63+127)/255)<<5|((86*31+127)/255);
        for (unsigned y=0;y<96;y++) {
            for (unsigned x=0;x<128;x++) {
                int inside=x>=7&&x<72&&y>=9&&y<50;
                for (unsigned c=0;c<bpp;c++) {
                    unsigned byte=fmt==1?(0xff123456u>>(c*8))&255:(rgb>>((fmt==2?(c^1):c)*8))&255;
                    CHECK(readVideo(offset+y*pitch+x*bpp+c)==(inside?byte:0xa6));
                }
                CHECK(le32(v3d_guest_io.arena+G_DEPTH+y*512+x*4)==(inside?0x3e800000u:0x3f800000u));
            }
            for (unsigned x=128*bpp;x<pitch;x++) { CHECK(readVideo(offset+y*pitch+x)==0xa6); }
        }
        // Clear-only colour is visible at FLUSH, including arbitrary 2D edits outside it.
        // A later colour-only fence must not clear the depth from the preceding fence.
        CHECK(!raw(2,color,7));CHECK(!raw(8,NULL,0));
        CHECK(le32(v3d_guest_io.arena+G_DEPTH+10*512+8*4)==0x3e800000);
        CHECK(jobs==before);
        for (unsigned i=0;i<3;i++) {
            enc_vertex((uint32_t*)(guest+0x4000+i*32),20+(i==1?20:0),20+(i==2?20:0),.5f,1,0,0,0xffffffff);
        }
        unsigned draw[]={RTG3D_TRIANGLES,3,0x4000,0,0};CHECK(!raw(7,draw,5));CHECK(!raw(8,NULL,0));
        CHECK(jobs==before+1&&v3d_guest_io.code_dirty); // First GPU job must flush programs after CPU clear jobs.
        uint8_t* a=v3d_guest_io.arena;a[G_JOB+0x8000]=0x76;
        CHECK(!raw(7,draw,5));CHECK(!raw(8,NULL,0));
        CHECK(!v3d_guest_io.code_dirty&&a[G_JOB+0x8000]==0x76);
        // Full colour/depth clears also coalesce; a later colour clear must retain the latest Z.
        unsigned full[]={1,0,0,128,96,0xff204060,0};
        CHECK(!raw(2,full,7));full[0]=2;full[6]=0x3f000000;CHECK(!raw(2,full,7));
        full[0]=1;full[5]=0xff406080;CHECK(!raw(2,full,7));CHECK(!raw(8,NULL,0));
        CHECK(v3d_guest_io.clear_count==1&&!v3d_guest_io.draws&&jobs==before+2);
        for (unsigned y=0;y<96;y++) {
            for (unsigned x=0;x<128;x++) { CHECK(le32(a+G_DEPTH+y*512+x*4)==0x3f000000); }
        }
    }
    puts("PASS clear-only FLUSH: visible native/BE colour, merged rectangles, private depth preserved, no GPU job, noncontiguous pages");
    puts("PASS warm jobs retain shader code and unreferenced scratch; first GPU after CPU clears still flushes programs");
    // Texture cache range is the changed level allocation, not all 8 MiB.
    word(TEX,0xffff0000);unsigned tex[]={1,0,1,1,RTG3D_ARGB8,TEX,4};CHECK(!raw(3,tex,7));
    unsigned dr[]={RTG3D_TRIANGLES,3,0x4000,0,0};CHECK(!raw(7,dr,5));CHECK(!raw(8,NULL,0));
    CHECK(v3d_guest_io.texture_dirty&&v3d_guest_io.texture_start==0&&v3d_guest_io.texture_bytes==4096);
    CHECK(!raw(7,dr,5));CHECK(!raw(8,NULL,0));CHECK(!v3d_guest_io.texture_dirty);
    puts("PASS texture cache covers modified allocation only and remains clean across warm draws");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
