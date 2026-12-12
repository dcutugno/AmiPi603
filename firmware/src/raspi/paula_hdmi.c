/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "config.h"
#if PPC_BOARD && PPC_PAULA_HDMI
#include "paula_hdmi.h"
#include "paula_model.h"
#include "hdmi_audio.h"
#include "hdmi_audio_dma.h"
#include "audio_perf.h"
#define PCM_HISTORY_FRAMES (480u + HA_DMA_TARGET + HA_DMA_BLOCK_FRAMES)

#ifdef PAULA_HOST_TEST
uint64_t paulaTestTicks(void);
uint64_t paulaTestFrequency(void);
unsigned paulaTestCore(void);
#define ticks paulaTestTicks
#define frequency paulaTestFrequency
#define coreId paulaTestCore
#else
static uint64_t ticks(void)
{
    uint64_t v; __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(v)); return v;
}
static uint64_t frequency(void)
{
    uint64_t v; __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(v)); return v;
}
static unsigned coreId(void)
{
    uint64_t v; __asm__ volatile("mrs %0, MPIDR_EL1" : "=r"(v)); return v & 255;
}
#endif

// Logical SPSC: both CPUs publish under the EXISTING bus lock; only core 2
// consumes. No observer-side wait, allocation, RAM shadow write or rendering.
struct PaulaEvent { uint64_t tick; uint32_t address, value, bytes, generation; };
static struct PaulaEvent events[PAULA_EVENTS];
static uint8_t chip[PAULA_CHIP_BYTES];
static struct PaulaModel model;
static unsigned head, tail, capture, overflows, observed, generation, reset_pending;
static unsigned recovery_pending, sink_waiting, guest_rtg_ready;
void paulaHdmiGuestDisplay(unsigned ready) { __atomic_store_n(&guest_rtg_ready,ready,__ATOMIC_RELEASE); }
#if PPC_PAULA_HDMI_AUTOSTART
static unsigned boot_attempted;
static uint64_t boot_ready_tick;
static unsigned boot_timing;
#endif
static unsigned mode; // Changed only while off: 0 full, 1 silent, 2 observer-only.
static uint64_t observer_calls, observer_samples, observer_cycles, observer_max, dropped;
static unsigned observer_pmcr;
static unsigned batching, batch_previous;
static uint64_t batch_now, service_tick;
static unsigned phase, result, snapshot_bytes, snapshot_reads, consumed, pcm_shortages;
static unsigned hdmi_underruns, hdmi_errors, register_mask[4], quiesced, released;
static uint64_t snapshot_start, snapshot_us, origin, timer_hz;
// OFF, SNAPSHOT, RUNNING, STOPPING, FAULT (muted; off/on required).
// Result: 0 ok, 1 wrong core, 2 command, 3 bus/platform, 4 overflow,
// 5 late event/backlog, 6 unexpected HDMI stop, 7 reset, 8 busy, 9 bad clock.
// Sink start failures use 100 + the stage-B result code.
enum { PA_OFF, PA_SNAPSHOT, PA_RUNNING, PA_STOPPING, PA_FAULT };

void paulaHdmiCapture(unsigned enabled)
{
    // Caller holds the bus lock, so no old producer can publish after reset.
    __atomic_store_n(&capture, 0, __ATOMIC_RELEASE);
    if (enabled) {
        __atomic_store_n(&head, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&tail, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&overflows, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&observed, 0, __ATOMIC_RELAXED);
        generation++;
        __atomic_store_n(&reset_pending, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&capture, 1, __ATOMIC_RELEASE);
    }
}

