/* MPL-2.0. Disabling automatic fallback must fail closed without FIFO writes. */
#define main hdmiBaselineMain
#include "driver_test.c"
#undef main
int main(void)
{
    regs[HA_RAM_CFG/4]=0x10000; regs[HA_HOTPLUG/4]=1; clockMode(148500000);
    command(1); hdmiAudioService(); command(2);
    assert(state[1]==11 && !state[3] && !data_writes && !state[HA_STATE_DMA]);
    command(0); hdmiAudioService(); command(2); assert(!state[2]);
    puts("PASS automatic polled fallback OFF: DMA unavailable fails closed, no FIFO write");
    return 0;
}
