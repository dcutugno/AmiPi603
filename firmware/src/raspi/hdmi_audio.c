/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#include "config.h"
#if (PPC_BOARD && PPC_HDMI_AUDIO) || defined(HDMI_AUDIO_HOST_TEST)
#include "hdmi_audio.h"
#include "hdmi_audio_regs.h"
#include "hdmi_audio_signal.h"
#include "hdmi_audio_dma.h"
#include "audio_perf.h"

#ifdef HDMI_AUDIO_HOST_TEST
uint32_t hdmiTestRead(unsigned reg);
void hdmiTestWrite(unsigned reg, uint32_t value);
uint64_t hdmiTestUs(void);
unsigned hdmiTestCore(void);
int hdmiTestPlatform(void);
#define readReg hdmiTestRead
#define writeReg hdmiTestWrite
#define nowUs hdmiTestUs
#define coreId hdmiTestCore
#define platformReady hdmiTestPlatform
#else
#include <stdbool.h>
#include "mmu.h"
#include "devicetree.h"
#define HDMI_VA UINT64_C(0xf2f00000)
static uint32_t littleEndian(uint32_t value)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap32(value);
#else
    return value;
#endif
}
static uint32_t readReg(unsigned reg)
{
    uint32_t value = littleEndian(*(volatile uint32_t*)(HDMI_VA + reg));
    __asm__ volatile("dmb oshld" ::: "memory");
    return value;
}
static void writeReg(unsigned reg, uint32_t value)
{
    __asm__ volatile("dmb oshst" ::: "memory");
    *(volatile uint32_t*)(HDMI_VA + reg) = littleEndian(value);
    __asm__ volatile("dsb oshst" ::: "memory");
}
static uint64_t nowUs(void)
{
    uint64_t ticks, frequency;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(ticks), "=r"(frequency));
    return frequency >= 1000000 ? ticks / (frequency / 1000000) : 0;
}
static unsigned coreId(void)
{
    uint64_t core;
    __asm__ volatile("mrs %0, MPIDR_EL1" : "=r"(core));
    return core & 255;
}
static int platformReady(void)
{
    of_node_t* root = dt_find_node("/");
    of_property_t* prop = root ? dt_find_property(root, "compatible") : 0;
    const char match[] = "brcm,bcm2711";
    int found = 0;
    if (prop && prop->op_value) {
        const char* text = prop->op_value;
        for (unsigned i = 0; i + sizeof(match) <= prop->op_length; i++) {
            unsigned j = 0;
            while (j < sizeof(match) && text[i + j] == match[j]) { j++; }
            if ((!i || !text[i - 1]) && j == sizeof(match)) { found = 1; }
        }
    }
    // Use existing Device peripheral mappings; no page tables/heap/DMA ownership.
    return found && mmu_virt2phys(HDMI_VA + HA_CTL) == 0xfef20010 &&
           mmu_virt2phys(HDMI_VA + HA_RAM_AUDIO) == 0xfef01b90 &&
           mmu_virt2phys(HDMI_VA + HA_PHY_POWER) == 0xfef00f04 &&
           mmu_virt2phys(HDMI_VA + HA_RAM_CFG) == 0xfef007bc;
}
#endif

