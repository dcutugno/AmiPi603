/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * See http://mozilla.org/MPL/2.0/. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "hdmi_audio_signal.h"

static void clocks(void)
{
    const unsigned hz[] = {25175000, 25200000, 27000000, 40000000, 65000000,
                           74250000, 108000000, 148500000, 154000000};
    const unsigned expected_cts[] = {28125, 25200, 27000, 40000, 65000,
                                     74250, 108000, 148500, 154000};
    for (unsigned i = 0; i < sizeof(hz)/sizeof(*hz); i++) {
        uint32_t n, cts;
        assert(hdmiAudioAcr(hz[i], &n, &cts));
        assert(n == (i ? 6144u : 6864u) && cts == expected_cts[i]);
        // Independent recovered sample rate, including the HDMI 25.175 table entry.
        assert(fabs((double)hz[i] * n / (128.0 * cts) - 48000) < (i ? 0.0001 : 0.4));
        unsigned div = (3000000000ULL + 10ULL*hz[i]-1)/(10ULL*hz[i]);
        uint32_t offset = ((uint64_t)hz[i]*10*div*(1u<<21))/54000000;
        unsigned decoded = hdmiAudioPixelClock(offset | 0x80000000u, div<<8, 2u<<24, 0x2060, 0x2000, 1);
        assert(abs((int)decoded-(int)hz[i]) <= 1);
        assert(hdmiAudioAcr(decoded, &n, &cts));
        assert(fabs((double)decoded * n / (128.0*cts) - 48000) < 1);
        printf("clock=%u readback=%u N=%u CTS=%u recovered=%.6f Hz\n", hz[i], decoded, n, cts,
               (double)decoded*n/(128.0*cts));
    }
    uint32_t n, c;
    assert(!hdmiAudioAcr(0, &n, &c)); assert(!hdmiAudioAcr(400000000, &n, &c));
    assert(!hdmiAudioPixelClock(0, 0, 0, 0, 0, 0));
    assert(!hdmiAudioPixelClock(0x90000000, 0x300, 2u<<24, 0x21a0, 0x2000, 1));
    assert(!hdmiAudioPixelClock(0x90000000, 0x300, 1u<<24, 0x2060, 0x2000, 1));
    // Arbitrary measured clock: rounding error <= 1/2 CTS count.
    assert(hdmiAudioAcr(64999321, &n, &c));
    assert(fabs((double)64999321*n/(128.0*c)-48000) < 0.5);
}

static void formats(void)
{
    uint32_t packet[9]; uint8_t bytes[14]; unsigned sum = 0;
    hdmiAudioInfoframe(packet);
    for (unsigned i=0; i<3; i++) { bytes[i] = packet[0] >> (8*i); }
    for (unsigned i=0; i<11; i++) {
        unsigned pair=i/7, k=i%7;
        bytes[i+3] = packet[1+2*pair+(k>=4)] >> (8*(k>=4?k-4:k));
    }
    for (unsigned i=0; i<14; i++) { sum+=bytes[i]; }
    assert(!(sum&255));
    assert(bytes[0]==0x84 && bytes[1]==1 && bytes[2]==10 && bytes[3]==0x53);
    assert(bytes[4]==0x11 && bytes[5]==0x0d && bytes[7]==0);
    for (unsigned ch=0; ch<2; ch++) {
        uint8_t cs[24]={0};
        for (unsigned f=0; f<192; f++) {
            cs[f/8] |= hdmiAudioStatusBit(f,ch)<<(f%8);
            for (int sample=-32768; sample<=32767; sample+=257) {
                uint32_t w=hdmiAudioSubframe(sample,f,ch);
                assert((int16_t)(w>>12)==sample);
                assert((w&15)==(f?0u:8u));
                assert(!(__builtin_popcount(w>>4)&1));
                assert(((w>>30)&1)==hdmiAudioStatusBit(f,ch));
                assert(!(w & 0x30000ff0)); // V/U and unused sample LSBs.
            }
        }
        assert(cs[0]==4 && cs[1]==0 && cs[2]==(ch+1)*16 && cs[3]==2 && cs[4]==0xd2);
        for (unsigned i=5;i<24;i++) { assert(!cs[i]); }
    }
    puts("PASS infoframe checksum/layout; 384 channel-status bits; PCM placement and parity");
}

static void tones(void)
{
    struct HdmiTone t={0}; unsigned crossings[2]={0}, peaks[2]={0};
    double power[2]={0}; int16_t prev[2]={0};
    for (unsigned frame=0; frame<192000; frame++) {
        int16_t pcm[2]; hdmiAudioTone(&t,pcm);
        unsigned ch=(frame/48000)&1;
        assert(pcm[1-ch]==0);
        if (frame<96000) {
            if (prev[ch]<=0 && pcm[ch]>0) { crossings[ch]++; }
            prev[ch]=pcm[ch];
            unsigned peak=abs(pcm[ch]); if(peak>peaks[ch]) { peaks[ch]=peak; }
            power[ch]+=(double)pcm[ch]*pcm[ch];
        }
        double ideal=32767*pow(10,-12.0/20)*sin(2*acos(-1.0)*(ch?660:440)*(frame%48000)/48000);
        assert(fabs(pcm[ch]-ideal)<204); // 256-entry floor LUT, < one phase bin.
    }
    assert(t.frame==0 && t.phase==0);
    assert(crossings[0]==440 && crossings[1]==660);
    for (unsigned ch=0;ch<2;ch++) {
        double db=20*log10(peaks[ch]/32767.0);
        assert(fabs(db+12)<0.002);
        assert(fabs(sqrt(power[ch]/48000)/(peaks[ch]/sqrt(2.0))-1)<0.001);
        printf("tone %c: %u Hz peak=%u %.5f dBFS RMS=%.3f; inactive channel exactly zero\n",
               ch?'R':'L',crossings[ch],peaks[ch],db,sqrt(power[ch]/48000));
    }
}

static void ringTest(void)
{
    struct HdmiRing r={0};
    for(unsigned round=0;round<7;round++) {
        for(unsigned i=0;i<256;i++) { assert(hdmiAudioRingPush(&r,round*256+i)); }
        assert(!hdmiAudioRingPush(&r,0));
        for(unsigned i=0;i<256;i++) { assert(hdmiAudioRingPop(&r)==round*256+i); }
    }
    assert(r.fed==1792 && !r.count && !r.shortages);
    uint32_t silence=hdmiAudioRingPop(&r);
    assert(!(silence&0x0ffffff0) && r.shortages==1 && r.fed==1793);
    hdmiAudioAccountErrors(&r,0x8004); // both flags, one acknowledged batch
    hdmiAudioAccountErrors(&r,0); hdmiAudioAccountErrors(&r,2); // overflow is not underrun
    assert(r.underruns==1);
    hdmiAudioAccountErrors(&r,4); // a newly latched error after acknowledgement
    assert(r.underruns==2);
    r.fed=UINT32_MAX; hdmiAudioRingPop(&r); assert(r.fed==UINT64_C(0x100000000));
    puts("PASS ring wrap/full/empty, silence fallback, sticky-error underrun batches, 64-bit counters");
}
int main(void) { clocks(); formats(); tones(); ringTest(); return 0; }
