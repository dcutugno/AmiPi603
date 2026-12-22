/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
/* Included by pi5_pcm.c. One serialized producer (PI5_GUARD) and one
 * consumer (CPU 2). The observer never initiates a physical bus access. */
#include "../raspi/paula_model.h"
#define PA_QUEUE 32768u
struct PaWrite { uint64_t stamp; unsigned addr, value, bytes; };
static struct PaWrite queue[PA_QUEUE];
static uint8_t shadow[PAULA_CHIP_BYTES];
static struct PaulaModel pa;
static unsigned in_pos,out_pos,display,pa_reset,pa_boot,pa_active,overflow;
static unsigned pa_stats[PA5_END],left,right,peak_l,peak_r,audio_regs;
static uint64_t first_us,autostart_us;
void pi5PaulaDisplay(void) { if (!LOAD(display)) STORE(display,1); }
void pi5PaulaReset(void) { STORE(pa_reset,1); }

void pi5PaulaObserve(uint32_t a,uint32_t v,unsigned bytes)
{
    a&=0xffffff;
    if (a>=PAULA_CHIP_BYTES && a!=0xbfe001) {
        if ((a&0xfff000)!=0xdff000 || (a&0x1fe)+bytes<=0x96 || (a&0x1fe)>=0xe0) return;
    }
    unsigned h=LOAD(in_pos);
    if (h-LOAD(out_pos)>=PA_QUEUE) {
        STORE(overflow,LOAD(overflow)+1);
        return;
    }
    struct PaWrite *q=&queue[h&(PA_QUEUE-1)];
    q->stamp=now(); q->addr=a; q->value=v; q->bytes=bytes;
    STORE(in_pos,h+1);
}
static uint64_t pa_time(uint64_t us)
{
    uint64_t delta=us>first_us ? us-first_us : 0;
    uint64_t scale=(uint64_t)PPC_PAULA_CLOCK_HZ*PAULA_RATE;
    return delta/1000000*scale+(delta%1000000)*scale/1000000;
}
static unsigned pa_read(unsigned key)
{
    if (key==PA5_OWNER) return LOAD(pa_active);
    if (key==PA5_DROP) return LOAD(overflow);
    if (key==PA5_BACKLOG) return LOAD(in_pos)-LOAD(out_pos);
    return LOAD(pa_stats[key]);
}
static void pa_render(uint64_t us)
{
    /* Keep a short history so the producer can finish publishing a write
     * coincident with an output sample. Limit work per housekeeper pass. */
    if (!first_us) {
        uint64_t begin=us;
        if (LOAD(in_pos)!=LOAD(out_pos)) begin=queue[LOAD(out_pos)&(PA_QUEUE-1)].stamp;
        first_us=begin ? begin : 1;
        paulaInit(&pa,shadow,sizeof shadow,PPC_PAULA_CLOCK_HZ);
    }
    if (us<first_us+4000) return;
    uint64_t until=pa_time(us-4000);
    unsigned budget=48;
    for (unsigned i=0;i<8;i++) {
        uint64_t end=pa.frame_time+pa.clock_hz;
        if (end>until) return;
        unsigned r=LOAD(out_pos);
        while (r!=LOAD(in_pos)) {
            const struct PaWrite *q=&queue[r&(PA_QUEUE-1)];
            uint64_t t=pa_time(q->stamp);
            if (t>end) break;
            if (!budget--) return;
            if ((q->addr&0xfff000)==0xdff000 && (q->addr&0x1fe)>=0xa0) audio_regs++;
            paulaWrite(&pa,t,q->addr,q->value,q->bytes);
            STORE(out_pos,++r);
        }
        int16_t pcm[2];
        paulaFrame(&pa,pcm);
        unsigned phase=LOAD(report[PC_PHASE]);
        if (LOAD(pa_active) && (phase==PCM_READY || phase==PCM_STARTING ||
            phase==PCM_WAIT_SLOT || phase==PCM_PLAYING) && pending()<PCM_SIZE) {
            unsigned h=LOAD(head);
            data[h&(PCM_SIZE-1)]=(unsigned)(uint16_t)pcm[0]<<16|(uint16_t)pcm[1];
            STORE(head,h+1);
            unsigned l=pcm[0]<0 ? -pcm[0] : pcm[0],rgt=pcm[1]<0 ? -pcm[1] : pcm[1];
            if (l) left++;
            if (rgt) right++;
            if (l>peak_l) peak_l=l;
            if (rgt>peak_r) peak_r=rgt;
        }
        if (!(pa.frames&255)) {
            unsigned words=0;
            for (unsigned j=0;j<4;j++) words+=pa.channel[j].words;
            STORE(pa_stats[PA5_WORDS],words);
            STORE(pa_stats[PA5_DMACON],pa.dmacon);
            STORE(pa_stats[PA5_WRITES],pa.writes);
            STORE(pa_stats[PA5_AUDIO],audio_regs);
            STORE(pa_stats[PA5_LATE],pa.late_events);
            STORE(pa_stats[PA5_CLIP],pa.filter.clips);
            STORE(pa_stats[PA5_LEFT],left);
            STORE(pa_stats[PA5_RIGHT],right);
            STORE(pa_stats[PA5_PEAK_L],peak_l);
            STORE(pa_stats[PA5_PEAK_R],peak_r);
        }
    }
}
static unsigned pa_control(unsigned op,unsigned s)
{
    uint64_t us=now();
    if (LOAD(pa_reset) && __atomic_exchange_n(&pa_reset,0,__ATOMIC_ACQ_REL)) {
        STORE(out_pos,LOAD(in_pos)); first_us=0;
        STORE(display,0); autostart_us=0; pa_boot=0;
        STORE(overflow,0); STORE(pa_active,0);
        return PCM_STOP;
    }
    pa_render(us);
    if (op==PCM_STOP) { pa_boot=1; STORE(pa_active,0); return op; }
    if ((s==PCM_FAULT && pa_boot) || LOAD(overflow)) {
        if (LOAD(pa_active)) {
            STORE(pa_active,0);
            /* A FIFO underrun (the core was busy elsewhere) is not lasting: start again as after boot */
            if (s==PCM_FAULT && LOAD(report[PC_REASON])==PCM_FIFO) { pa_boot=0; autostart_us=0; }
            return s==PCM_FAULT ? 0 : PCM_STOP;
        }
        return op==PA5_ON ? 0 : op;
    }
    if (op==PCM_PROBE && !LOAD(pa_active)) pa_boot=1;
    if (!pa_boot && LOAD(display)) {
        if (!autostart_us) autostart_us=us+5000000;
        if (us>=autostart_us && !op && (s==PCM_IDLE || s==PCM_FAULT)) op=PA5_ON;
    }
    if (op==PA5_ON && (s==PCM_IDLE || s==PCM_FAULT) && LOAD(display)) {
        pa_boot=1; left=right=peak_l=peak_r=0;
        STORE(pa_active,1);
        return PCM_PROBE;
    }
    if (LOAD(pa_active)) return s==PCM_READY && pending()>=2048 ? PCM_START : 0;
    return op==PA5_ON ? 0 : op;
}