// One owner (core 2). The short lock also excludes a core-0 display mailbox
// transaction. No lock is held across a wait, network call, or firmware call.
enum { OFF, WAIT_STOP, WAIT_START, RUNNING, STOPPING, WAIT_RESUME, WAIT_PCM };
static unsigned lock, mode_busy, phase, result, owned, enabled, service_pending;
static uint32_t pixel, acr_n, acr_cts, errors, last_ctl, last_ram, clock_regs[6];
static uint64_t deadline, stable_since, resume_poll, dma_fed_base;
static unsigned requested, restarting, auto_restarts, display_ready, stable_pixel, link_stop;
static unsigned start(unsigned resume);
static struct HdmiTone tone;
static struct HdmiRing ring;
static unsigned dma, recoveries, min_polled;
static uint64_t yield_us, service_us;
#if PPC_PAULA_HDMI
static void (*stream_pcm)(int16_t[2]);
static void (*stream_resync)(void);
static unsigned (*stream_ready)(void);
#endif
static const unsigned snapshot_regs[HDMI_AUDIO_RAW_WORDS] = {
    HA_CTL, HA_RAM_CFG, HA_RAM_STATUS, HA_PACKET, HA_CRP, HA_CTS0, HA_CTS1,
    HA_FMT, HA_SMP, HA_THR, HA_MAP, HA_CONFIG, HA_PHY_POWER,
    HA_RAM_AUDIO, HA_RAM_AUDIO + 4, HA_RAM_AUDIO + 8, HA_RAM_AUDIO + 12,
    HA_RAM_AUDIO + 16, HA_RAM_AUDIO + 20, HA_RAM_AUDIO + 24, HA_RAM_AUDIO + 28, HA_RAM_AUDIO + 32
};
static uint32_t saved[HDMI_AUDIO_RAW_WORDS];
static unsigned saved_present, saved_valid, takeover, restore_status;
static int tryLock(void) { return !__atomic_exchange_n(&lock, 1, __ATOMIC_ACQUIRE); }
static void unlock(void) { __atomic_store_n(&lock, 0, __ATOMIC_RELEASE); }

static void setPhase(unsigned value)
{
    phase = value;
    __atomic_store_n(&service_pending, value != OFF, __ATOMIC_RELEASE);
}

static void readSnapshot(uint32_t* values)
{
    // No FIFO DATA reads: it is a write port, not restorable configuration.
    for (unsigned i = 0; i < HDMI_AUDIO_RAW_WORDS; i++) { values[i] = readReg(snapshot_regs[i]); }
}

static uint32_t readClock(uint32_t values[6])
{
    values[0] = readReg(HA_RM_OFFSET);
    values[1] = readReg(HA_PHY_DIV);
    values[2] = readReg(HA_RM_FORMAT);
    values[3] = readReg(HA_PHY_CTL0);
    values[4] = readReg(HA_PHY_CTL1);
    values[5] = readReg(HA_PHY_PDIV);
    return hdmiAudioPixelClock(values[0], values[1], values[2], values[3], values[4], values[5]);
}

static void silence(void)
{
    enabled = 0;
    if (!hdmiDmaStop()) { errors |= 0x40000000u; }
    writeReg(HA_RAM_CFG, readReg(HA_RAM_CFG) & ~HA_AUDIO_BIT);
    // Withdraw ENABLE first; service waits for BUSY and packet status to clear
    // before flushing FIFO or rewriting packet/configuration registers.
    writeReg(HA_CTL, (readReg(HA_CTL) & HA_CTL_SETTINGS) | HA_ERRORS);
}

static void restore(void)
{
    // Called only after both stop handshakes. Preserve other packet enables
    // and PHY bits as they stand now; this driver's ownership is bit-specific.
    writeReg(HA_CTL, HA_RESET | HA_FLUSH | HA_ERRORS);
    for (unsigned i = HA_RAW_PACKET; i <= HA_RAW_CONFIG; i++) {
        writeReg(snapshot_regs[i], saved[i]);
    }
    for (unsigned i = HA_RAW_RAM_AUDIO; i < HDMI_AUDIO_RAW_WORDS; i++) {
        writeReg(snapshot_regs[i], saved[i]);
    }
    writeReg(HA_PHY_POWER, (readReg(HA_PHY_POWER) & ~16u) | (saved[HA_RAW_PHY_POWER] & 16));
    writeReg(HA_CTL, saved[HA_RAW_CTL] & HA_CTL_SETTINGS);
    // An enabled firmware stream cannot be resumed: FIFO contents, producer
    // ownership and DMA state are unknown. Keep MAI and slot 4 disabled.
    restore_status = takeover ? HA_RESTORE_NO_PRODUCER : HA_RESTORE_INACTIVE;
    saved_valid = 0;
    owned = 0;
    setPhase(requested ? WAIT_RESUME : OFF);
    stable_pixel=0; resume_poll=0;
}

