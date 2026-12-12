/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 * Original implementation; BCM2711 peripheral manual and Linux DT/MAI
 * register definitions consulted as facts only. See the BCM2711 peripheral manual and published device-tree bindings. */
#include "config.h"
#if (PPC_BOARD && PPC_HDMI_AUDIO) || defined(HDMI_AUDIO_HOST_TEST)
#include "hdmi_audio_dma.h"
#include "hdmi_audio_signal.h"

unsigned hdmiDmaProgress(struct HdmiDmaProgress* p, unsigned position, uint64_t us)
{
    unsigned delta = (position + HA_DMA_FRAMES - p->position) % HA_DMA_FRAMES;
    unsigned ambiguous = us - p->last_us >= 64000;
    p->consumed += delta;
    p->position = position; p->last_us = us;
    unsigned starved = ambiguous || p->consumed >= p->produced;
    p->lead = starved ? 0 : (unsigned)(p->produced - p->consumed);
    if (p->lead < p->minimum) { p->minimum = p->lead; }
    if (starved) {
        // Two blocks of silence protect the block currently read/cleared by DMA.
        p->produced = (p->consumed / HA_DMA_BLOCK_FRAMES + 3) * HA_DMA_BLOCK_FRAMES;
    }
    return starved;
}

// A DMA4 address is not the legacy 0xc0000000 alias. Translate using the
// firmware's SCB DMA view, including its separate peripheral window.
static uint64_t be64(const uint8_t* p)
{
    uint64_t v=0;
    for (unsigned i=0;i<8;i++) { v=(v<<8)|p[i]; }
    return v;
}
int hdmiDmaTranslate(const void* ranges,unsigned length,uint64_t physical,
                     unsigned bytes,uint64_t* bus)
{
    if (!ranges || !bytes || !length || length%24) { return 0; }
    const uint8_t* p=ranges;
    for (unsigned i=0;i<length;i+=24) {
        uint64_t child=be64(p+i),parent=be64(p+i+8),size=be64(p+i+16);
        if (physical<parent || physical-parent>size || bytes>size-(physical-parent)) { continue; }
        uint64_t offset=physical-parent;
        if (child>UINT64_MAX-offset || bytes-1>UINT64_MAX-(child+offset)) { return 0; }
        *bus=child+offset; return 1;
    }
    return 0;
}
unsigned hdmiDmaValidateMap(const struct HdmiDmaMap* p,unsigned bytes,unsigned legacy)
{
    if ((legacy?p->legacy_registers:p->registers)!=(legacy?0xfe007500u:0xfe007c00u)) { return HA_DMA_REG_MAP; }
    if (!(legacy?p->legacy_node:p->node)) { return HA_DMA_DT_NODE; }
    if (!((legacy?p->legacy_mask:p->mask)&(1u<<(legacy?5:HA_DMA_CHANNEL)))) { return HA_DMA_CHANNEL_MASK; }
    // Use the Linux BCM2711 36-bit address limit; DMA4 data fields hold 40 bits.
    uint64_t limit=legacy?UINT64_C(0x40000000):(UINT64_C(1)<<36);
    if (!bytes || (p->physical&4095) || p->physical>=limit || bytes>limit-p->physical) { return HA_DMA_PHYSICAL_RANGE; }
    if (!p->contiguous) { return HA_DMA_CONTIGUITY; }
    if (!legacy && (!p->translated || !p->bus || (p->bus&4095) || p->bus>=limit || bytes>limit-p->bus ||
                    p->peripheral!=UINT64_C(0x47ef2001c))) { return HA_DMA_BUS_RANGE; }
    return 0;
}

#if PPC_HDMI_AUDIO_DMA
// BCM2711 DMA4 channel 12. Channel 11 belongs to VPU/VCHIQ in Pi firmware DT.
enum { CS=0xc00, CB=0xc04, DEBUG=0xc0c, SOURCE=0xc14, SOURCE_INFO=0xc18, ENABLE=0xff0 };
#define DMA_RESET (1u<<23) /* DEBUG, NOT CS (whose bit 31 is HALT). */
enum { ACTIVE=1, WAITING=128, ERROR=1024, OUTSTANDING=1u<<25,
       TI_WAIT=4, TI_DREQ=1u<<15, ADDRESS_INC=1u<<12 };
