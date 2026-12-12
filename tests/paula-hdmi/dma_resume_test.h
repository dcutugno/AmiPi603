/* MPL-2.0. Actual Paula worker/model and actual DMA4 sink, fake bus/clock/MMIO.
 * Included by dma_test.c to execute the real descriptors with its fake engine. */
#include "paula_hdmi.h"
#include "paula_model.h"
static uint32_t ps[PAULA_STATE_WORDS];
static unsigned captures, snapshot_total;
uint64_t paulaTestTicks(void) { return now; }
uint64_t paulaTestFrequency(void) { return 1000000; }
unsigned paulaTestCore(void) { return core; }
static unsigned bus_ready=0;
unsigned psPaulaBusReady(void) { return bus_ready; }
void psPaulaBusState(uint32_t state[4]) { state[0]=bus_ready; state[1]=state[2]=state[3]=0; }
unsigned psPaulaCapture(unsigned on) { captures++; paulaHdmiCapture(on); return 1; }
unsigned psPaulaSeedDmacon(void) { paulaHdmiObserve(0xdff096,0x8200,2); return 1; }
unsigned psPaulaSeedCia(void) { paulaHdmiObserve(0xbfe001,2,1); return 1; }
unsigned psPaulaSnapshot(uint32_t address,unsigned words) {
    snapshot_total+=words;
    for (unsigned i=0;i<words;i++) { paulaHdmiObserve(address+i*4,0x55555555,4); }
    return words;
}
static void serviceCopy(unsigned ms) {
    for (unsigned i=0;i<ms;i++) { advance(1); paulaHdmiService(); hdmiAudioService(); }
}
static void copyState(void) { paulaHdmiCommand(2,ps); }
int main(int argc,char** argv)
{
    (void)argv;
#if !PPC_PAULA_HDMI_AUTOSTART
    (void)argc; dmaBaselineMain();
#endif
    available=1; mapDefaults();
    regs[HA_RAM_CFG/4]=0x10005; regs[HA_HOTPLUG/4]=1; clockMode(148500000);
#if PPC_PAULA_HDMI_AUTOSTART
    // No autostart until a real display init completion; no bus traffic before it.
    serviceCopy(100); assert(!captures && !snapshot_total);
    if (argc>1) { paulaHdmiCommand(0,ps); }
    hdmiAudioModeBegin(); hdmiAudioModeEnd(); serviceCopy(1200);
    assert(!snapshot_total); // Firmware logo/HDMI is not bus readiness.
    bus_ready=1; serviceCopy(1200); assert(!snapshot_total); // Nor is bus alone guest RTG.
    paulaHdmiGuestDisplay(1); serviceCopy(500); assert(!snapshot_total);
    paulaHdmiGuestDisplay(0); serviceCopy(10);
    paulaHdmiGuestDisplay(1); serviceCopy(500); assert(!snapshot_total);
    if (argc==1) { serviceCopy(600); }
    puts("PASS autostart waits for bus ready AND guest RTG AND one-second delay; readiness loss resets delay");
    if (argc>1) {
        serviceCopy(500); assert(!snapshot_total); copyState(); assert(!ps[2]);
        puts("PASS boot autostart cancelled by explicit off before RTG ready"); return 0;
    }
#else
    bus_ready=1; paulaHdmiCommand(1,ps);
#endif
    for (unsigned i=0;i<33000;i++) {
        paulaHdmiService(); hdmiAudioService(); copyState();
        if (ps[2]!=1) { break; }
    }
    assert(ps[2]==5 && !ps[1] && snapshot_total==524288 && captures==1);
    assert(!(dr[0xc00/4]&1)); // No DMA silence ring while snapshot/history is incomplete.
    paulaHdmiObserve(0xdff0a0,0,2); paulaHdmiObserve(0xdff0a2,0x100,2);
    paulaHdmiObserve(0xdff0a4,2,2); paulaHdmiObserve(0xdff0a6,428,2);
    paulaHdmiObserve(0xdff0a8,64,2); paulaHdmiObserve(0xdff096,0x8001,2);
    serviceCopy(61); assert(!(dr[0xc00/4]&1));
    serviceCopy(5); copyState(); assert(ps[2]==2 && ps[74] && !ps[10]);
    serviceCopy(100); copyState(); assert(!ps[10] && !ps[11] && !ps[12] && ps[17]==1);
    // Real Paula renderer (not the constant test producer) under CPU work bursts.
    const unsigned work_ms[]={3,7,12,4,9};
    for (unsigned i=0;i<200;i++) {
        advance(work_ms[i%5]); paulaHdmiService(); hdmiAudioService();
    }
    audioPerfReset();
    for (unsigned i=0;i<500;i++) { advance(1); hdmiAudioYield(); }
    copyState();
    assert(!ps[8] && !ps[10] && !ps[11] && !ps[12] && !ps[20] && ps[125]<=26);
    printf("PASS actual Paula/DMA under V3D work: 1.4 s bursts + 0.5 s yields, %u emergency services, zero shortages/underruns/late events\n",ps[125]);
    unsigned gen=ps[22],frames=ps[25],words=ps[36];
    puts("PASS DMA4 startup: snapshot + 62-ms history gate, zero PCM shortages and FIFO underruns");
    const unsigned modes[]={25175000,40000000,148500000};
    for (unsigned m=0;m<3;m++) {
        hdmiAudioModeBegin(); clockMode(modes[m]);
        paulaHdmiObserve(0xdff0a8,32+m,2);
        serviceCopy(80); copyState();
        assert(ps[2]==5 && !ps[1] && ps[25]>frames && ps[36]>words);
        hdmiAudioModeEnd(); serviceCopy(30);
        // Restart the debounce with another display transaction, before 50 ms.
        hdmiAudioModeBegin(); hdmiAudioModeEnd(); serviceCopy(45); copyState(); assert(ps[2]==5);
        serviceCopy(60); copyState(); command(2);
        assert(ps[2]==2 && !ps[1] && ps[90]==m+1 && state[5]==modes[m]);
        assert(ps[22]==gen && captures==1 && snapshot_total==524288 && ps[17]==1 && ps[35]==32+m);
        assert(!ps[8] && !ps[10] && !ps[11] && !ps[12] && !ps[20]);
        frames=ps[25]; words=ps[36];
    }
    regs[HA_HOTPLUG/4]=0; serviceCopy(300);
    paulaHdmiObserve(0xdff0a8,17,2); serviceCopy(100); copyState();
    assert(ps[2]==5 && !ps[1] && ps[25]>frames && ps[35]==17);
    regs[HA_HOTPLUG/4]=1; serviceCopy(120); copyState();
    assert(ps[2]==2 && ps[90]==4 && !ps[10] && !ps[11] && !ps[12] && !ps[20]);
    assert(captures==1 && snapshot_total==524288 && ps[22]==gen && ps[17]==1);
    puts("PASS DMA4 repeated mode changes, debounce reset, and link loss/return: 4 auto restarts, model/observer/generation preserved, no resnapshot or shortages");
    frames=ps[25]; hdmiAudioModeBegin(); clockMode(65000000);
    paulaHdmiObserve(0xdff0a8,23,2);
    // A long V3D task may only enter the audio yield hook, not the housekeeper.
    for (unsigned i=0;i<300;i++) { advance(1); hdmiAudioYield(); }
    copyState(); assert(ps[25]>frames && ps[35]==23);
    hdmiAudioModeEnd();
    for (unsigned i=0;i<120;i++) { advance(1); hdmiAudioYield(); }
    serviceCopy(1); copyState();
    assert(ps[2]==2 && ps[90]==5 && !ps[10] && !ps[11] && !ps[12] && !ps[20]);
    assert(snapshot_total==524288 && captures==1 && ps[22]==gen && ps[17]==1);
    puts("PASS V3D-only yield during 300-ms display outage: model advances, fifth automatic DMA restart, zero shortages/underruns");
    paulaHdmiCommand(0,ps); serviceCopy(10); copyState(); assert(!ps[2]);
    unsigned saved_captures=captures;
    hdmiAudioModeBegin(); hdmiAudioModeEnd(); serviceCopy(300); copyState();
    assert(!ps[2] && captures==saved_captures && snapshot_total==524288);
    puts("PASS explicit off cancels automatic resume/autostart");
    return 0;
}
