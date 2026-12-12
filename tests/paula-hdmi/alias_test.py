#!/usr/bin/env python3
"""MPL-2.0. Stationary-window non-harmonic FFT energy during a stepped pitch sweep.
Exclude DC and +/-5 bins around every in-band integer harmonic; normalize by
+/-5 bins around the fundamental. Both paths use the same quantized waveform,
clock, startup discard and Hann window. No analog filter participates here.
"""
import math
import pathlib
import struct
import subprocess
import sys
from audio_reference import fft
OUT = pathlib.Path(sys.argv[1])
N, RATE = 65536, 48000
window = [0.5-0.5*math.cos(2*math.pi*i/(N-1)) for i in range(N)]
def energies(samples, fundamental):
    avg = sum(samples)/N
    spectrum = fft([(v-avg)*w for v,w in zip(samples,window)])
    power = [abs(v)**2 for v in spectrum[:N//2]]
    excluded = set(range(6))
    main = set()
    for harmonic in range(1,int((RATE/2)/fundamental)+1):
        center = round(harmonic*fundamental*N/RATE)
        bins = set(range(max(1,center-5),min(N//2,center+6)))
        excluded.update(bins)
        if harmonic == 1: main = bins
    return sum(v for i,v in enumerate(power) if i not in excluded),sum(power[i] for i in main)
for standard,CLOCK in (('PAL',3546895),('NTSC',3579545)):
    for shape in ('sine','square'):
        totals = [0.,0.,0.,0.]
        gains = []
        for per in (113,124,140,160,192,224,256,320,428):
            path = OUT/f'alias-{standard}-{shape}-{per}.pcm'
            subprocess.run([str(OUT/'alias_render'),str(per),str(int(shape=='square')),str(N),str(path),str(CLOCK)],check=True)
            data = struct.unpack('<'+str(N*2)+'h',path.read_bytes())
            p,f = energies(data[::2],CLOCK/(16*per))
            b,g = energies(data[1::2],CLOCK/(16*per))
            point,box = 10*math.log10(p/f),10*math.log10(b/g)
            improvement = point-box; gains.append(improvement)
            for i,v in enumerate((p,f,b,g)): totals[i]+=v
            print(f'alias {standard} {shape} PER={per}: point={point:.3f} dBc box={box:.3f} dBc improvement={improvement:.3f} dB')
            assert improvement >= 3.0, (shape,per,improvement)
        p,f,b,g = totals
        print(f'PASS {standard} {shape} stepped sweep 113..428: point={10*math.log10(p/f):.3f} dBc box={10*math.log10(b/g):.3f} dBc; minimum improvement={min(gains):.3f} dB >= 3 dB')
