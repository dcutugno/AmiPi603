/* MPL-2.0. Actual Paula worker + actual stage-B sink, simulated bus/MMIO only. */
#define main hdmiBaselineMain
#define hdmiTestWrite baselineWrite
#include "../hdmi-audio/driver_test.c"
#undef main
#undef hdmiTestWrite
#include "paula_hdmi.h"
#include "paula_model.h"
static uint8_t physical[PAULA_CHIP_BYTES];
static unsigned output_check, output_count, heard, snapshot_race, capture_calls;
static uint32_t ps[PAULA_STATE_WORDS];
void hdmiTestWrite(unsigned reg, uint32_t value)
{
    baselineWrite(reg, value);
    if (reg == HA_DATA && output_check) {
        int16_t sample = (int16_t)(value >> 12);
        if (output_count++ & 1) { assert(sample == 0); }
        else if (sample) { assert(sample > 0 && sample <= 0x55 * 128); heard++; }
    }
}
uint64_t paulaTestTicks(void) { return now; }
uint64_t paulaTestFrequency(void) { return 1000000; }
unsigned paulaTestCore(void) { return core; }
static unsigned bus_fail;
static unsigned seed_dmacon, seed_calls, seed_cia = 2, cia_seed_calls;
unsigned psPaulaSeedCia(void) { cia_seed_calls++; if (bus_fail==1) { return 0; } paulaHdmiObserve(0xbfe001, seed_cia, 1); return 1; }
unsigned psPaulaSeedDmacon(void) { seed_calls++; paulaHdmiObserve(0xdff096, 0x8000 | (seed_dmacon & 0x020f), 2); return 1; }
static unsigned bus_ready=1;
unsigned psPaulaBusReady(void) { return bus_ready; }
void psPaulaBusState(uint32_t state[4]) { state[0]=bus_ready; state[1]=state[2]=state[3]=0; }
unsigned psPaulaCapture(unsigned on) { capture_calls++; paulaHdmiCapture(on); return 1; }
unsigned psPaulaSnapshot(uint32_t address, unsigned words)
{
    if (bus_fail==2) { return 0; }
    assert(words == 16 && address + words*4 <= PAULA_CHIP_BYTES);
    for (unsigned i = 0; i < words; i++, address += 4) {
        unsigned v = ((unsigned)physical[address]<<24) | ((unsigned)physical[address+1]<<16) |
                     ((unsigned)physical[address+2]<<8) | physical[address+3];
        paulaHdmiObserve(address, v, 4); now += 2;
        if (snapshot_race && address == 0x100) {
            // CPU write ordered after this snapshot read must win in shadow.
            memset(physical+address, 0x55, 4);
            paulaHdmiObserve(address, 0x55555555, 4);
        }
    }
    return words;
}
static void service(void) { paulaHdmiService(); fifo_space = 32; hdmiAudioService(); }
static void pcmd(unsigned c) { paulaHdmiCommand(c, ps); }
static void off(void)
{
    output_check = 0; pcmd(0);
    for (unsigned i = 0; i < 5; i++) { now += 10; service(); }
    pcmd(2); assert(ps[2] == 0);
}
static void start(void)
{
    pcmd(1); assert(ps[2] == 1 && ps[1] == 0);
    for (unsigned i = 0; i < 33000; i++) {
        service(); pcmd(2);
        if (ps[2] != 1) { break; }
    }
    assert(ps[2] == 5 && ps[1] == 0 && ps[13] == PAULA_CHIP_BYTES && ps[14] == 524288);
    assert(ps[7] == ps[6] && !ps[8] && !ps[17] && ps[72] == !(seed_cia & 2));
    for (unsigned ch = 0; ch < 4; ch++) { assert(ps[37 + ch*11] == 0); }
    now+=62000;
    for (unsigned i=0;i<4;i++) { service(); }
    pcmd(2); assert(ps[2]==2 && !ps[10]);
}
int main(void)
{
    hdmiBaselineMain();
    bus_ready=0; unsigned saved_reads=reads,saved_writes=writes;
    pcmd(1); assert(ps[1]==11 && !ps[2] && !seed_calls && !cia_seed_calls && !capture_calls);
    for (unsigned i=0;i<100;i++) { service(); }
    assert(reads==saved_reads && writes==saved_writes && !capture_calls);
    bus_ready=1;
    puts("PASS manual early enable: not-ready, no capture/seeds/snapshot/HDMI writes, service remains responsive");
    core = 3; pcmd(1); assert(ps[1] == 1); core = 2;
    enable(); pcmd(1); assert(ps[1] == 106 && ps[2] == 0); command(0); hdmiAudioService();
    snapshot_race = 1; start(); snapshot_race = 0;
    assert(ps[6] == 524291 && seed_calls == 1 && cia_seed_calls == 1); printf("PASS ordered snapshot: %u reads, simulated cost=%u us; CPU write after read retained\n", ps[14], ps[16]);
    // Tone cannot steal a live copy; state remains readable.
    command(1); assert(state[1] == 6); command(0); assert(state[1] == 6); command(2); assert(state[3]);
    unsigned gen = ps[22]; pcmd(1); assert(ps[22] == gen); // idempotent on
    core = 3; // same producer API used by PPC; never render on core 3
    paulaHdmiObserve(0xdff29e, 0, 4); // mirrored ADKCON/LCH straddling long
    paulaHdmiObserve(0xdff2a2, 0x100, 2);
    paulaHdmiObserve(0xdff0a4, 2, 2); paulaHdmiObserve(0xdff0a6, 428, 2);
    paulaHdmiObserve(0xdff0a8, 64, 2); paulaHdmiObserve(0xdff094, 0x8201, 4); // second half touches DMACON
    core = 2;
    output_check = 1; output_count = 0;
    for (unsigned i = 0; i < 3000; i++) { now += 334; service(); }
    pcmd(2); assert(ps[2] == 2 && heard > 10000 && !ps[8] && !ps[9] && !ps[20]);
    assert(ps[38] == 31 && ps[25] > 47000 && ps[29] == 1);
    puts("PASS real sink PCM/stereo, PPC event producer, channel setup, tone exclusion, idempotent on, no late events");
    // Many ring wraps happened in the 2 MB snapshot. Force full without consumer.
    for (unsigned i = 0; i < PAULA_EVENTS + 3; i++) { paulaHdmiObserve(0x100, i, 4); }
    output_check = 0; service(); pcmd(2); assert(ps[2] == 4 && ps[1] == 4 && ps[8] == 3);
    for (unsigned i = 0; i < 5; i++) { service(); }
    unsigned idle_reads = reads, idle_writes = writes, idle_captures = capture_calls;
    for (unsigned i = 0; i < 100; i++) { service(); }
    assert(reads == idle_reads && writes == idle_writes && capture_calls == idle_captures);
    off(); pcmd(2); assert(ps[8] == 3); // evidence survives off
    start(); assert(ps[22] == gen+1 && !ps[8]);
    paulaHdmiReset(); service(); pcmd(2); assert(ps[2] == 4 && ps[1] == 7); off();
    start(); hdmiAudioModeBegin(); hdmiAudioModeEnd(); now+=1000; service(); pcmd(2);
    assert(ps[2] == 5 && !ps[1]);
    now+=50000;
    for (unsigned i=0;i<100;i++) { now+=1000; service(); pcmd(2); if (ps[2]==2) { break; } }
    assert(ps[2]==2 && !ps[1] && ps[90]==1); off();
    // A real FIFO error must stop the copy rather than silently accumulate lag.
    start(); regs[HA_CTL/4] |= 2; service(); now+=1000; service(); pcmd(2);
    assert(ps[2] == 4 && ps[1] == 10 && ps[12] == 2); off();
    // Polled FIFO starvation resyncs without faulting, including pending writes.
    start();
    paulaHdmiObserve(0xdff0a0,0,2); paulaHdmiObserve(0xdff0a2,0x100,2);
    paulaHdmiObserve(0xdff0a4,2,2); paulaHdmiObserve(0xdff0a6,428,2);
    paulaHdmiObserve(0xdff0a8,64,2); paulaHdmiObserve(0xdff096,0x8201,2);
    for (unsigned i=0;i<300;i++) { now+=334; service(); }
    pcmd(2); assert(ps[17]==1 && ps[29]);
    now += 100000;
    paulaHdmiObserve(0xdff0a8,17,2);
    regs[HA_CTL/4] |= 0x8004; service(); now+=1000; service(); pcmd(2);
    assert(ps[2] == 2 && !ps[1] && ps[11] == 1 && !ps[12] && ps[77] == 1);
    for (unsigned i=0;i<100;i++) { now+=334; service(); }
    pcmd(2); assert(ps[2]==2 && ps[35]==17 && !ps[20] && ps[17]==1 && ps[29]); off();
    puts("PASS underrun recovery: running, one recovery, active DMA/resync count and pending VOL retained, no late-event fault");
    // DMAEN set by the system before the copy listened: seeded from DMACONR, a later channel-only
    // enable (what AHI paula.audio writes) must start the channel.
    seed_dmacon = 0x0200; start();
    core = 3;
    paulaHdmiObserve(0xdff0a0, 0, 2); paulaHdmiObserve(0xdff0a2, 0x100, 2);
    paulaHdmiObserve(0xdff0a4, 2, 2); paulaHdmiObserve(0xdff0a6, 428, 2); paulaHdmiObserve(0xdff0a8, 64, 2);
    paulaHdmiObserve(0xdff096, 0x8001, 2);
    core = 2;
    for (unsigned i = 0; i < 1000; i++) { now += 334; service(); } // past the 100 ms HDMI start handshake
    pcmd(2); assert(ps[2] == 2 && ps[29] == 1);
    off(); seed_dmacon = 0;
    puts("PASS DMACONR seed: DMAEN set before the copy started, channel-only enable plays");
    seed_cia = 0; start(); assert(ps[72] == 1); // filter already on before listening
    paulaHdmiObserve(0xbfe001, 0xff, 1);
    for (unsigned i = 0; i < 250; i++) { now += 334; service(); }
    pcmd(2); assert(ps[72] == 0);
    paulaHdmiObserve(0xbfe001, 0xfd, 1);
    for (unsigned i = 0; i < 250; i++) { now += 334; service(); }
    pcmd(2); assert(ps[72] == 1);
    unsigned observed = ps[6]; paulaHdmiObserve(0xbfe101, 0, 1); paulaHdmiObserve(0xbfe001, 2, 2);
    pcmd(2); assert(ps[6] == observed && ps[72] == 1); off(); seed_cia = 2;
    puts("PASS CIA-A seed and observed PRA bytes: active-low LED, unrelated CIA/word accesses ignored");
    for (bus_fail=1;bus_fail<=2;bus_fail++) {
        pcmd(1); assert(ps[2]==1);
        for (unsigned i=0;i<5;i++) { service(); }
        pcmd(2); assert(ps[2]==4 && ps[1]==12 && !ps[14]); off();
    }
    bus_fail=0;
    puts("PASS failed CIA seed or snapshot returns bus-access fault; off/service remain responsive");
    enable(); command(0); hdmiAudioService(); // reservation was released
    unsigned before_reads = reads, before_writes = writes;
    for (unsigned i = 0; i < 100; i++) { paulaHdmiObserve(0x100, 1, 4); paulaHdmiService(); hdmiAudioService(); }
    assert(reads == before_reads && writes == before_writes);
    puts("PASS ring wrap/overflow mute, off/on generation recovery, reset/mode mute, ownership release, OFF zero MMIO");
    return 0;
}
