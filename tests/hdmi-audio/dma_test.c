/* MPL-2.0. Execute the actual DMA descriptors against simulated RAM/MMIO.
 * No Pi timing claims: DREQ words are paced by a deterministic host clock. */
#define HDMI_DMA_TEST
#define main hdmiBaselineMain
#include "driver_test.c"
#undef main
#include "hdmi_audio_dma.h"
#include "hdmi_audio_signal.h"
#include "audio_perf.h"
static uint8_t* dma_memory;
static unsigned dma_bytes, available, dma_writes, stuck, source_word, reset_stuck;
static uint64_t test_physical=UINT64_C(0x176400000); // Above 4 GB: exercise SRCI and shifted CB high bits.
static struct HdmiDmaMap test_map;
static void mapDefaults(void) {
    test_map=(struct HdmiDmaMap){.physical=test_physical,.bus=test_physical,
        .peripheral=UINT64_C(0x47ef2001c),.registers=0xfe007c00,.legacy_registers=0xfe007500,
        .mask=0x7000,.legacy_mask=0x7ef5,.node=1,.legacy_node=1,.contiguous=1,.translated=1};
}
static uint32_t dr[1024];
static uint64_t audio_words, nonzero_words, silent_words;
static unsigned resync_calls, producer_stall, render_blocks, dma_reads;
static void* memory(uint64_t address,unsigned bytes)
{
    assert(address>=test_physical && address+bytes<=test_physical+dma_bytes);
    return dma_memory+(address-test_physical);
}
static uint64_t sourceAddress(const uint32_t* cb) { return cb[1]|((uint64_t)(cb[2]&255)<<32); }
static uint64_t destAddress(const uint32_t* cb) { return cb[3]|((uint64_t)(cb[4]&255)<<32); }
static void load(void)
{
    uint32_t* cb=memory((uint64_t)dr[0xc04/4]<<5,32);
    assert(cb[0]==((10u<<9)|(1u<<15)|4));
    assert(destAddress(cb)==UINT64_C(0x47ef2001c) && cb[5]==192*8 && !cb[7]);
    assert((cb[2]&~255u)==4096 && (cb[4]&~255u)==0);
    dr[0xc24/4]=cb[5]; dr[0xc14/4]=cb[1]; dr[0xc18/4]=cb[2]; source_word=0;
}
uint32_t hdmiDmaTestRead(unsigned r) {
    dma_reads++; assert(r<sizeof(dr)); uint32_t v=dr[r/4];
    if (r==0xc0c) { dr[r/4]&=~15u; } // DMA4 errors are read-to-clear.
    return v;
}
void hdmiDmaTestWrite(unsigned r,uint32_t v)
{
    dma_writes++;
    assert(r==0xc00 || r==0xc04 || r==0xc0c || r==0xff0);
    if (r==0xc00) {
        if (stuck && !(v&1)) { dr[r/4]=1u<<25; return; }
        assert(!(v&0xc0000000u)); // CS bit 31 is HALT, not legacy RESET.
        dr[r/4]=v|(v&1?0:48);
        if (v&1) { load(); }
    } else if (r==0xc0c) {
        assert(v==(1u<<23));
        if (reset_stuck) { dr[0xc04/4]=1; return; }
        dr[r/4]=dr[0xc04/4]=dr[0xc00/4]=0;
    } else { dr[r/4]=v; }
}
void hdmiDmaTestMap(void* p,unsigned n,struct HdmiDmaMap* b)
{
    dma_memory=p; dma_bytes=n;
    if (available) { *b=test_map; }
}
void hdmiDmaTestClean(void* p,unsigned n)
{
    assert((uint8_t*)p>=dma_memory && (uint8_t*)p+n<=dma_memory+dma_bytes);
}
static void advance(unsigned ms)
{
    now+=(uint64_t)ms*1000;
    if (!(dr[0xc00/4]&1)) {
        if (regs[HA_CTL/4]&HA_ENABLE) { regs[HA_CTL/4]|=HA_UNDERRUN; }
        fifo_space=32; return;
    }
    for (unsigned i=0;i<ms*96;i++) {
        uint32_t* cb=memory((uint64_t)dr[0xc04/4]<<5,32);
        uint32_t value=((uint32_t*)memory(sourceAddress(cb),cb[5]))[source_word++];
        audio_words++;
        if ((int16_t)(value>>12)) { nonzero_words++; } else { silent_words++; }
        dr[0xc24/4]-=4;
        uint64_t src=sourceAddress(cb)+source_word*4;
        dr[0xc14/4]=(uint32_t)src; dr[0xc18/4]=(uint32_t)(src>>32)|4096;
        if (!dr[0xc24/4]) {
            uint32_t* clear=memory((uint64_t)cb[6]<<5,32);
            assert(clear[0]==4 && clear[5]==192*8 && !clear[7]);
            assert((clear[2]&~255u)==4096 && (clear[4]&~255u)==4096);
            assert(destAddress(clear)==sourceAddress(cb));
            // Execute the unpaced scrub CB before loading the next audio CB.
            memcpy(memory(destAddress(clear),clear[5]),memory(sourceAddress(clear),clear[5]),clear[5]);
            dr[0xc04/4]=clear[6]; load();
        }
    }
}
static void producer(int16_t pcm[2]) {
    if (producer_stall) { unsigned delay=producer_stall; producer_stall=0; advance(delay); }
    pcm[0]=1234; pcm[1]=-2345;
}
static void producerBatch(unsigned frames)
{
    if (frames) { assert(frames<=192); if (frames==192) { render_blocks++; } }
}
static void recovered(void) { resync_calls++; }
static void streamOn(void)
{
    fifo_space=32;
    hdmiAudioStreamBatch(producerBatch);
    assert(hdmiAudioStreamStart(producer,recovered,0)==0);
    hdmiAudioService(); hdmiAudioService(); command(2);
    assert(state[2]==3 && state[3] && state[HA_STATE_DMA]==available);
}
static void streamOff(void)
{
    for (unsigned i=0;i<5;i++) { hdmiAudioStreamStop(); hdmiAudioService(); }
    command(2); assert(!state[2]);
}
static void put64(uint8_t* p,uint64_t v) {
    for (unsigned i=0;i<8;i++) { p[7-i]=(uint8_t)(v>>(i*8)); }
}
static void mappingTests(void)
{
    uint8_t ranges[48]={0}; uint64_t translated=0;
    put64(ranges,UINT64_C(0x47c000000)); put64(ranges+8,0xfc000000); put64(ranges+16,0x03800000);
    put64(ranges+40,UINT64_C(0x400000000));
    assert(hdmiDmaTranslate(ranges,48,test_physical,32768,&translated) && translated==test_physical);
    assert(hdmiDmaTranslate(ranges,48,0xfef2001c,4,&translated) && translated==UINT64_C(0x47ef2001c));
    assert(hdmiDmaTranslate(ranges,48,UINT64_C(0x3fffff000),4096,&translated));
    assert(!hdmiDmaTranslate(ranges,48,UINT64_C(0x3fffff000),4097,&translated));
    assert(!hdmiDmaTranslate(ranges,47,0,4,&translated));
    assert(!hdmiDmaTranslate(0,0,0,4,&translated));
    put64(ranges,UINT64_MAX); assert(!hdmiDmaTranslate(ranges,48,0xfc000001,4,&translated));
    mapDefaults(); available=1;
    assert(!hdmiDmaValidateMap(&test_map,32768,0));
    assert(hdmiDmaValidateMap(&test_map,32768,1)==HA_DMA_PHYSICAL_RANGE);
    struct HdmiDmaMap good=test_map;
    test_map.physical=0x3ffff000; assert(!hdmiDmaValidateMap(&test_map,4096,1));
    assert(hdmiDmaValidateMap(&test_map,4097,1)==HA_DMA_PHYSICAL_RANGE);
    test_map.physical=UINT64_C(1)<<36;
    assert(hdmiDmaValidateMap(&test_map,4096,0)==HA_DMA_PHYSICAL_RANGE);
    unsigned untouched=dma_writes;
    for (unsigned failure=101;failure<=106;failure++) {
        test_map=good;
        switch (failure) {
        case 101: test_map.registers=0; break;
        case 102: test_map.node=0; break;
        case 103: test_map.mask=0x6800; break; // Channel 11 permitted never authorizes 12.
        case 104: test_map.physical|=1; break;
        case 105: test_map.contiguous=0; break;
        case 106: test_map.translated=0; break;
        }
        assert(!hdmiDmaPrepare() && hdmiDmaReason()==failure && dma_writes==untouched);
        uint32_t diag[HA_DMA_DIAG_WORDS]; hdmiDmaDiagnostics(diag);
        assert(diag[0]==12 && diag[1]==40 && diag[2]==1 && diag[4]==test_map.mask);
    }
    mapDefaults();
    puts("PASS DMA4 mapping: failures 101..106 make no MMIO writes; >4-GB RAM, legacy 1-GB boundary, DT masks/ranges, high address fields");
}
#ifdef PAULA_DMA_TEST
#define dmaTestMain dmaBaselineMain
#else
#define dmaTestMain main
#endif
int dmaTestMain(void)
{
    hdmiBaselineMain();
    // Pure accounting: partial blocks, wrap, near/full starvation and ambiguous laps.
    struct HdmiDmaProgress p={.produced=2304,.minimum=2304};
    assert(!hdmiDmaProgress(&p,48,1000) && p.lead==2256);
    p.produced=5000; p.position=3000; p.consumed=3000; p.last_us=1000;
    assert(!hdmiDmaProgress(&p,24,3000) && p.consumed==3096);
    assert(hdmiDmaProgress(&p,24,100000) && !p.lead && !p.minimum);
    mappingTests();
    available=1; mapDefaults(); dr[0xc00/4]=1;
    unsigned untouched=dma_writes; assert(!hdmiDmaPrepare() && dma_writes==untouched && hdmiDmaReason()==2);
    dr[0xc00/4]=0; dr[0xc04/4]=0xc0001234;
    assert(!hdmiDmaPrepare() && dma_writes==untouched);
    dr[0xc04/4]=0;
    dr[0xff0/4]=(1u<<11)|(1u<<13); // Preserve other owners' enable bits.
    unsigned cpu_fifo=data_writes;
    streamOn(); assert(state[HA_STATE_DMA_REASON]==0 && state[HA_STATE_LEAD_US]==48000);
    assert(state[HA_STATE_DMA_DIAG]==12 && state[HA_STATE_DMA_DIAG+2]==1 &&
           state[HA_STATE_DMA_DIAG+3]==0x76400000 && state[HA_STATE_DMA_DIAG+4]==0x7000 &&
           state[HA_STATE_DMA_DIAG+5]==104);
    hdmiAudioService(); // First RUNNING pass establishes the pacing epoch.
    unsigned before_reads=reads+dma_reads;
    for (unsigned i=0;i<1000;i++) { hdmiAudioService(); hdmiAudioYield(); }
    assert(reads+dma_reads==before_reads); // 1-ms pacing, no FIFO/MMIO churn at unchanged time.
    static const unsigned bursts[]={3,7,12,4,9};
    for (unsigned i=0;i<2000;i++) {
        // Several-ms opaque work, then the normal housekeeper render service.
        unsigned blocks=render_blocks; advance(bursts[i%5]); hdmiAudioService();
        assert(render_blocks-blocks<=5); // At most 20 ms of PCM per normal refill.
    }
    // Long build/wait/copy with production yield API at 1 ms boundaries.
    audioPerfReset();
    for (unsigned i=0;i<500;i++) {
        unsigned blocks=render_blocks;
        unsigned min, lead=hdmiDmaLead(&min); (void)min;
        // Extrapolation is checked before work; a high-lead yield cannot render.
        advance(1); unsigned need=hdmiDmaNeedsRender(768); hdmiAudioYield();
        if (!need) { assert(render_blocks==blocks); }
        assert(render_blocks-blocks<=5);
        (void)lead;
    }
    uint32_t perf[AUDIO_PERF_WORDS]; audioPerfState(perf);
    assert(perf[15]>0 && perf[15]<=26 && perf[13]==500);
    printf("PASS emergency-only yields: %u checks, %u services in 500 ms (old policy 500 services); <=20-ms live refills, high-lead yields do zero rendering\n",perf[13],perf[15]);
    command(2);
    assert(!state[11] && !state[12] && !state[HA_STATE_RECOVERIES]);
    assert(data_writes==cpu_fifo && audio_words==nonzero_words && !silent_words);
    printf("PASS DMA/V3D bursts: 14.5 simulated seconds, %llu subframes, zero underruns/recoveries, min lead=%u us; CPU FIFO writes=0\n",
           (unsigned long long)audio_words,state[HA_STATE_MIN_LEAD_US]);
    uint64_t before_silence=silent_words;
    advance(163); // Partial block, more than two laps: hardware scrubs ensure silence, no replay.
    assert(silent_words-before_silence>=96*100);
    hdmiAudioService(); command(2);
    assert(state[2]==3 && state[3] && state[11]==1 && state[HA_STATE_RECOVERIES]==1 && resync_calls==1 && !state[12]);
    for (unsigned i=0;i<80;i++) { advance(1); hdmiAudioYield(); }
    command(2); assert(state[11]==1 && state[HA_STATE_LEAD_US]>=32000);
    puts("PASS DMA multi-lap starvation: silence instead of stale replay, one counted recovery, continued running");
    advance(20); producer_stall=60; hdmiAudioService(); command(2);
    assert(state[3] && state[11]>1 && !state[12]);
    for (unsigned i=0;i<80;i++) { advance(1); hdmiAudioYield(); }
    command(2); assert(state[3] && state[HA_STATE_LEAD_US]>=32000);
    puts("PASS delayed renderer: staged block discarded safely when DMA catches up, recovery resumes");
    streamOff(); assert(dr[0xff0/4]==((1u<<11)|(1u<<13)) && !dr[0xc04/4]);
    // Fallback deliberately starves the FIFO; next service acknowledges/restarts.
    available=0; resync_calls=0; streamOn();
    for (unsigned i=0;i<100;i++) { advance(7); hdmiAudioService(); }
    command(2); assert(!state[HA_STATE_DMA] && state[11]==100 && state[HA_STATE_RECOVERIES]==100 && resync_calls==100 && !state[12] && state[3]);
    puts("PASS polled fallback: 100 simulated 7-ms stalls, 100 underruns/recoveries, no latched mute");
    streamOff(); available=1; streamOn();
    dr[0xc0c/4]|=1; hdmiAudioService(); command(2);
    assert(!state[3] && state[12]&0x40000000u); streamOff();
    assert(hdmiDmaPrepare()==1); stuck=1;
    assert(!hdmiDmaStop() && hdmiDmaPrepare()==-1); stuck=0; dr[0xc00/4]=48;
    assert(hdmiDmaStop());
    assert(hdmiDmaPrepare()==1); reset_stuck=1;
    assert(!hdmiDmaStop() && hdmiDmaReason()==4 && (dr[0xff0/4]&(1u<<12)));
    reset_stuck=0; assert(hdmiDmaStop());
    assert(dr[0xff0/4]==((1u<<11)|(1u<<13)));
    puts("PASS DMA ownership refusal, error stop, pause/reset timeout reservation/retry, other channel enables preserved");
    return 0;
}

#ifdef PAULA_DMA_TEST
#include "../paula-hdmi/dma_resume_test.h"
#endif