#define BLOCK_BYTES (HA_DMA_BLOCK_FRAMES * 8u)
struct DmaImage {
    uint32_t cb[HA_DMA_BLOCKS * 2][8];
    uint32_t silence[HA_DMA_BLOCK_FRAMES * 2];
    uint32_t pcm[HA_DMA_BLOCKS][HA_DMA_BLOCK_FRAMES * 2];
};
static struct DmaImage image __attribute__((aligned(4096)));
static struct HdmiDmaProgress progress;
static unsigned claimed, running, reason, old_enable;
static uint64_t bus, peripheral;
static struct HdmiDmaMap mapping;
static uint32_t le(uint32_t x)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap32(x);
#else
    return x;
#endif
}
#ifdef HDMI_AUDIO_HOST_TEST
uint32_t hdmiDmaTestRead(unsigned);
void hdmiDmaTestWrite(unsigned,uint32_t);
uint64_t hdmiTestUs(void);
void hdmiDmaTestMap(void*,unsigned,struct HdmiDmaMap*);
void hdmiDmaTestClean(void*,unsigned);
#define rd hdmiDmaTestRead
#define wr hdmiDmaTestWrite
#define us hdmiTestUs
#define map hdmiDmaTestMap
#define clean hdmiDmaTestClean
#else
#include <stdbool.h>
#include "mmu.h"
#include "devicetree.h"
// Cache-maintenance ABI, without support.h's emulator register declarations.
void arm_flush_cache(uintptr_t address, uint32_t length);
static uint32_t rd(unsigned r) {
    uint32_t v=le(*(volatile uint32_t*)(UINT64_C(0xf2007000)+r));
    __asm__ volatile("dmb oshld" ::: "memory"); return v;
}
static void wr(unsigned r,uint32_t v) {
    __asm__ volatile("dmb oshst" ::: "memory");
    *(volatile uint32_t*)(UINT64_C(0xf2007000)+r)=le(v);
    __asm__ volatile("dsb sy" ::: "memory");
}
static uint64_t us(void) {
    uint64_t t,f; __asm__ volatile("mrs %0,CNTPCT_EL0; mrs %1,CNTFRQ_EL0":"=r"(t),"=r"(f));
    return f>=1000000 ? t/(f/1000000) : 0;
}
static of_node_t* dmaNode(const char* primary,const char* alternate) {
    of_node_t* node=dt_find_node(primary);
    return node?node:dt_find_node(alternate);
}
static void map(void* ptr,unsigned bytes,struct HdmiDmaMap* p) {
    p->registers=mmu_virt2phys(0xf2007c00);
    p->legacy_registers=mmu_virt2phys(0xf2007500);
    of_node_t* node=dmaNode("/scb/dma@7e007b00","/scb/dma-controller@7e007b00");
    of_node_t* legacy=dmaNode("/soc/dma@7e007000","/soc/dma-controller@7e007000");
    p->node=node!=0; p->legacy_node=legacy!=0;
    if (node) { p->mask=dt_get_property_value_u32(node,"brcm,dma-channel-mask",0,0); }
    if (legacy) { p->legacy_mask=dt_get_property_value_u32(legacy,"brcm,dma-channel-mask",0,0); }
    p->physical=mmu_virt2phys((uintptr_t)ptr); p->contiguous=1;
    for (unsigned i=0;i<bytes;i+=4096) {
        if (mmu_virt2phys((uintptr_t)ptr+i)!=p->physical+i) { p->contiguous=0; }
    }
    if (mmu_virt2phys((uintptr_t)ptr+bytes-1)!=p->physical+bytes-1) { p->contiguous=0; }
    of_node_t* parent=node?node->on_parent:0;
    if (!parent || !parent->on_parent ||
        dt_get_property_value_u32(parent,"#address-cells",0,0)!=2 ||
        dt_get_property_value_u32(parent,"#size-cells",0,0)!=2 ||
        dt_get_property_value_u32(parent->on_parent,"#address-cells",0,0)!=2) { return; }
    of_property_t* ranges=dt_find_property(parent,"dma-ranges");
    if (!ranges) { return; }
    p->translated=hdmiDmaTranslate(ranges->op_value,ranges->op_length,p->physical,bytes,&p->bus) &&
                  hdmiDmaTranslate(ranges->op_value,ranges->op_length,0xfef2001c,4,&p->peripheral);
}
static void clean(void* ptr,unsigned bytes) { arm_flush_cache((uintptr_t)ptr,bytes); }
#endif
static uint64_t address(void* ptr) { return bus+(uint64_t)((uint8_t*)ptr-(uint8_t*)&image); }