static void resync(void)
{
    recoveries++;
#if PPC_PAULA_HDMI
    if (stream_resync) { stream_resync(); }
#endif
}
#if PPC_PAULA_HDMI
static void (*stream_batch)(unsigned);
void hdmiAudioStreamBatch(void (*batch)(unsigned)) { stream_batch=batch; }
#endif
static void renderBlock(uint32_t* words, unsigned frames)
{
#if PPC_PAULA_HDMI
    if (stream_pcm && stream_batch) { stream_batch(frames); }
#endif
    for (unsigned frame=0;frame<frames;frame++) {
        int16_t pcm[2];
#if PPC_PAULA_HDMI
        if (stream_pcm) { stream_pcm(pcm); }
        else
#endif
        { hdmiAudioTone(&tone,pcm); }
        for (unsigned ch=0;ch<2;ch++) { words[2*frame+ch]=hdmiAudioSubframe(pcm[ch],frame%192,ch); }
    }
#if PPC_PAULA_HDMI
    if (stream_pcm && stream_batch) { stream_batch(0); }
#endif
}

static void fillRing(void)
{
#if PPC_PAULA_HDMI
    unsigned frames=(HDMI_AUDIO_RING_WORDS-ring.count)/2;
    if (frames && stream_pcm && stream_batch) { stream_batch(frames); }
#endif
    // At most 128 frames on enable, thereafter at most 16 per service pass.
    while (ring.count <= HDMI_AUDIO_RING_WORDS - 2) {
        int16_t pcm[2];
        unsigned frame = ((ring.fed + ring.count) / 2) % 192;
#if PPC_PAULA_HDMI
        if (stream_pcm) { stream_pcm(pcm); }
        else
#endif
        { hdmiAudioTone(&tone, pcm); }
        for (unsigned ch = 0; ch < 2; ch++) {
            hdmiAudioRingPush(&ring, hdmiAudioSubframe(pcm[ch], frame, ch));
        }
    }
#if PPC_PAULA_HDMI
    if (frames && stream_pcm && stream_batch) { stream_batch(0); }
#endif
}

static void feed(void)
{
    last_ctl = readReg(HA_CTL);
    unsigned observed = last_ctl & HA_ERRORS;
    if (enabled) {
        errors |= observed & ~HA_UNDERRUN;
        if (observed & HA_UNDERRUN) {
            ring.underruns++;
            min_polled=0;
            resync();
            // Discard the polled queue; the next FIFO batch is silence.
            ring.read=ring.count=0;
            if (!dma) {
                for (unsigned i=0;i<HDMI_AUDIO_RING_WORDS;i++) {
                    hdmiAudioRingPush(&ring,hdmiAudioSubframe(0,((ring.fed+i)/2)%192,i&1));
                }
            }
        }
    }
    if (observed) { writeReg(HA_CTL,(enabled?HA_RUN:HA_RUN&~HA_ENABLE)|observed); }
    if (dma) {
        int status=hdmiDmaService(renderBlock);
        if (status<0) { errors |= 0x40000000u; }
        if (status>0) {
            ring.underruns++; resync();
            status=hdmiDmaService(renderBlock);
            if (status<0) { errors|=0x40000000u; }
            if (status>0) { ring.underruns++; resync(); }
        }
        ring.fed=dma_fed_base+hdmiDmaConsumed();
        return;
    }
    fillRing();
    // Recheck FULL for every single subframe. Never assume room for a pair.
    for (unsigned i = 0; i < 32; i++) {
        if (readReg(HA_CTL) & HA_FULL) { break; }
        writeReg(HA_DATA, hdmiAudioRingPop(&ring));
    }
    if (ring.count/2 < min_polled) { min_polled=ring.count/2; }
}

