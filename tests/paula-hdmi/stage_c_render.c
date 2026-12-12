/* MPL-2.0. Feed the exact stage-A event file through the public stage-C
 * command/observer/service entry points and its registered PCM callback.
 * Only bus, sink and clock are mocked; the queue and worker are production code. */
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "paula_hdmi.h"
#include "paula_model.h"
#include "hdmi_audio.h"
static uint8_t physical[PAULA_CHIP_BYTES];
static uint64_t now;
static unsigned cia_pra = 2;
static void (*provider)(int16_t[2]);
static void (*batch_provider)(unsigned);
void hdmiAudioStreamBatch(void (*batch)(unsigned)) { batch_provider=batch; }
static uint32_t state[PAULA_STATE_WORDS];
uint64_t paulaTestTicks(void) { return now; }
uint64_t paulaTestFrequency(void) { return PAULA_PAL_HZ; }
unsigned paulaTestCore(void) { return 2; }
unsigned hdmiAudioStreamStart(void (*pcm)(int16_t[2]), void (*resync)(void), unsigned (*ready)(void)) { (void)ready; (void)resync; provider = pcm; return 0; }
void hdmiAudioFeedState(uint32_t state[17]) { for (unsigned i=0;i<17;i++) { state[i]=0; } }
void hdmiAudioStreamStop(void) { provider = NULL; }
unsigned hdmiAudioStreamState(uint32_t* underruns, uint32_t* errors)
{
    *underruns = *errors = 0;
    return provider ? 2 : 3;
}
static unsigned bus_ready=1;
unsigned psPaulaBusReady(void) { return bus_ready; }
void psPaulaBusState(uint32_t state[4]) { state[0]=bus_ready; state[1]=state[2]=state[3]=0; }
unsigned psPaulaCapture(unsigned on) { paulaHdmiCapture(on); return 1; }
/* The rendered streams start with DMA off, as DMACONR would read before the player. */
unsigned psPaulaSeedCia(void) { paulaHdmiObserve(0xbfe001, cia_pra, 1); return 1; }
unsigned psPaulaSeedDmacon(void) { paulaHdmiObserve(0xdff096, 0x8000, 2); return 1; }
unsigned psPaulaSnapshot(uint32_t address, unsigned words)
{
    assert(address + words*4 <= PAULA_CHIP_BYTES);
    for (unsigned i = 0; i < words; i++, address += 4) {
        uint32_t value = ((uint32_t)physical[address]<<24) | ((uint32_t)physical[address+1]<<16) |
                         ((uint32_t)physical[address+2]<<8) | physical[address+3];
        paulaHdmiObserve(address, value, 4);
    }
    return words;
}
static void publish(uint64_t time, unsigned address, unsigned value, unsigned bytes)
{
    assert(time >= now); now = time;
    // The simulated real bus changes RAM before its observer sees the write.
    if (address < PAULA_CHIP_BYTES) {
        for (unsigned i = 0; i < bytes && address+i < PAULA_CHIP_BYTES; i++) {
            physical[address+i] = value >> (8*(bytes-i-1));
        }
    }
    if (address == 0xbfe001 && bytes == 1) { cia_pra = value; }
    paulaHdmiObserve(address, value, bytes);
}
int main(int argc, char** argv)
{
    assert(argc == 5);
    FILE* input = fopen(argv[1], "r"); FILE* output = fopen(argv[2], "wb");
    FILE* status = fopen(argv[4], "w"); assert(input && output && status);
    unsigned frames = (unsigned)strtoul(argv[3], NULL, 10);
    uint64_t time; unsigned address, value, bytes;
    int more = fscanf(input,"%" SCNu64 " %x %x %u",&time,&address,&value,&bytes) == 4;
    paulaHdmiCommand(1, state); assert(!state[1] && state[2] == 1 && provider);
    // The fixture loads samples at timestamp zero. Process these through the
    // real capture path during snapshot, in bounded batches (not a queue bypass).
    unsigned batch = 0;
    while (more && !time) {
        publish(time,address,value,bytes);
        if (++batch % 128 == 0) { paulaHdmiService(); }
        more = fscanf(input,"%" SCNu64 " %x %x %u",&time,&address,&value,&bytes) == 4;
    }
    for (unsigned i = 0; i < 33000; i++) {
        paulaHdmiService(); paulaHdmiCommand(2,state);
        assert(!state[1]);
        if (state[2] == 2) { break; }
    }
    assert(state[2] == 2 && state[14] == 524288 && now == 0);
    for (unsigned i = 0; i < frames; i++) {
        // Publish events in real wall-clock order, ten ms ahead of rendering.
        // Choosing CCK timer ticks makes event timestamp conversion exact.
        unsigned end=i+1;
#ifdef PAULA_BATCH_TEST
        end=(i/192+1)*192; if (end>frames) { end=frames; }
#endif
        uint64_t wall = ((uint64_t)(end+480)*PAULA_PAL_HZ + PAULA_RATE-1)/PAULA_RATE;
        while (more && time <= wall) {
            publish(time,address,value,bytes);
            more = fscanf(input,"%" SCNu64 " %x %x %u",&time,&address,&value,&bytes) == 4;
        }
        now = wall; paulaHdmiService(); assert(provider);
#ifdef PAULA_BATCH_TEST
        if (!(i%192)) { batch_provider(end-i); }
#endif
        int16_t pcm[2]; provider(pcm);
#ifdef PAULA_BATCH_TEST
        if (i+1==end) { batch_provider(0); }
#endif
        for (unsigned ch = 0; ch < 2; ch++) {
            fputc(pcm[ch]&255,output); fputc((uint16_t)pcm[ch]>>8,output);
        }
    }
    paulaHdmiCommand(2,state);
    assert(!state[1] && state[2] == 2 && !state[8] && !state[9] && !state[10] && !state[20]);
    assert(state[25] == frames && state[24] == 0);
    for (unsigned i = 0; i < PAULA_STATE_WORDS; i++) { fprintf(status,"%u\n",state[i]); }
    fclose(input); fclose(output); fclose(status);
    return 0;
}
