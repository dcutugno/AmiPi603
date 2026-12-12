#!/usr/bin/env python3
"""MPL-2.0. Small MOD event generator: no GPL replay/player code.
First pattern: notes, volume Cxx and speed/tempo Fxx; other effects counted.
Independent golden: audition a real sample loop at a period found in its pattern,
compare FFT with direct rational indexing of the source sample (not the model).
"""
import cmath
import hashlib
import math
import pathlib
import struct
import subprocess
import sys
import wave
ROOT = pathlib.Path(__file__).resolve().parents[2]
OUT = pathlib.Path(sys.argv[1])
CLOCK, RATE = 3546895, 48000

from audio_reference import average, fft, peak, filtered_reference

def render(name, events, seconds):
    path = OUT / (name + '.events')
    events.sort(key=lambda e: e[0])
    path.write_text(''.join(f'{t} {a:x} {v:x} {w}\n' for t, a, v, w in events))
    raw, trace = OUT / (name+'.pcm'), OUT / (name+'.trace.csv')
    subprocess.run([str(OUT/'render'), str(path), str(raw), str(trace), str(int(seconds*RATE))], check=True)
    data = raw.read_bytes()
    stage_c, state_path = OUT/(name+'.stage-c.pcm'), OUT/(name+'.stage-c.state')
    subprocess.run([str(OUT/'stage_c_render'), str(path), str(stage_c), str(int(seconds*RATE)), str(state_path)], check=True)
    assert stage_c.read_bytes() == data, f'{name}: stage C differs from stage A'
    batched=OUT/(name+'.batched.pcm')
    subprocess.run([str(OUT/'stage_c_batch'), str(path), str(batched), str(int(seconds*RATE)), str(OUT/(name+'.batch.state'))],check=True)
    assert batched.read_bytes()==data, f'{name}: batched stage C differs from stage A'
    state = [int(x) for x in state_path.read_text().split()]
    # Independent DMACON edge counter, including master DMAEN and redundant sets.
    dmacon, resyncs = 0, [0]*4
    for t, address, value, width in events:
        if address == 0xdff096 and width == 2 and t*RATE <= int(seconds*RATE)*CLOCK:
            updated = dmacon | (value & 0x7fff) if value & 0x8000 else dmacon & ~value
            for ch in range(4):
                before = bool(dmacon & 0x200 and dmacon & (1<<ch))
                after = bool(updated & 0x200 and updated & (1<<ch))
                resyncs[ch] += after and not before
            dmacon = updated
    assert [state[37+ch*11] for ch in range(4)] == resyncs
    assert state[17] == sum(resyncs)
    print(f'PASS stage C vs A {name}: {len(data)//4} stereo frames byte-identical (single and batch); channel resyncs={resyncs}')
    with wave.open(str(OUT/(name+'.wav')), 'wb') as wav:
        wav.setnchannels(2); wav.setsampwidth(2); wav.setframerate(RATE); wav.writeframes(data)
    return struct.unpack('<' + str(len(data)//2) + 'h', data)

def run(path):
    if not path.exists():
        print(f'SKIP golden: missing {path.relative_to(ROOT)}'); return
    data = path.read_bytes()
    assert data[1080:1084] in (b'M.K.', b'M!K!', b'4CHN')
    orders = data[952:952+data[950]]
    patterns = max(orders)+1
    cursor, samples = 1084 + 1024*patterns, [None]
    memory = bytearray()
    for i in range(31):
        h = data[20+i*30:50+i*30]
        length, start, repeat = struct.unpack('>H', h[22:24])[0]*2, int.from_bytes(h[26:28], 'big')*2, int.from_bytes(h[28:30], 'big')*2
        payload = data[cursor:cursor+length]; assert len(payload) == length
        samples.append((0x1000+len(memory), length, start, repeat, h[25], payload))
        memory.extend(payload); cursor += length
    assert cursor <= len(data)
    writes = [(0, 0x1000+i, int.from_bytes(memory[i:i+2], 'big'), 2) for i in range(0, len(memory), 2)]
    pattern = data[1084+orders[0]*1024:1084+(orders[0]+1)*1024]
    events = list(writes); instruments = [0]*4; t = 0.; speed, tempo, unsupported = 6, 125, 0
    notes = []
    def reg(tick, ch, offset, value): events.append((round(tick*CLOCK), 0xdff0a0+ch*16+offset, value, 2))
    for row in range(64):
        for ch in range(4):
            a,b,c,d = pattern[row*16+ch*4:row*16+ch*4+4]
            sample, period, effect = (a & 240) | (c >> 4), ((a & 15)<<8)|b, c & 15
            if sample: instruments[ch] = sample
            sample = instruments[ch]
            if sample:
                addr,length,start,repeat,volume,payload = samples[sample]
                if period and length:
                    notes.append((sample, period))
                    events.append((round(t*CLOCK), 0xdff096, 1<<ch, 2))
                    reg(t,ch,0,addr>>16); reg(t,ch,2,addr&65535); reg(t,ch,4,length//2)
                    reg(t,ch,6,period); reg(t,ch,8,volume)
                    events.append((round((t+.0002)*CLOCK),0xdff096,0x8200|(1<<ch),2))
                    if repeat > 2 and start+repeat <= length:
                        reg(t+.001,ch,0,(addr+start)>>16); reg(t+.001,ch,2,(addr+start)&65535); reg(t+.001,ch,4,repeat//2)
                if effect == 12: reg(t,ch,8,min(d,64))
            if effect == 15 and d:
                if d < 32: speed = d
                else: tempo = d
            elif effect not in (0,12,15) or (effect == 0 and d): unsupported += 1
        t += speed * 2.5 / tempo
        if t >= 4: break
    render(path.name+'.pattern', events, t)
    subprocess.run([str(OUT/'drift'), str(OUT/(path.name+'.pattern.events')), str(int(t*RATE))], check=True)
    candidates = [(s,p) for s,p in notes if 4 <= samples[s][3] <= 131072 and samples[s][2]+samples[s][3] <= samples[s][1]]
    assert candidates, 'no bounded sample loop in first pattern'
    sample, period = candidates[0]
    addr,length,start,repeat,volume,payload = samples[sample]
    address = addr + start
    events = list(writes)
    for regaddr,value in ((0xa0,address>>16),(0xa2,address&65535),(0xa4,repeat//2),(0xa6,period),(0xa8,64),(0x96,0x8201)):
        events.append((0,0xdff000+regaddr,value,2))
    pcm = render(path.name+'.golden', events, 2)
    n = 32768
    actual = pcm[-2*n::2]
    assert all(v == 0 for v in pcm[1::2]), 'right channel leakage'
    loop = [b if b < 128 else b-256 for b in payload[start:start+repeat]]
    first = 468 * RATE
    def level(time):
        if time < first: return 0
        return loop[((time-first)//(period*RATE)) % repeat] * 128
    expected = [average(frame*CLOCK, (frame+1)*CLOCK, first, period*RATE, level)
                for frame in range(2*RATE)]
    box_data = (OUT/(path.name+'.golden.pcm.box')).read_bytes()
    box = struct.unpack('<'+str(len(box_data)//2)+'h',box_data)
    assert list(box[::2]) == expected and not any(box[1::2])
    expected = filtered_reference(expected)
    assert list(pcm[::2]) == expected
    expected = expected[-n:]
    ak, ahz = peak(actual); ek, ehz = peak(expected)
    max_error = max(abs(a-b) for a,b in zip(actual,expected))
    assert abs(ak-ek) <= 1 and max_error == 0, (ak, ek, max_error)
    print(f'PASS golden {path.relative_to(ROOT)} sha256={hashlib.sha256(data).hexdigest()}')
    print(f'  sample={sample} period={period} loop_bytes={repeat} FFT={ahz:.6f} Hz reference={ehz:.6f} Hz bin={RATE/n:.6f} Hz max_PCM_error={max_error}; right=0')
    print(f'  {t:.3f}s limited first-pattern replay; unsupported effects={unsupported}; WAV/events/DMA-transition trace: build/paula-hdmi/{path.name}.*')
for name in ('MOD.Blue_Max','MOD.4mat'):
    path = ROOT/'tests/reference/mods'/name
    if path.is_file(): run(path)
    else: print('SKIP optional music fixture:', name)

# A distinct attack and loop: LC/LEN changes during the first block must not
# replace its remaining six bytes. Also exercise redundant sets and both edges.
fixture = [(0,0x100,0x10203040,4),(0,0x104,0x5060707f,4),(0,0x200,0x8080,2)]
for reg,value in ((0xa0,0),(0xa2,0x100),(0xa4,4),(0xa6,500),(0xa8,64),(0x96,0x8201)):
    fixture.append((0,0xdff000+reg,value,2))
fixture += [(20000,0xbfe001,0,1),(30000,0xbfe001,2,1),(1000,0xdff0a0,0,2),(1000,0xdff0a2,0x200,2),(1000,0xdff0a4,1,2),
            (2000,0xdff096,0x8201,2),(6000,0xdff096,0x200,2),(7000,0xdff096,0x8200,2),
            (8000,0xdff096,1,2),(9000,0xdff096,0x8001,2)]
pcm = render('mid-block-loop',fixture,0.01)
attack = [0x10,0x20,0x30,0x40,0x50,0x60,0x70,0x7f]
box_data = (OUT/'mid-block-loop.pcm.box').read_bytes()
box = struct.unpack('<'+str(len(box_data)//2)+'h',box_data)
led = [20000*RATE <= (frame+1)*CLOCK < 30000*RATE for frame in range(len(pcm)//2)]
assert list(pcm[::2]) == filtered_reference(box[::2],led)
for frame, sample in enumerate(box[::2]):
    start, end = frame*CLOCK, (frame+1)*CLOCK
    if 1000*RATE <= start and end <= 6000*RATE:
        def level(t):
            index = (t-468*RATE)//(500*RATE)
            return attack[index]*128 if index < 8 else -16384
        assert sample == average(start,end,468*RATE,500*RATE,level)
assert not any(pcm[1::2])
print('PASS stage-C mid-block LC/LEN: entire attack retained, new loop at block end, no extra resync')
