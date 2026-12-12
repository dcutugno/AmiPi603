/* MPL-2.0. Actual worker + fake bus/sink, same writes in full and silent. */
#define main stageCMain
#include "stage_c_render.c"
#undef main
#include "audio_perf.h"
static void enable_mode(unsigned mode)
{
    now=0; paulaHdmiCommand(3+mode,state); assert(!state[1] && state[96]==mode && state[97]==2);
    paulaHdmiCommand(1,state); assert(!state[1]);
    for (unsigned i=0;i<33000;i++) { paulaHdmiService(); paulaHdmiCommand(2,state); if (state[2]==2) { break; } }
    assert(state[2]==2 && provider);
    assert(state[14]==(mode==2?0:524288));
    paulaHdmiCommand(3+(mode+1)%3,state); assert(state[1]==8 && state[96]==mode);
}
static void disable(void)
{
    paulaHdmiCommand(0,state); paulaHdmiService(); paulaHdmiCommand(2,state); assert(state[2]==0);
}
int main(void)
{
    uint32_t reference[PAULA_STATE_WORDS];
    for (unsigned mode=0;mode<3;mode++) {
        enable_mode(mode);
        publish(0,0x100,0x7f0080ff,4);
        publish(0,0xdff0a0,0,2); publish(0,0xdff0a2,0x100,2);
        publish(0,0xdff0a4,2,2); publish(0,0xdff0a6,124,2); publish(0,0xdff0a8,63,2);
        publish(0,0xdff096,0x8201,2);
        // Next-loop pointer/length and mid-sample period/volume writes.
        publish(1,0xdff0a2,0x102,2); publish(1,0xdff0a4,1,2);
        publish(2,0xdff0a6,113,2); publish(2,0xdff0a8,48,2);
        unsigned audible=0;
        for (unsigned b=0;b<250;b++) {
            now=((uint64_t)((b+1)*192+480)*PAULA_PAL_HZ+PAULA_RATE-1)/PAULA_RATE;
            batch_provider(192);
            for (unsigned f=0;f<192;f++) { int16_t pcm[2]; provider(pcm); audible+=pcm[0]!=0; assert(!pcm[1]); }
            batch_provider(0);
        }
        paulaHdmiCommand(2,state); assert(!state[8] && !state[10] && !state[20]);
        if (!mode) { for (unsigned i=0;i<PAULA_STATE_WORDS;i++) { reference[i]=state[i]; } assert(audible); }
        else { assert(!audible); }
        if (mode==1) {
            for (unsigned i=17;i<28;i++) { assert(state[i]==reference[i] || i==22); }
            for (unsigned i=28;i<72;i++) { assert(state[i]==reference[i]); }
        }
        if (mode==2) { assert(state[6]==11 && !state[7] && !state[21] && state[107]>=11 && !state[17]); }
        disable();
    }
    puts("PASS full/silent/observer-only: exact channel state in silent, zero PCM, no observer queue/snapshot, off-first mode changes");
    return 0;
}
