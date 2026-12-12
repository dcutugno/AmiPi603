/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * See http://mozilla.org/MPL/2.0/. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hdmi_audio.h"
#include "hdmi_audio_regs.h"

static uint32_t regs[0x20100/4], state[HDMI_AUDIO_STATE_WORDS];
static unsigned core=2, platform=1, reads, writes, data_writes, fifo_space=32, handshake=1;
static uint64_t now;
static unsigned mai_busy, config_writes;
uint32_t hdmiTestRead(unsigned reg)
{
    assert(reg/4<sizeof(regs)/sizeof(*regs)); reads++;
    if(reg==HA_CTL) { return regs[reg/4] | (fifo_space?0:HA_FULL) | (mai_busy?HA_BUSY:0); }
    return regs[reg/4];
}
void hdmiTestWrite(unsigned reg, uint32_t value)
{
    // Reject ANY video/timing/PLL/general packet changes. PHY bit 4 only.
    switch(reg) {
        case HA_PHY_POWER: assert(!((value^regs[reg/4])&~16u)); break;
        case HA_RAM_CFG: assert(!((value^regs[reg/4])&~HA_AUDIO_BIT)); break;
        case HA_MAP: case HA_CONFIG: case HA_PACKET: case HA_CRP:
        case HA_CTS0: case HA_CTS1: case HA_CTL: case HA_THR: case HA_FMT:
        case HA_DATA: case HA_SMP: break;
        default: assert(reg>=HA_RAM_AUDIO && reg<=HA_RAM_AUDIO+32); break;
    }
    if (reg != HA_CTL && reg != HA_RAM_CFG && reg != HA_PHY_POWER && reg != HA_DATA) {
        assert(!mai_busy && !(regs[HA_RAM_STATUS/4] & HA_AUDIO_BIT));
        config_writes++;
    }
    if (reg == HA_CTL && (value & (HA_RESET | HA_FLUSH))) {
        assert(!mai_busy && !(regs[HA_RAM_STATUS/4] & HA_AUDIO_BIT));
    }
    writes++;
    if(reg==HA_DATA) { assert(fifo_space); fifo_space--; data_writes++; return; }
    if(reg==HA_CTL) {
        uint32_t old=regs[reg/4];
        value = (value & ~(HA_RESET|HA_FLUSH|HA_ERRORS|HA_EMPTY|HA_FULL)) |
                (old & HA_ERRORS & ~value);
    }
    regs[reg/4]=value;
    if(reg==HA_RAM_CFG && handshake) { regs[HA_RAM_STATUS/4]=value&HA_AUDIO_BIT; }
}
uint64_t hdmiTestUs(void) { return now; }
unsigned hdmiTestCore(void) { return core; }
int hdmiTestPlatform(void) { return platform; }
#ifndef HDMI_DMA_TEST
uint32_t hdmiDmaTestRead(unsigned r) { (void)r; assert(0); return 0; }
void hdmiDmaTestWrite(unsigned r,uint32_t v) { (void)r; (void)v; assert(0); }
struct HdmiDmaMap;
void hdmiDmaTestMap(void* p,unsigned n,struct HdmiDmaMap* b) { (void)p; (void)n; (void)b; }
void hdmiDmaTestClean(void* p,unsigned n) { (void)p; (void)n; assert(0); }
#endif
static void command(unsigned c) { hdmiAudioCommand(c,state); }
static void clockMode(unsigned hz)
{
    unsigned div=(3000000000ULL+10ULL*hz-1)/(10ULL*hz);
    regs[HA_RM_OFFSET/4]=0x80000000u | ((uint64_t)hz*10*div*(1u<<21))/54000000;
    regs[HA_PHY_DIV/4]=div<<8; regs[HA_RM_FORMAT/4]=2u<<24;
    regs[HA_PHY_CTL0/4]=0x2060; regs[HA_PHY_CTL1/4]=0x2000; regs[HA_PHY_PDIV/4]=1;
}
static void enable(void)
{
    fifo_space=32;
    command(1); assert(!state[1] && state[2]==1);
    hdmiAudioService(); hdmiAudioService(); command(2);
    assert(state[2]==3 && state[3] && state[4]==48000);
}
static void takeoverTest(void)
{
    const unsigned config[] = {HA_PACKET, HA_CRP, HA_CTS0, HA_CTS1, HA_FMT, HA_SMP,
                               HA_THR, HA_MAP, HA_CONFIG, HA_PHY_POWER};
    for (unsigned action=1; action<=3; action+=2) {
        clockMode(148500000);
        for (unsigned i=0; i<10; i++) { regs[config[i]/4]=0x12340000u+17*i; }
        for (unsigned i=0; i<9; i++) { regs[(HA_RAM_AUDIO+4*i)/4]=0xabc00000u+i; }
        regs[HA_RAM_CFG/4]=0x10015; regs[HA_RAM_STATUS/4]=16;
        regs[HA_CTL/4]=0x11a8|HA_ERRORS; // Persistent fields + enable + W1C status.
        mai_busy=1; handshake=0; fifo_space=32;
        unsigned before=writes;
        command(2); assert(writes==before);
        assert(state[HA_STATE_LIVE+HA_RAW_CTL] & HA_ENABLE);
        assert(state[HA_STATE_LIVE+HA_RAW_RAM_CFG]==0x10015);
        assert(state[HA_STATE_LIVE+HA_RAW_CTS0]==regs[HA_CTS0/4]);
        assert(state[HA_STATE_LIVE+HA_RAW_RAM_AUDIO+8]==0xabc00008);
        assert(state[HA_STATE_LIVE_PIXEL]==148500000);
        uint32_t original[HDMI_AUDIO_RAW_WORDS];
        memcpy(original,state+HA_STATE_LIVE,sizeof(original));
        unsigned before_config=config_writes;
        command(action);
        assert(!state[1] && state[2]==1 && state[HA_STATE_TAKEOVER]==1 && state[HA_STATE_OWNED]==1);
        assert(state[HA_STATE_SAVED_VALID]==1 && state[HA_STATE_SAVED_PRESENT]==1);
        assert(!memcmp(original,state+HA_STATE_SAVED,sizeof(original)));
        assert(config_writes==before_config);
        command(1); command(3); // Repetition cannot replace the firmware snapshot.
        assert(!memcmp(original,state+HA_STATE_SAVED,sizeof(original)));
        hdmiAudioService(); assert(config_writes==before_config);
        mai_busy=0; hdmiAudioService(); assert(config_writes==before_config); // Packet still active.
        mai_busy=1; regs[HA_RAM_STATUS/4]=0;
        hdmiAudioService(); assert(config_writes==before_config); // MAI still busy.
        mai_busy=0; hdmiAudioService(); command(2); assert(state[2]==2);
        regs[HA_RAM_STATUS/4]=16; handshake=1;
        hdmiAudioService(); command(2); assert(state[2]==3 && state[3]);
        assert(state[HA_STATE_LIVE+HA_RAW_CRP]==0x01001800);
        assert(state[HA_STATE_LIVE+HA_RAW_CTS0]==148500);
        assert(!memcmp(original,state+HA_STATE_SAVED,sizeof(original)));
        // Other packet/PHY bits changed independently must survive audio restore.
        regs[HA_RAM_CFG/4] ^= 0x80; regs[HA_PHY_POWER/4] ^= 0x400;
        uint32_t current_phy=regs[HA_PHY_POWER/4];
        before_config=config_writes;
        mai_busy=1; handshake=0;
        command(0); assert(state[2]==4 && !state[3]);
        command(3); assert(state[1]==8); // Stop is still in progress.
        hdmiAudioService(); assert(config_writes==before_config);
        if (action == 3) {
            now+=100001; hdmiAudioService(); command(2);
            assert(state[1]==7 && state[HA_STATE_RESTORE]==HA_RESTORE_TIMEOUT);
            assert(state[HA_STATE_SAVED_VALID] && state[HA_STATE_OWNED]);
            assert(!memcmp(original,state+HA_STATE_SAVED,sizeof(original)));
            assert(config_writes==before_config);
            command(0); assert(state[2]==4); // Retry off after a shutdown timeout.
        }
        mai_busy=0; regs[HA_RAM_STATUS/4]=0; handshake=1;
        hdmiAudioService(); command(2);
        assert(state[2]==0 && state[HA_STATE_RESTORE]==HA_RESTORE_NO_PRODUCER);
        assert(!state[HA_STATE_SAVED_VALID] && !state[HA_STATE_OWNED]);
        assert(!memcmp(original,state+HA_STATE_SAVED,sizeof(original)));
        for (unsigned i=HA_RAW_PACKET; i<=HA_RAW_CONFIG; i++) {
            assert(state[HA_STATE_LIVE+i]==original[i]);
        }
        for (unsigned i=HA_RAW_RAM_AUDIO; i<HDMI_AUDIO_RAW_WORDS; i++) {
            assert(state[HA_STATE_LIVE+i]==original[i]);
        }
        assert(regs[HA_CTL/4]==(original[HA_RAW_CTL]&HA_CTL_SETTINGS));
        assert(regs[HA_RAM_CFG/4]==((original[HA_RAW_RAM_CFG]^0x80)&~16u));
        assert(regs[HA_PHY_POWER/4]==((current_phy&~16u)|(original[HA_RAW_PHY_POWER]&16)));
        before=writes; command(0); hdmiAudioService(); assert(writes==before);
    }
    // Timeout must retain the original baseline and refuse to resnapshot it.
    regs[HA_CTL/4]=HA_RUN; regs[HA_RAM_CFG/4]|=16; regs[HA_RAM_STATUS/4]=16;
    handshake=0; mai_busy=1;
    unsigned before_config=config_writes;
    command(3); assert(!state[1]);
    uint32_t original[HDMI_AUDIO_RAW_WORDS];
    memcpy(original,state+HA_STATE_SAVED,sizeof(original));
    now+=100001; hdmiAudioService(); command(2);
    assert(state[1]==7 && !state[2] && state[HA_STATE_SAVED_VALID] && state[HA_STATE_OWNED]);
    assert(state[HA_STATE_RESTORE]==HA_RESTORE_TIMEOUT && config_writes==before_config);
    command(1); assert(state[1]==8 && !memcmp(original,state+HA_STATE_SAVED,sizeof(original)));
    command(0); assert(state[2]==4); // Retry restoration, without replaying on/takeover.
    mai_busy=0; handshake=1; regs[HA_RAM_STATUS/4]=0;
    hdmiAudioService(); command(2);
    assert(state[HA_STATE_RESTORE]==HA_RESTORE_NO_PRODUCER && !(regs[HA_CTL/4]&HA_ENABLE));
    assert(!memcmp(original,state+HA_STATE_SAVED,sizeof(original)));
    // A real mode change invalidates the old snapshot. Off must not replay it.
    enable(); hdmiAudioModeBegin();
    unsigned before=reads+writes; command(2);
    assert(state[HA_STATE_LIVE_STATUS]==3 && reads+writes==before);
    regs[HA_PACKET/4]=0x76543210; hdmiAudioModeEnd();
    before=writes; command(0); hdmiAudioService();
    assert(writes==before && regs[HA_PACKET/4]==0x76543210);
    assert(!state[HA_STATE_SAVED_VALID] && state[HA_STATE_RESTORE]==HA_RESTORE_MODE_CHANGED);
    puts("PASS takeover via on and takeover: live raw snapshots, both stop handshakes, idempotency,");
    puts("     full configuration restore with audio disabled, W1C/status exclusion, unrelated bits preserved,");
    puts("     timeout reservation/retry and mode-change snapshot invalidation");
}
int main(void)
{
    for(unsigned i=0;i<100;i++) { hdmiAudioService(); }
    assert(!reads && !writes);
    command(2); assert(state[0]==5 && HDMI_AUDIO_STATE_WORDS==92 && state[HA_STATE_LIVE_STATUS]==1);
    assert(reads && !writes); // Explicit state is now read-only hardware inspection.
    unsigned initial_reads=reads;
    core=3; command(1); assert(state[1]==1); hdmiAudioService(); assert(reads==initial_reads && !writes); core=2;
    command(4); assert(state[1]==2);
    platform=0; command(1); assert(state[1]==3 && reads==initial_reads); platform=1;
    command(1); assert(state[1]==5 && !writes);
    regs[HA_RAM_CFG/4]=0x10005; regs[HA_HOTPLUG/4]=1;
    command(1); assert(state[1]==4 && !writes);
    // A firmware-owned engine must remain untouched if clock validation fails.
    regs[HA_CTL/4]=HA_ENABLE; regs[HA_RAM_CFG/4]|=16;
    unsigned no_writes=writes;
    command(3); assert(state[1]==4 && writes==no_writes);
    assert(state[HA_STATE_LIVE+HA_RAW_CTL]&HA_ENABLE);
    regs[HA_CTL/4]=0; regs[HA_RAM_CFG/4]&=~16u;
    clockMode(65000000);
    regs[HA_PHY_POWER/4]=0x411;
    enable(); assert(state[5]==65000000 && state[6]==6144 && state[7]==65000);
    assert(regs[HA_SMP/4]==2250u<<8 && regs[HA_FMT/4]==0x20900);
    assert(regs[HA_PACKET/4]==0x21002003 && regs[HA_MAP/4]==0x10);
    assert(regs[HA_RAM_AUDIO/4]==0x0a0184 && regs[(HA_RAM_AUDIO+4)/4]==0x0d1153);
    unsigned before=data_writes;
    for(unsigned i=0;i<50;i++) { hdmiAudioService(); }
    assert(data_writes==before); // FULL stops even single-word writes.
    fifo_space=1; hdmiAudioService(); assert(data_writes==before+1);
    fifo_space=1; hdmiAudioService(); assert(data_writes==before+2);
    core=3; fifo_space=32; before=data_writes; hdmiAudioService(); assert(data_writes==before); core=2;
    regs[HA_CTL/4]|=HA_EMPTY|4; hdmiAudioService(); hdmiAudioService(); command(2);
    assert(state[11]==1 && state[12]==0 && state[HA_STATE_RECOVERIES]==1 && !state[16]);
    assert(!(regs[HA_CTL/4] & HA_ERRORS));
    regs[HA_CTL/4]&=~(HA_EMPTY|4); hdmiAudioService();
    regs[HA_CTL/4]|=0x8000; hdmiAudioService(); command(2); assert(state[11]==2 && state[12]==0 && state[HA_STATE_RECOVERIES]==2);
    command(0); assert(!state[3] && state[2]==4); hdmiAudioService(); command(2);
    assert(!state[2] && regs[HA_RAM_CFG/4]==0x10005 && regs[HA_PHY_POWER/4]==0x411);
    before=reads+writes; for(unsigned i=0;i<50;i++) { hdmiAudioService(); }
    assert(reads+writes==before);
    before=writes; command(2); command(0); assert(writes==before);
    // Mode and link transitions retain requested ownership, debounce the new
    // pixel clock, and restart without another command. Off cancels the intent.
    enable();
    const unsigned modes[]={148500000,25175000,40000000};
    for (unsigned m=0;m<3;m++) {
        hdmiAudioModeBegin(); clockMode(modes[m]);
        before=reads+writes; hdmiAudioService(); assert(reads+writes==before);
        hdmiAudioModeEnd(); hdmiAudioService(); now+=49000; hdmiAudioService();
        command(2); assert(!state[3] && state[2]==5);
        now+=6000; hdmiAudioService(); hdmiAudioService(); hdmiAudioService(); command(2);
        assert(state[3] && !state[1] && state[5]==modes[m] && state[HA_STATE_AUTO_RESTARTS]==m+1);
        assert(state[6]==(m==1?6864u:6144u) && state[7]==(m==1?28125u:modes[m]/1000));
    }
    handshake=0; mai_busy=1; regs[HA_HOTPLUG/4]=0;
    hdmiAudioService(); hdmiAudioService(); command(2);
    assert(!state[3] && !state[1] && state[2]==4);
    before=config_writes; now+=1000000; hdmiAudioService(); command(2);
    assert(state[2]==4 && !state[1] && config_writes==before);
    regs[HA_HOTPLUG/4]=1; now+=5000; hdmiAudioService();
    mai_busy=0; handshake=1; regs[HA_RAM_STATUS/4]=0;
    hdmiAudioService(); hdmiAudioService();
    now+=50000; hdmiAudioService(); hdmiAudioService(); hdmiAudioService(); command(2);
    assert(state[3] && state[HA_STATE_AUTO_RESTARTS]==4);
    hdmiAudioModeBegin(); hdmiAudioModeEnd(); command(0);
    before=reads+writes; now+=100000; hdmiAudioService(); assert(reads+writes==before);
    enable(); command(0); hdmiAudioService();
    handshake=0; command(1); hdmiAudioService(); now+=100001; hdmiAudioService(); command(2);
    assert(state[1]==7 && !state[2] && !state[3] && !(regs[HA_CTL/4]&HA_ENABLE));
    before=reads+writes; hdmiAudioService(); assert(reads+writes==before);
    handshake=1; command(0); hdmiAudioService(); // Resolve timeout before the next test.
    takeoverTest();
    puts("PASS actual driver with fake MMIO: idle off has zero I/O; state is read-only; core-3 refusal; bounded FIFO feed;");
    puts("     formats, ownership, counters, mode clock reread, hotplug loss, timeout, video register isolation");
    return 0;
}