int hdmiDmaStop(void)
{
    if (!claimed) { return 1; }
    wr(CS,rd(CS)&~ACTIVE);
    uint64_t end=us()+1000;
    unsigned tries=100000;
    while ((running && (rd(CS)&48)!=48) || (rd(CS)&(WAITING|OUTSTANDING))) {
        if (!--tries || us()>=end) { reason=4; return 0; }
    }
    wr(DEBUG,DMA_RESET);
    tries=100000;
    // RESET is write-only/self-clearing: confirm the observable idle state.
    while (rd(CB) || (rd(CS)&(ACTIVE|OUTSTANDING|(1u<<24)))) {
        if (!--tries || us()>=end) { reason=4; return 0; }
    }
    wr(ENABLE,(rd(ENABLE)&~(1u<<HA_DMA_CHANNEL))|old_enable);
    running=claimed=0;
    return 1;
}
int hdmiDmaPrepare(void)
{
    if (!hdmiDmaStop()) { return -1; }
    reason=0;
    mapping=(struct HdmiDmaMap){0};
    map(&image,sizeof(image),&mapping);
    reason=hdmiDmaValidateMap(&mapping,sizeof(image),0);
    if (reason) { return 0; }
    bus=mapping.bus; peripheral=mapping.peripheral;
    // Never reset or take over another producer's DMA channel, even if paused.
    if ((rd(CS)&(ACTIVE|WAITING|ERROR|OUTSTANDING|(1u<<24))) || rd(CB)) { reason=2; return 0; }
    old_enable=rd(ENABLE)&(1u<<HA_DMA_CHANNEL);
    wr(ENABLE,rd(ENABLE)|(1u<<HA_DMA_CHANNEL)); claimed=1;
    for (unsigned frame=0;frame<HA_DMA_BLOCK_FRAMES;frame++) {
        for (unsigned ch=0;ch<2;ch++) { image.silence[frame*2+ch]=le(hdmiAudioSubframe(0,frame,ch)); }
    }
    for (unsigned i=0;i<HA_DMA_BLOCKS;i++) {
        for (unsigned j=0;j<HA_DMA_BLOCK_FRAMES*2;j++) { image.pcm[i][j]=image.silence[j]; }
        uint32_t* a=image.cb[2*i]; uint32_t* b=image.cb[2*i+1];
        for (unsigned j=0;j<8;j++) { a[j]=b[j]=0; }
        // Original descriptor packing from the documented DMA4 field layout.
        // Single 32-bit beats; destination DREQ 10 paces HDMI0 MAI_DATA writes.
        uint64_t pcm=address(image.pcm[i]),silence=address(image.silence);
        a[0]=le(TI_WAIT|TI_DREQ|(10u<<9));
        a[1]=le((uint32_t)pcm); a[2]=le((uint32_t)(pcm>>32)|ADDRESS_INC);
        a[3]=le((uint32_t)peripheral); a[4]=le((uint32_t)(peripheral>>32));
        a[5]=le(BLOCK_BYTES); a[6]=le((uint32_t)(address(b)>>5));
        // DMA itself replaces the consumed block with IEC958-encoded silence.
        // A CPU stall lasting multiple laps therefore cannot replay stale PCM.
        b[0]=le(TI_WAIT);
        b[1]=le((uint32_t)silence); b[2]=le((uint32_t)(silence>>32)|ADDRESS_INC);
        b[3]=le((uint32_t)pcm); b[4]=le((uint32_t)(pcm>>32)|ADDRESS_INC);
        b[5]=le(BLOCK_BYTES); b[6]=le((uint32_t)(address(image.cb[(2*i+2)%(HA_DMA_BLOCKS*2)])>>5));
    }
    clean(&image,sizeof(image));
    progress=(struct HdmiDmaProgress){.minimum=HA_DMA_TARGET};
    return 1;
}
static int pollProgress(void)
{
    if (!running || (rd(CS)&ERROR) || !(rd(CS)&ACTIVE) || (rd(DEBUG)&15)) { reason=3; return -1; }
    uint32_t cb1=0,cb2=0,lo=0,hi1=0,hi2=0;
    for (unsigned tries=0;tries<8;tries++) {
        cb1=rd(CB); hi1=rd(SOURCE_INFO)&255; lo=rd(SOURCE); hi2=rd(SOURCE_INFO)&255; cb2=rd(CB);
        if (cb1==cb2 && hi1==hi2) { break; }
    }
    if (cb1!=cb2 || hi1!=hi2) { return 2; } // Bounded retry across descriptor/4-GB boundaries.
    uint64_t cb_address=(uint64_t)cb1<<5,source=((uint64_t)hi1<<32)|lo;
    if (cb_address<bus || cb_address>=bus+sizeof(image.cb)) { reason=3; return -1; }
    unsigned index=(unsigned)(cb_address-bus)/32;
    uint64_t first=address(image.pcm[index/2]);
    // SOURCE and CB are sampled together. Do not combine a freshly loaded CB
    // with an old TXFR_LEN during the register-load transition. Source may
    // include small hardware prefetch; the publication guard covers it.
    if (!(index&1) && (source<first || source>first+BLOCK_BYTES || (source&3))) { return 2; }
    unsigned position=((index/2)*HA_DMA_BLOCK_FRAMES+
                        ((index&1)?HA_DMA_BLOCK_FRAMES:(source-first)/8))%HA_DMA_FRAMES;
    unsigned starved=hdmiDmaProgress(&progress,position,us());
    return (int)starved;
}