static void configure(void)
{
    uint32_t packet[9];
    hdmiAudioInfoframe(packet);
    writeReg(HA_CTL, HA_RESET | HA_FLUSH | HA_ERRORS);
    // Pi 4's dedicated MAI clock is fixed at 108 MHz (bcm2711 DT), not HSM/BVB.
    writeReg(HA_SMP, (108000000 / HDMI_AUDIO_RATE) << 8);
    writeReg(HA_FMT, (2u << 16) | (9u << 8));
    writeReg(HA_THR, 0x10101c1c);
    writeReg(HA_MAP, 0x10);
    writeReg(HA_CONFIG, (3u << 26) | 3u);
    writeReg(HA_PACKET, (1u << 29) | (1u << 24) | (8u << 10) | 3u);
    writeReg(HA_CRP, (1u << 24) | acr_n);
    writeReg(HA_CTS0, acr_cts);
    writeReg(HA_CTS1, acr_cts);
    for (unsigned i = 0; i < 9; i++) { writeReg(HA_RAM_AUDIO + i * 4, packet[i]); }
    writeReg(HA_CTL, (2u << 4) | (1u << 12) | (1u << 13));
    int prepared=hdmiDmaPrepare();
    dma=prepared>0;
    if (prepared<0 || (!dma && !PPC_HDMI_AUDIO_POLL_FALLBACK)) {
        requested=0; result=11; errors|=0x40000000u; silence(); setPhase(STOPPING);
        deadline=nowUs()+100000; return;
    }
    dma_fed_base=ring.fed;
    if (dma) { hdmiDmaBegin(renderBlock); }
    else { feed(); } // Prime stopped; startup EMPTY is not an underrun.
    writeReg(HA_RAM_CFG, readReg(HA_RAM_CFG) | HA_AUDIO_BIT);
    setPhase(WAIT_START);
    deadline = nowUs() + 100000;
}

static void service(void)
{
    if (!__atomic_load_n(&service_pending, __ATOMIC_ACQUIRE) || coreId() != 2 || !tryLock()) { return; }
    if (phase==OFF) { unlock(); return; }
#if PPC_PAULA_HDMI
    if ((mode_busy || phase==WAIT_RESUME) && stream_ready) { (void)stream_ready(); }
#endif
    if (mode_busy) { unlock(); return; }
    if (phase==WAIT_RESUME) {
        uint64_t now=nowUs();
        if (now<resume_poll) { unlock(); return; }
        resume_poll=now+5000;
        uint32_t values[6];
        unsigned clock=0;
        if (platformReady() && (readReg(HA_RAM_CFG)&(1u<<16)) && (readReg(HA_HOTPLUG)&1)) {
            clock=readClock(values);
        }
        uint32_t n,cts;
        if (!clock || !hdmiAudioAcr(clock,&n,&cts)) { stable_pixel=0; unlock(); return; }
        if (clock!=stable_pixel) { stable_pixel=clock; stable_since=now; }
        if (now-stable_since>=50000) {
            unsigned status=start(1);
            if (status && status!=4 && status!=5 && status!=8) { result=status; requested=0; setPhase(OFF); }
        }
        unlock(); return;
    }
    last_ram = readReg(HA_RAM_STATUS);
    last_ctl = readReg(HA_CTL);
    unsigned stopped = !(last_ram & HA_AUDIO_BIT) && !(last_ctl & HA_BUSY);
    if (phase==STOPPING && requested) {
        unsigned link=(readReg(HA_RAM_CFG)&(1u<<16)) && (readReg(HA_HOTPLUG)&1);
        // Missing link clocks may delay the packet stop acknowledgement. Keep
        // ownership without rewriting packet RAM; bound the handshake on return.
        if (!link || link_stop) { deadline=nowUs()+100000; }
        link_stop=!link;
    }
    if (phase!=STOPPING && (!(readReg(HA_RAM_CFG)&(1u<<16)) || !(readReg(HA_HOTPLUG)&1))) {
        link_stop=1; silence(); setPhase(STOPPING); deadline=nowUs()+100000;
        if (errors) { requested=0; result=12; }
    } else if ((phase == WAIT_STOP || phase == WAIT_PCM) && stopped) {
#if PPC_PAULA_HDMI
        if (stream_ready && !stream_ready()) { setPhase(WAIT_PCM); }
        else
#endif
        { configure(); }
    } else if (phase == WAIT_START && (last_ram & HA_AUDIO_BIT)) {
        writeReg(HA_PHY_POWER, readReg(HA_PHY_POWER) & ~16u);
        writeReg(HA_CTL, HA_RUN);
        setPhase(RUNNING);
        enabled = 1;
        if (restarting) { auto_restarts++; restarting=0; }
        result=0;
    } else if (phase == STOPPING && stopped && hdmiDmaStop()) {
        restore();
    } else if (phase != RUNNING && phase != WAIT_PCM && nowUs() >= deadline) {
        requested=0; result = 7; // MAI stop or packet handshake timeout. Never rewrite live packet RAM.
        silence();
        // Retain the original snapshot and ownership reservation. A later off
        // retries the stop handshake; on must not replace the saved baseline.
        restore_status = HA_RESTORE_TIMEOUT;
        setPhase(OFF);
    }
    if (phase == RUNNING) {
        feed();
        if (errors) {
            requested=0; result=12; silence(); setPhase(STOPPING); deadline=nowUs()+100000;
        }
    }
    unlock();
}