static void observe(uint32_t address, uint32_t value, unsigned bytes)
{
    if (!__atomic_load_n(&capture, __ATOMIC_ACQUIRE)) { return; }
    address &= 0xffffff;
    unsigned cia_pra = address == 0xbfe001 && bytes == 1;
    if (!cia_pra && address >= PAULA_CHIP_BYTES && (address & 0xfff000) != 0xdff000) { return; }
    if (!cia_pra && address >= PAULA_CHIP_BYTES) {
        unsigned reg = address & 0x1fe;
        if (reg + bytes <= 0x96 || reg >= 0xe0) { return; }
    }
    __atomic_store_n(&observed, __atomic_load_n(&observed, __ATOMIC_RELAXED) + 1, __ATOMIC_RELAXED);
    if (__atomic_load_n(&mode,__ATOMIC_RELAXED)==2) {
        __atomic_store_n(&dropped,__atomic_load_n(&dropped,__ATOMIC_RELAXED)+1,__ATOMIC_RELAXED);
        return;
    }
    unsigned write = __atomic_load_n(&head, __ATOMIC_RELAXED);
    if (write - __atomic_load_n(&tail, __ATOMIC_ACQUIRE) == PAULA_EVENTS) {
        __atomic_store_n(&observed,__atomic_load_n(&observed,__ATOMIC_RELAXED)-1,__ATOMIC_RELAXED);
        __atomic_fetch_add(&overflows, 1, __ATOMIC_RELAXED);
        return;
    }
    struct PaulaEvent* e = &events[write & (PAULA_EVENTS - 1)];
    e->tick = ticks(); e->address = address; e->value = value;
    e->bytes = bytes; e->generation = generation;
    __atomic_store_n(&head, write + 1, __ATOMIC_RELEASE);
}

static uint64_t cycles(void)
{
#ifdef PAULA_HOST_TEST
    return ticks(); // Host correctness tests do not represent Pi cycle cost.
#else
    uint64_t value;
    __asm__ volatile("isb; mrs %0, PMCCNTR_EL0" : "=r"(value) :: "memory"); return value;
#endif
}
static uint64_t cycleDelta(uint64_t before,uint64_t after,unsigned pmcr)
{
    // PMCR.D divides by 64 only when LC is clear. Each sampled hook is far shorter
    // than one 32-bit counter lap, even when PMCR.LC selects the long counter.
    return (uint64_t)(uint32_t)(after-before) * ((pmcr&72)==8 ? 64u : 1u);
}
void paulaHdmiObserve(uint32_t address, uint32_t value, unsigned bytes)
{
    // Producers already serialized by BUS_LOCK, including snapshot publication.
    // Relaxed atomic load/store avoids adding an exclusive-loop to each write.
    uint64_t n=__atomic_load_n(&observer_calls,__ATOMIC_RELAXED)+1;
    __atomic_store_n(&observer_calls,n,__ATOMIC_RELAXED);
    if (n&255) { observe(address,value,bytes); return; }
    uint64_t before=cycles(); observe(address,value,bytes);
    uint64_t after=cycles(), pmcr=0;
#ifndef PAULA_HOST_TEST
    __asm__ volatile("mrs %0, PMCR_EL0" : "=r"(pmcr));
#endif
    __atomic_store_n(&observer_pmcr,(unsigned)pmcr,__ATOMIC_RELAXED);
    uint64_t cost=cycleDelta(before,after,(unsigned)pmcr);
    __atomic_store_n(&observer_samples,__atomic_load_n(&observer_samples,__ATOMIC_RELAXED)+1,__ATOMIC_RELAXED);
    __atomic_store_n(&observer_cycles,__atomic_load_n(&observer_cycles,__ATOMIC_RELAXED)+cost,__ATOMIC_RELAXED);
    if (cost>__atomic_load_n(&observer_max,__ATOMIC_RELAXED)) { __atomic_store_n(&observer_max,cost,__ATOMIC_RELAXED); }
}

void paulaHdmiReset(void)
{
    // May run on a different core, including inside the bus layer. Never wait.
    __atomic_store_n(&reset_pending, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&capture, 0, __ATOMIC_RELEASE);
}

static uint64_t modelTime(uint64_t tick)
{
    if (tick <= origin) { return 0; }
    uint64_t delta = tick - origin;
    // Split to avoid overflow after minutes; preserve sub-CCK precision.
    uint64_t scale = (uint64_t)model.clock_hz * PAULA_RATE;
    return (delta / timer_hz) * scale + (delta % timer_hz) * scale / timer_hz;
}