static int fill(void (*render)(uint32_t*,unsigned))
{
    for (unsigned budget=running ? 5u : HA_DMA_BLOCKS; budget && progress.produced-progress.consumed < HA_DMA_TARGET; budget--) {
        unsigned slot=(unsigned)(progress.produced/HA_DMA_BLOCK_FRAMES)%HA_DMA_BLOCKS;
        uint32_t staging[HA_DMA_BLOCK_FRAMES*2];
        render(staging,HA_DMA_BLOCK_FRAMES);
        if (running) {
            int status=pollProgress();
            if (status) { return status==2?1:status; }
            // Rendering can itself be delayed. Never publish into a block that
            // DMA could be reading/clearing; abandon it and resync instead.
            if (progress.lead<HA_DMA_BLOCK_FRAMES*2) {
                progress.produced=(progress.consumed/HA_DMA_BLOCK_FRAMES+3)*HA_DMA_BLOCK_FRAMES;
                progress.lead=0; progress.minimum=0; return 1;
            }
        }
        for (unsigned i=0;i<HA_DMA_BLOCK_FRAMES*2;i++) { image.pcm[slot][i]=le(staging[i]); }
        clean(image.pcm[slot],BLOCK_BYTES);
        progress.produced+=HA_DMA_BLOCK_FRAMES;
    }
    progress.lead=(unsigned)(progress.produced-progress.consumed);
    return 0;
}
void hdmiDmaBegin(void (*render)(uint32_t*,unsigned))
{
    (void)fill(render);
    progress.last_us=us();
    wr(CB,(uint32_t)(address(image.cb)>>5));
    wr(CS,(8u<<16)|(15u<<20)|(1u<<28)|(3u<<8)|ACTIVE); running=1;
}
int hdmiDmaService(void (*render)(uint32_t*,unsigned))
{
    int status=pollProgress();
    if (status) { return status==2?0:status; }
    if (progress.lead<HA_DMA_LOW) { return fill(render); }
    return 0;
}
unsigned hdmiDmaNeedsRender(unsigned threshold)
{
    uint64_t elapsed=us()-progress.last_us;
    if (!running || elapsed>=64000) { return 1; }
    uint64_t drained=(elapsed*48+999)/1000;
    return drained>=progress.lead || progress.lead-drained<threshold;
}
unsigned hdmiDmaLead(unsigned* minimum) { *minimum=progress.minimum; return progress.lead; }
unsigned hdmiDmaReason(void) { return reason; }
uint64_t hdmiDmaConsumed(void) { return progress.consumed*2; }
void hdmiDmaDiagnostics(uint32_t state[HA_DMA_DIAG_WORDS])
{
    state[0]=HA_DMA_CHANNEL; state[1]=40;
    state[2]=(uint32_t)(mapping.physical>>32); state[3]=(uint32_t)mapping.physical;
    state[4]=mapping.mask;
    state[5]=hdmiDmaValidateMap(&mapping,sizeof(image),1); state[6]=mapping.legacy_mask;
    state[7]=(uint32_t)(mapping.bus>>32); state[8]=(uint32_t)mapping.bus;
    state[9]=(uint32_t)(mapping.registers>>32); state[10]=(uint32_t)mapping.registers;
}

#else
int hdmiDmaPrepare(void) { return 0; }
void hdmiDmaBegin(void (*render)(uint32_t*,unsigned)) { (void)render; }
int hdmiDmaStop(void) { return 1; }
int hdmiDmaService(void (*render)(uint32_t*,unsigned)) { (void)render; return -1; }
unsigned hdmiDmaNeedsRender(unsigned threshold) { (void)threshold; return 1; }
unsigned hdmiDmaLead(unsigned* minimum) { *minimum=0; return 0; }
unsigned hdmiDmaReason(void) { return 5; }
void hdmiDmaDiagnostics(uint32_t state[HA_DMA_DIAG_WORDS]) { for (unsigned i=0;i<HA_DMA_DIAG_WORDS;i++) { state[i]=0; } }
uint64_t hdmiDmaConsumed(void) { return 0; }
#endif
#endif
