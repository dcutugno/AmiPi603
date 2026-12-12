/* MPL-2.0. Actual eligibility/PTE/cache helpers + real parser with page-scattered card memory. */
#define main legacyMain
#include "guest_test.c"
#undef main
#include "v3d_direct.h"
static unsigned fixture,expected_direct,cache_calls;
static uint64_t pa(uintptr_t pointer) { return 0x80000000u+(pointer-(uintptr_t)vram); }
static void directCache(uintptr_t address,unsigned bytes,int clean)
{
    CHECK(bytes&&!(address-(uintptr_t)vram&63)&&!(bytes&63));CHECK(clean==0||clean==1);cache_calls++;
}
static void directHook(uint8_t* a)
{
    CHECK(!!v3d_guest_io.direct_count==expected_direct);
    if(!expected_direct)return;
    struct V3dGuestIo* io=&v3d_guest_io;
    CHECK(!v3dDirectPtes(fake_pt,io,pa,1));
    CHECK(!le32(fake_pt+(V3D_DIRECT_VA/4096-1)*4));
    CHECK(!le32(fake_pt+(V3D_DIRECT_VA/4096+io->direct_count)*4));
    for(unsigned i=0;i<io->direct_count;i++)CHECK(le32(fake_pt+(V3D_DIRECT_VA/4096+i)*4)==((pa((uintptr_t)io->direct_pages[i])>>12)|(3u<<28)));
    v3dDirectCache(io,directCache,1);
    unsigned offset=io->direct_offset;io->direct_pages[offset/4096][offset&4095]=0x79;
    v3dDirectCache(io,directCache,0);
    CHECK(!v3dDirectPtes(fake_pt,io,pa,0));
    for(unsigned i=0;i<io->direct_count;i++)CHECK(!le32(fake_pt+(V3D_DIRECT_VA/4096+i)*4));
    char path[80];const char* names[]={"bcl","rcl","tile","record"};
    unsigned offsets[]={G_BCL,G_RCL,G_TILE,G_RECORD},bytes[]={io->bcl_bytes,io->rcl_bytes,128,256};
    for(unsigned i=0;i<4;i++){snprintf(path,sizeof(path),"direct-%u-%s.bin",fixture,names[i]);FILE*f=fopen(path,"wb");CHECK(f&&fwrite(a+offsets[i],1,bytes[i],f)==bytes[i]);fclose(f);}
}
int main(void)
{
    guest=calloc(1,4*1024*1024);vram=calloc(1,RTG3D_VIDEO_BYTES);CHECK(guest&&vram);
    for(unsigned i=0;i<4096;i++)pages[i]=vram+(i^1)*4096;
    for(unsigned v=0;v<3;v++)enc_vertex((uint32_t*)(guest+0x4000+v*32),8+(v==1?48:0),8+(v==2?48:0),.5,1,0,0,0xffffffff);
    unsigned draw[]={0,3,0x4000,0,0};job_hook=directHook;
    for(fixture=0;fixture<7;fixture++) {
        unsigned width=fixture==3?127:128,height=fixture==4?63:64,fmt=fixture==5?2:fixture==6?0:1;
        unsigned pitch=width*(fmt==1?4:2)+64;pitch=(pitch+63)&~63u;
        unsigned target[]={64,width,height,pitch,fmt};CHECK(!raw(1,target,5));
        rtg3dV3dDirect(fixture!=0);
        unsigned s[17]={0};s[0]=1;s[8]=7;s[10]=1;s[12]=15;s[15]=width;s[16]=height;CHECK(!raw(6,s,17));
        unsigned clear[]={3,0,0,width,height,0xff000000,0x3f800000};if(fixture==2)clear[3]=64;
        CHECK(!raw(2,clear,7));CHECK(!raw(7,draw,5));expected_direct=fixture==1||fixture==6;
        unsigned jobs_before=jobs;
        CHECK(!raw(8,NULL,0));CHECK(jobs==jobs_before+1&&!v3d_guest_io.direct_count);
        if(expected_direct)CHECK(pages[0][64]==0x79&&pages[0][63]==0&&pages[0][64+width*(fmt==1?4:2)]==0);
    }
    CHECK(cache_calls);rtg3dV3dStats();CHECK(strstr(stats_log,"direct_jobs=2 copied_jobs=5"));
    CHECK(!v3dDirectEligible(1,128,64,512,1,1,0,0,128,64));
    CHECK(!v3dDirectEligible(0,128,64,512,1,2,0,0,128,64));
    puts("PASS direct GPU target: opt-in/off, full-clear eligibility, window/partial/BE fallback, page-scattered PTE lease and cache spans, no copyback");
    // Pending job retains its original page identity; replacement is refused before any GPU submission.
    unsigned clear[]={3,0,0,128,64,0xff000000,0x3f800000};CHECK(!raw(2,clear,7));CHECK(!raw(7,draw,5));
    uint8_t* save_page=pages[0];pages[0]=pages[2];CHECK((raw(8,NULL,0)&255)==RTG3D_UNMAPPED);pages[0]=save_page;
    puts("PASS direct target page lifetime: changed card page rejected before dispatch, every completed job unmaps PTEs");
    CHECK(!raw(8,NULL,0));
    CHECK(!raw(2,clear,7));CHECK(!raw(7,draw,5));stalled=1;
    CHECK((raw(8,NULL,0)&255)==RTG3D_GPU_ERROR);
    CHECK(v3d_guest_io.abandoned&&v3d_guest_io.direct_count);
    for(unsigned i=0;i<v3d_guest_io.direct_count;i++)CHECK(!le32(fake_pt+(V3D_DIRECT_VA/4096+i)*4));
    puts("PASS direct queued timeout: bounded owner wait, abandoned request retains its lease metadata and never maps guest pages");
    free(fake_pt);free(v3d_guest_io.arena);free(v3d_guest_io.cpu);free(guest);free(vram);return 0;
}