static uint64_t eventTime(const struct PaulaEvent* event, unsigned read)
{
    static unsigned valid, cached_read, cached_generation;
    static uint64_t cached_time;
    if (!valid || read!=cached_read || generation!=cached_generation) {
        cached_time=modelTime(event->tick); cached_read=read; cached_generation=generation; valid=1;
    }
    return cached_time;
}

static void apply(const struct PaulaEvent* e, uint64_t time)
{
    if (e->generation != generation) { return; }
    paulaWrite(&model, time, e->address, e->value, e->bytes);
    if ((e->address & 0xfff000) == 0xdff000) {
        for (unsigned i = 0; i < e->bytes; i += 2) {
            unsigned reg = (e->address + i) & 0x1fe;
            if (reg >= 0xa0 && reg < 0xe0 && (reg & 15) <= 8) {
                register_mask[(reg - 0xa0) / 16] |= 1u << ((reg & 15) / 2);
            }
        }
    }
    model.output_mask = 0;
    for (unsigned ch = 0; ch < 4; ch++) {
        if (register_mask[ch] == 31 || (!model.channel[ch].dma && (register_mask[ch] & 24) == 24)) {
            model.output_mask |= 1u << ch;
        }
    }
    consumed++;
}

static void fault(unsigned code)
{
    result = code;
    phase = PA_FAULT;
    // Stop publication immediately; bus-serialized quiescence happens in service.
    __atomic_store_n(&capture, 0, __ATOMIC_RELEASE);
}

static void resyncPcm(void)
{
    // Invoked under the HDMI lock: only mark work, no HDMI API or bus access.
    recovery_pending=1;
}
static int catchUp(uint64_t now)
{
    uint64_t delay=(uint64_t)model.clock_hz*480;
    if (now<delay) { return 0; }
    uint64_t target=(now-delay)/model.clock_hz*model.clock_hz;
    if (target<model.time) { target=model.time; }
    uint64_t goal=target;
    // Bound missed-sample work as well as event work, even after a very long
    // scheduler stall. Discard each small area's sum before it can grow large.
    uint64_t limit=model.time+(uint64_t)model.clock_hz*480;
    if (target>limit) { target=limit; }
    unsigned read=__atomic_load_n(&tail,__ATOMIC_RELAXED);
    unsigned budget=256;
    while (read!=__atomic_load_n(&head,__ATOMIC_ACQUIRE)) {
        const struct PaulaEvent* e=&events[read&(PAULA_EVENTS-1)];
        uint64_t time=eventTime(e,read);
        if (time>target) { break; }
        if (!budget--) { return 0; } // Silence until the ordered backlog is applied.
        if (time<model.time) { time=model.time; }
        apply(e,time);
        __atomic_store_n(&tail,++read,__ATOMIC_RELEASE);
    }
    paulaAdvance(&model,target);
    model.frame_time=target; model.area[0]=model.area[1]=0;
    if (target<goal) { return 0; }
    uint64_t clips=model.filter.clips;
    model.filter=(struct PaulaFilter){.clips=clips};
    recovery_pending=0;
    return 1;
}

static void pcm(int16_t out[2]);
static void batch(unsigned frames)
{
    if (frames) {
        batch_previous=audioPerfEnter(AP_PAULA); audioPerfBatch(frames);
        batch_now=modelTime(ticks()); batching=1;
    } else { batching=0; audioPerfLeave(batch_previous); }
}
static void discardPcm(void)
{
    if (phase!=PA_RUNNING) { return; }
    uint64_t now=modelTime(ticks());
    uint64_t lag=(uint64_t)model.clock_hz*PCM_HISTORY_FRAMES;
    if (now<=lag || model.frame_time+model.clock_hz>now-lag) { return; }
    uint64_t count=(now-lag-model.frame_time)/model.clock_hz;
    unsigned frames=count>256 ? 256 : (unsigned)count;
    batch(frames);
    for (unsigned i=0;i<frames;i++) {
        int16_t discard[2]; pcm(discard);
        if (phase!=PA_RUNNING) { break; }
    }
    batch(0);
}

