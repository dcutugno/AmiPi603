#!/usr/bin/env python3
"""MPL-2.0. Measured IIR response versus analog RC and Butterworth design math."""
import math
import pathlib
import struct
import subprocess
import sys
from audio_reference import filter_coefficients
OUT=pathlib.Path(sys.argv[1]); FS=48000
fixed,led=filter_coefficients(); fc=1/(2*math.pi*680*6800e-12)
print(f'filter coefficients Q30: fixed={fixed}, LED={led}; physical fixed corner={fc:.6f} Hz')
def gain(hz,on):
    path=OUT/f'filter-{hz}-{on}.pcm'
    subprocess.run([str(OUT/'filter_probe'),str(hz),str(on),str(path)],check=True)
    data=struct.unpack('<48000h',path.read_bytes())
    w=2*math.pi*hz/FS
    re=sum(v*math.cos(w*i) for i,v in enumerate(data)); im=sum(v*math.sin(w*i) for i,v in enumerate(data))
    return 20*math.log10(2*math.hypot(re,im)/(len(data)*12000))
for hz in (100,1000,3300,6600,10000,16000,20000,23500):
    off,on=gain(hz,0),gain(hz,1)
    analog=-10*math.log10(1+(hz/fc)**2)
    # Fixed corner is above Nyquist; validate audible-band fit, not a fictional
    # 34 kHz sine sampled at 48 kHz. The model's matched pole sets that corner.
    assert abs(off-analog)<0.40,(hz,off,analog)
    k=math.tan(math.pi*3300/FS); ratio=math.tan(math.pi*hz/FS)/k
    expected=-10*math.log10(1+ratio**4)
    # At 23.5 kHz the designed output is below one PCM LSB. Quantization
    # dominates relative dB error; retain the fixed-stage check there and
    # verify the LED residual is below -80 dBc instead of fitting that floor.
    if hz <= 20000:
        assert abs(on-off-expected)<0.12,(hz,on-off,expected)
    else:
        assert on < -80,(hz,on)
    if hz==3300: assert abs(on-off+3.0103)<0.005
    print(f'filter {hz} Hz: fixed={off:.4f} dB (analog={analog:.4f}); LED additional={on-off:.4f} dB (design={expected:.4f})')
subprocess.run([str(OUT/'filter_probe')],check=True)
print('PASS fixed RC error <0.40 dB through 23.5 kHz; LED response error <0.12 dB through 20 kHz, -3.0103 dB at 3300 Hz; 23.5 kHz residual below -80 dBc (PCM quantization floor)')