static unsigned start(unsigned resume)
{
    if (mode_busy) { return 8; }
    if (phase == STOPPING) { return 8; }
    if (phase != OFF && !(resume && phase==WAIT_RESUME)) { return 0; } // Repeated on/takeover never resnapshots our own setup.
    if (owned || saved_valid) { return 8; } // Resolve a failed stop with off first.
    if (!platformReady()) { return 3; }
    if (!(readReg(HA_RAM_CFG) & (1u << 16)) || !(readReg(HA_HOTPLUG) & 1)) { return 5; }
    pixel = readClock(clock_regs);
    acr_n = acr_cts = 0;
    if (!hdmiAudioAcr(pixel, &acr_n, &acr_cts)) { return 4; }
    // This build has no other ARM HDMI audio client. A pre-existing active
    // engine is treated as boot-firmware state, not identified by hardware.
    // Snapshot every touched configuration register before the first write.
    readSnapshot(saved);
    saved_present = saved_valid = 1;
    takeover = !!((saved[HA_RAW_CTL] & HA_ENABLE) |
                  ((saved[HA_RAW_RAM_CFG] | saved[HA_RAW_RAM_STATUS]) & HA_AUDIO_BIT));
    restore_status = HA_RESTORE_NONE;
    if (!resume) {
        ring = (struct HdmiRing){0}; tone = (struct HdmiTone){0};
        errors = recoveries = auto_restarts = 0;
    } else { ring.read=ring.count=0; }
    requested=1; restarting=resume; link_stop=0;
    dma = 0; min_polled=HDMI_AUDIO_RING_WORDS/2;
    yield_us=service_us=0;
    owned = 1;
    silence();
    setPhase(WAIT_STOP);
    deadline = nowUs() + 100000;
    return 0;
}