// A complete DMA prime must be backed by timestamped history, not future PCM.
static unsigned pcmReady(void)
{
    // Also called by HDMI's core-2 yield path while the display is unavailable.
    // No bus/HDMI API here; this keeps long V3D jobs from starving gap processing.
    discardPcm();
    uint64_t now=modelTime(ticks()), first=model.frame_time+(uint64_t)model.clock_hz*PCM_HISTORY_FRAMES;
    // Do not restart with stale audio after an opaque, long core-2 stall.
    return phase==PA_RUNNING && now>=first && now-first<=(uint64_t)model.clock_hz*256;
}

static void pcm(int16_t out[2])
{
    out[0] = out[1] = 0;
    if (phase != PA_RUNNING) { return; }
    if (__atomic_load_n(&overflows, __ATOMIC_ACQUIRE)) { fault(4); return; }
    if (__atomic_load_n(&reset_pending, __ATOMIC_ACQUIRE)) { fault(7); return; }
    uint64_t next = model.frame_time + model.clock_hz;
    uint64_t now = batching ? batch_now : modelTime(ticks());
    if (recovery_pending) { (void)catchUp(now); return; }
    // 10 ms timestamp holdback, plus the stage-B FIFO/ring and monitor latency.
    uint64_t delay = (uint64_t)model.clock_hz * 480;
    if (now < delay || next > now - delay) {
        if (model.frames) { pcm_shortages++; }
        return;
    }
    // DMA absorbs scheduler bursts; catch up in the ring instead of faulting
    // merely because rendering ran late. Actual starvation requests resync.
    unsigned read = __atomic_load_n(&tail, __ATOMIC_RELAXED);
    for (unsigned budget = 0; read != __atomic_load_n(&head, __ATOMIC_ACQUIRE); budget++) {
        const struct PaulaEvent* e = &events[read & (PAULA_EVENTS - 1)];
        uint64_t time = eventTime(e,read);
        if (time > next) { break; }
        if (time < model.time || budget == 256) { model.late_events++; resyncPcm(); return; }
        apply(e, time);
        __atomic_store_n(&tail, ++read, __ATOMIC_RELEASE);
    }
    if (mode) {
        if (mode==1) { paulaAdvance(&model,next); }
        model.frame_time=next; model.area[0]=model.area[1]=0; model.frames++;
    } else { paulaFrame(&model, out); }
}

static void service(void)
{
    if (coreId() != 2) { return; }
#if PPC_PAULA_HDMI_AUTOSTART
    if (phase==PA_OFF && !boot_attempted) {
        if (!psPaulaBusReady() || !__atomic_load_n(&guest_rtg_ready,__ATOMIC_ACQUIRE) || !hdmiAudioDisplayReady()) {
            boot_timing=0;
        } else {
            uint64_t now=ticks();
            if (!boot_timing) { boot_timing=1; boot_ready_tick=now; }
            if (now-boot_ready_tick>=frequency()) {
                uint32_t state[PAULA_STATE_WORDS];
                paulaHdmiCommand(1,state); // Once, after all gates held for one second.
            }
        }
    }
#endif
    if (phase==PA_OFF) { return; }
    if (quiesced && released) {
        if (phase == PA_STOPPING) { phase = PA_OFF; }
        if (phase == PA_OFF || phase == PA_FAULT) { return; }
    }
    if (phase != PA_STOPPING) {
        if (__atomic_load_n(&reset_pending, __ATOMIC_ACQUIRE)) { fault(7); }
        if (__atomic_load_n(&overflows, __ATOMIC_ACQUIRE)) { fault(4); }
    }
    unsigned sink = hdmiAudioStreamState(&hdmi_underruns, &hdmi_errors);
    if (phase == PA_STOPPING || phase == PA_FAULT) {
        if (!quiesced) { psPaulaCapture(0); quiesced = 1; }
        hdmiAudioStreamStop();
        released = sink == 3;
        if (phase == PA_STOPPING && sink == 3) { phase = PA_OFF; }
        return;
    }
    if (phase == PA_RUNNING && hdmi_errors) { fault(10); return; }
    if (!sink || sink == 3) { fault(6); return; }
    sink_waiting=sink!=2;
    if (phase==PA_RUNNING && (sink==4 || sink==1)) {
        // Keep clock, filter and observed writes live during the outage. Retain
        // 62 ms of history so a full 48 ms DMA prime is available on return.
        discardPcm();
    }
    if (phase != PA_SNAPSHOT) { return; }
    unsigned read = __atomic_load_n(&tail, __ATOMIC_RELAXED);
    unsigned budget = 256;
    while (budget-- && read != __atomic_load_n(&head, __ATOMIC_ACQUIRE)) {
        apply(&events[read & (PAULA_EVENTS - 1)], 0);
        __atomic_store_n(&tail, ++read, __ATOMIC_RELEASE);
    }
    if (read != __atomic_load_n(&head, __ATOMIC_ACQUIRE)) { return; }
    if (snapshot_bytes < PAULA_CHIP_BYTES) {
        if (!snapshot_reads && (!psPaulaSeedDmacon() || !psPaulaSeedCia())) { fault(12); return; }
        // 16 reads per pass; snapshot events and CPU writes share total order.
        unsigned count = psPaulaSnapshot(snapshot_bytes, 16);
        if (!count) { fault(12); return; }
        snapshot_reads += count; snapshot_bytes += 4 * count;
    } else {
        snapshot_us = (ticks() - snapshot_start) * 1000000 / timer_hz;
        origin = ticks();
        // State was accumulated at model time zero without rendering partial RAM.
        // Preserve observed enable edges; snapshot completion is not a DMA write.
        phase = PA_RUNNING;
    }
}

void paulaHdmiService(void)
{
    if (coreId()!=2) { return; }
    if (phase==PA_RUNNING && !sink_waiting &&
        !__atomic_load_n(&reset_pending,__ATOMIC_ACQUIRE) && !__atomic_load_n(&overflows,__ATOMIC_ACQUIRE)) {
        uint64_t now=ticks();
        if (now-service_tick<timer_hz/1000) { return; }
        service_tick=now;
    }
    unsigned active=phase==PA_SNAPSHOT || phase==PA_RUNNING;
    unsigned previous=active ? audioPerfEnter(AP_PAULA) : 0;
    service();
    if (active) { audioPerfLeave(previous); }
}
static void pair(uint32_t* p,uint64_t v) { p[0]=(uint32_t)(v>>32); p[1]=(uint32_t)v; }