void hdmiAudioCommand(unsigned command, uint32_t state[HDMI_AUDIO_STATE_WORDS])
{
    for (unsigned i = 0; i < HDMI_AUDIO_STATE_WORDS; i++) { state[i] = 0; }
    state[0] = HDMI_AUDIO_STATE_VERSION;
    if (command > 3 || coreId() != 2 || !tryLock()) {
        state[1] = command > 3 ? 2 : coreId() != 2 ? 1 : 8;
        return;
    }
#if PPC_PAULA_HDMI
    unsigned stream_owned = stream_pcm != 0;
#else
    unsigned stream_owned = 0;
#endif
    if (command != 2 && stream_owned) { result = 6; }
    if ((command == 1 || command == 3) && !stream_owned) { result = start(0); }
    if (command == 0 && !stream_owned) {
        requested=0; restarting=0;
        if (phase==WAIT_RESUME) { setPhase(OFF); }
        result = 0;
        if (owned && phase != STOPPING) {
            silence();
            setPhase(STOPPING);
            deadline = nowUs() + 100000;
        }
    }
    state[1] = result; state[2] = phase; state[3] = enabled;
    state[4] = HDMI_AUDIO_RATE; state[5] = pixel; state[6] = acr_n; state[7] = acr_cts;
    state[8] = ring.fed >> 32; state[9] = ring.fed;
    state[10] = ring.underruns >> 32; state[11] = ring.underruns;
    state[12] = errors; state[13] = last_ctl; state[14] = last_ram;
    state[15] = ring.shortages >> 32; state[16] = ring.shortages;
    state[17] = pixel ? 1 : 0;
    for (unsigned i = 0; i < 6; i++) { state[18 + i] = clock_regs[i]; }
    // Explicit commands now read hardware even while off; the idle service
    // still performs zero MMIO. Do not race a display firmware transaction.
    if (mode_busy) {
        state[HA_STATE_LIVE_STATUS] = 3;
    } else if (!platformReady()) {
        state[HA_STATE_LIVE_STATUS] = 2;
    } else {
        state[HA_STATE_LIVE_STATUS] = 1;
        readSnapshot(state + HA_STATE_LIVE);
        state[HA_STATE_LIVE_PIXEL] = readClock(state + 18);
    }
    for (unsigned i = 0; i < HDMI_AUDIO_RAW_WORDS; i++) { state[HA_STATE_SAVED + i] = saved[i]; }
    state[HA_STATE_SAVED_PRESENT] = saved_present;
    state[HA_STATE_SAVED_VALID] = saved_valid;
    state[HA_STATE_TAKEOVER] = takeover;
    state[HA_STATE_RESTORE] = restore_status;
    state[HA_STATE_OWNED] = owned;
    hdmiAudioFeedState(state + HA_STATE_DMA);
    unlock();
}

void hdmiAudioService(void)
{
    // Wrong-core requests must not touch the core-2 accounting owner either.
    if (!__atomic_load_n(&service_pending,__ATOMIC_ACQUIRE) || coreId()!=2) { return; }
    if (dma && phase==RUNNING) {
        uint64_t now=nowUs();
        if (now-service_us<1000) { return; }
        service_us=now;
    }
    unsigned previous=audioPerfEnter(AP_HDMI); service(); audioPerfLeave(previous);
}

void hdmiAudioFeedState(uint32_t state[17])
{
    unsigned minimum=0,lead=0;
    if (dma) { lead=hdmiDmaLead(&minimum); }
    else { lead=ring.count/2; minimum=min_polled; }
    state[0]=dma; state[1]=lead*1000/48; state[2]=minimum*1000/48;
    state[3]=recoveries; state[4]=hdmiDmaReason();
    hdmiDmaDiagnostics(state+5); state[16]=auto_restarts;
}
void hdmiAudioYield(void)
{
    if (!__atomic_load_n(&service_pending,__ATOMIC_ACQUIRE) || coreId()!=2) { return; }
    uint64_t now=nowUs();
    if (now-yield_us < (dma?1000u:100u)) { return; }
    yield_us=now;
    uint64_t begin=audioPerfNow();
    unsigned previous=audioPerfEnter(AP_YIELD);
    // DMA runs independently. Normal core-2 passes refill at 32 ms; V3D only
    // interrupts itself below 16 ms. Suspended/start/polled paths still service.
    unsigned needed=!dma || phase!=RUNNING || hdmiDmaNeedsRender(768);
    if (needed) { hdmiAudioService(); }
    audioPerfLeave(previous); audioPerfYield(needed,begin);
}