void paulaHdmiCommand(unsigned command, uint32_t state[PAULA_STATE_WORDS])
{
    for (unsigned i = 0; i < PAULA_STATE_WORDS; i++) { state[i] = 0; }
    state[0] = PAULA_STATE_VERSION;
    if (coreId() != 2 || command > 6) { state[1] = coreId() != 2 ? 1 : 2; return; }
#if PPC_PAULA_HDMI_AUTOSTART
    if (command!=2 && command!=6) { boot_attempted=1; }
#endif
    if (command>=3 && command<=5) {
        if (phase!=PA_OFF) { result=8; }
        else { __atomic_store_n(&mode,command-3,__ATOMIC_RELAXED); result=0; }
    } else if (command==6) { audioPerfReset(); }
    else if (command == 0) {
        psPaulaCapture(0);
        quiesced = 1;
        if (phase != PA_OFF) { phase = PA_STOPPING; }
        result = 0;
        __atomic_store_n(&reset_pending, 0, __ATOMIC_RELEASE);
        hdmiAudioStreamStop();
    } else if (command == 1 && phase == PA_OFF) {
        timer_hz = frequency();
        if (!psPaulaBusReady()) { result=11; }
        else if (!timer_hz || timer_hz > 100000000) { result = 9; }
        else {
            hdmiAudioStreamBatch(batch);
            unsigned status = hdmiAudioStreamStart(pcm,resyncPcm,pcmReady);
            if (status) { result = 100 + status; }
            else {
                paulaInit(&model, chip, sizeof(chip), PPC_PAULA_CLOCK_HZ);
                model.output_mask = 0; model.discard_output=mode!=0;
                for (unsigned i = 0; i < 4; i++) { register_mask[i] = 0; }
                consumed = pcm_shortages = snapshot_bytes = snapshot_reads = 0;
                snapshot_us = 0; snapshot_start = ticks(); service_tick=0; result = 0;
                quiesced = released = recovery_pending = 0; sink_waiting=1;
                phase = PA_SNAPSHOT;
                if (!psPaulaCapture(1)) { fault(12); }
                else if (mode==2) { origin=ticks(); phase=PA_RUNNING; }
            }
        }
    } else if (command == 1 && phase != PA_RUNNING && phase != PA_SNAPSHOT) { result = 8; }
    state[1] = result; state[2] = phase==PA_RUNNING && sink_waiting ? 5 : phase; state[3] = phase == PA_RUNNING;
    state[4] = PAULA_RATE; state[5] = PPC_PAULA_CLOCK_HZ;
    state[6] = __atomic_load_n(&observed, __ATOMIC_ACQUIRE); state[7] = consumed;
    state[8] = __atomic_load_n(&overflows, __ATOMIC_ACQUIRE);
    state[9] = model.shadow_misses; state[10] = pcm_shortages;
    state[11] = hdmi_underruns; state[12] = hdmi_errors;
    state[13] = snapshot_bytes; state[14] = snapshot_reads;
    state[15] = snapshot_us >> 32; state[16] = snapshot_us;
    state[17] = model.resyncs; state[18] = model.modulation_writes;
    state[19] = model.period_clamps; state[20] = model.late_events;
    state[21] = __atomic_load_n(&head, __ATOMIC_ACQUIRE) - __atomic_load_n(&tail, __ATOMIC_ACQUIRE);
    state[22] = generation; state[23] = 1; // invisible external DMA: unknown count, known limitation
    state[24] = model.frames >> 32; state[25] = model.frames;
    state[26] = model.dmacon; state[27] = model.intreq;
    hdmiAudioFeedState(state+74);
    psPaulaBusState(state+91); state[95]=__atomic_load_n(&guest_rtg_ready,__ATOMIC_ACQUIRE);
    state[96]=mode; state[97]=2;
    pair(state+98,__atomic_load_n(&observer_calls,__ATOMIC_RELAXED));
    pair(state+100,__atomic_load_n(&observer_samples,__ATOMIC_RELAXED));
    pair(state+102,__atomic_load_n(&observer_cycles,__ATOMIC_RELAXED));
    pair(state+104,__atomic_load_n(&observer_max,__ATOMIC_RELAXED));
    pair(state+106,__atomic_load_n(&dropped,__ATOMIC_RELAXED));
    state[108]=256; state[109]=__atomic_load_n(&observer_pmcr,__ATOMIC_RELAXED);
    audioPerfState(state+110);
    state[72] = model.led_filter; state[73] = (uint32_t)model.filter.clips;
    for (unsigned i = 0; i < 4; i++) {
        const struct PaulaChannel* c = &model.channel[i];
        unsigned off = 28 + i * 11;
        state[off] = c->state; state[off+1] = c->dma;
        state[off+2] = c->location; state[off+3] = c->pointer;
        state[off+4] = c->length; state[off+5] = c->remaining;
        state[off+6] = c->period; state[off+7] = c->volume;
        state[off+8] = c->words; state[off+9] = c->resyncs; state[off+10] = register_mask[i];
    }
}
#endif