void hdmiAudioModeBegin(void)
{
    // Called before firmware can touch HDMI, including a depth-only mode change.
    while (!tryLock()) { __asm__ volatile("" ::: "memory"); }
    mode_busy = 1;
    stable_pixel=0; resume_poll=0;
    if (owned) {
        silence();
        if (errors) { requested=0; result=12; setPhase(OFF); unlock(); return; }
        // Firmware now owns the display; never restore the old mode's packet RAM.
        owned=0; saved_valid=0; restore_status=HA_RESTORE_MODE_CHANGED;
    }
    if (requested) { result=0; setPhase(WAIT_RESUME); }
    else if (!owned) { setPhase(OFF); }
    unlock();
}

void hdmiAudioModeEnd(void)
{
    while (!tryLock()) { __asm__ volatile("" ::: "memory"); }
    mode_busy = 0;
    __atomic_store_n(&display_ready,1,__ATOMIC_RELEASE);
    stable_pixel=0; resume_poll=0;
    unlock();
}

unsigned hdmiAudioDisplayReady(void)
{
    static unsigned boot_pixel;
    static uint64_t boot_stable;
    if (!__atomic_load_n(&display_ready,__ATOMIC_ACQUIRE) || !tryLock()) { return 0; }
    unsigned ready=!mode_busy && phase==OFF && !owned && platformReady() &&
                   (readReg(HA_RAM_CFG)&(1u<<16)) && (readReg(HA_HOTPLUG)&1);
    uint32_t values[6],n,cts,clock=ready?readClock(values):0;
    if (!clock || !hdmiAudioAcr(clock,&n,&cts)) { boot_pixel=0; ready=0; }
    else {
        uint64_t now=nowUs();
        if (clock!=boot_pixel) { boot_pixel=clock; boot_stable=now; }
        ready=now-boot_stable>=50000;
    }
    unlock(); return ready;
}

#if PPC_PAULA_HDMI
unsigned hdmiAudioStreamStart(void (*pcm)(int16_t[2]), void (*recover)(void), unsigned (*ready)(void))
{
    if (coreId() != 2 || !pcm) { return 1; }
    if (!tryLock()) { return 8; }
    unsigned status = 6;
    if (!stream_pcm && phase == OFF && !owned) {
        stream_pcm = pcm; stream_resync=recover; stream_ready=ready;
        status = start(0);
        if (status) { stream_pcm = 0; stream_resync=0; stream_ready=0; }
    }
    unlock();
    return status;
}

void hdmiAudioStreamStop(void)
{
    if (coreId() != 2 || !tryLock()) { return; }
    if (stream_pcm) {
        requested=0; restarting=0;
        if (phase==WAIT_RESUME) { setPhase(OFF); }
        // Keep the reservation until an acknowledged stop; retryable timeouts
        // must not allow the tone to overwrite the retained firmware snapshot.
        if (owned && phase != STOPPING) {
            silence();
            setPhase(STOPPING);
            deadline = nowUs() + 100000;
        }
        if (!owned && phase == OFF) { stream_pcm = 0; stream_resync=0; stream_ready=0; }
    }
    unlock();
}

unsigned hdmiAudioStreamState(uint32_t* underruns, uint32_t* audio_errors)
{
    if (!tryLock()) { return 1; } // Display transition: retry next pass.
    *underruns = (uint32_t)ring.underruns;
    *audio_errors = errors;
    unsigned status = phase == RUNNING ? 2 : phase == WAIT_STOP || phase == WAIT_START || phase == WAIT_PCM ? 1 : phase == WAIT_RESUME || (phase == STOPPING && requested) || mode_busy ? 4 : 0;
    if (!stream_pcm && phase == OFF && !owned) { status = 3; } // Released.
    unlock();
    return status;
}
#endif
#endif
