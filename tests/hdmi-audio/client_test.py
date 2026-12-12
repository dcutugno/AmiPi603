#!/usr/bin/env python3
"""MPL-2.0. Run the real CLI against a pipe-backed fake nc (no network)."""
import contextlib
import io
import os
import pathlib
import runpy
import struct
import sys
from unittest.mock import patch

CLIENT = pathlib.Path(__file__).resolve().parents[2] / 'tools/amipi603-console.py'

class FakeNc:
    def __init__(self, result=0, malformed=False, lost=False, legacy=False):
        fd, self.writer = os.pipe()
        self.stdout = os.fdopen(fd, 'rb', buffering=0)
        self.stdin = self
        self.requests = []
        self.result, self.malformed, self.lost = result, malformed, lost
        self.phase = 3
        self.legacy = legacy

    def write(self, request):
        self.requests.append(request)
        assert request in (b'O\0', b'O\1', b'O\2', b'O\3')
        if self.lost:
            os.close(self.writer); self.writer = None
            return
        if request[1] == 0: self.phase = 4
        if request[1] in (1, 3): self.phase = 1
        if request[1] == 2 and self.phase in (1, 4): self.phase = 3 if self.phase == 1 else 0
        values = [1, self.result, self.phase, int(self.phase == 3), 48000, 148500000, 6144, 148500,
                  1, 123, 0, 7, 4, 0x3028, 16, 0, 0, 1, 0, 0, 0, 0, 0, 0]
        if self.legacy is not True:
            raw = [0x3028, 0x10015, 16, 0x21002003, 0x1001800, 148500, 148500,
                   0x20900, 2250 << 8, 0x10101c1c, 0x10, 0xc000003, 0]
            raw += [0xa0184, 0xd1153] + [0] * 7
            values[0] = 2 if self.legacy=="v2" else 3 if self.legacy=="v3" else 4 if self.legacy=="v4" else 5
            values += [1] + raw + raw + [1, int(self.phase != 0), 1,
                                       2 if self.phase == 0 else 0, 148500000, int(self.phase != 0)]
            if values[0]>=3: values += [1, 48000, 28000, 3, 0]
            if values[0]>=4: values += [12, 40, 1, 0x76400000, 0x7000, 104, 0x7ef5, 1, 0x76400000, 0, 0xfe007c00]
            if values[0]>=5: values += [4]
        payload = b'' if self.malformed else struct.pack('>' + str(len(values)) + 'I', *values)
        os.write(self.writer, b'O' + struct.pack('>H', len(payload)) + payload)

    def kill(self):
        if self.writer is not None: os.close(self.writer)
        self.stdout.close()

def run(args, **kwargs):
    nc = FakeNc(**kwargs)
    output = io.StringIO()
    with patch('subprocess.Popen', return_value=nc), patch('time.sleep'), \
         patch.object(sys, 'argv', [str(CLIENT), 'test.invalid', 'hdmi-tone'] + args), \
         contextlib.redirect_stdout(output):
        try: runpy.run_path(str(CLIENT), run_name='__main__')
        except SystemExit as exc: code = exc.code
        else: raise AssertionError('CLI did not exit')
    return nc.requests, output.getvalue(), code

for action, byte in (('on', 1), ('off', 0), ('state', 2), ('takeover', 3)):
    requests, output, code = run([action])
    assert requests[0] == b'O' + bytes([byte]) and code == 0
    assert requests.count(requests[0]) == 1
    assert 'dma=1 ring_lead_ms=48.000 ring_min_ms=28.000 recoveries=3 dma_reason=0' in output
    assert 'auto_restarts=4' in output
    assert 'dma_channel=12 dma_bits=40 dma_phys=0x0176400000 dma_dt_mask=0x00007000' in output
    assert 'dma_legacy_reason=104:physical-range-or-alignment' in output
    assert 'samples_fed=4294967419' in output and 'fifo_underruns=7' in output
    assert 'pixel_clock=148500000' in output and 'audio_errors=0x00000004' in output
    if byte != 2: assert requests[1:] == [b'O\2']
    assert 'live_readback=valid live_pixel_clock=148500000' in output
    assert 'HA_CTL(MAI_CTL)=0x00003028 HA_RAM_CFG=0x00010015 HA_RAM_STATUS=0x00000010' in output
    assert 'AUDIO_PACKET_CONFIG=0x21002003' in output and 'ACR_CRP=0x01001800' in output
    assert 'live_acr: N=6144 CTS0=148500 CTS1=148500 rate_from_cts0=48000.000000' in output
    assert 'saved_infoframe: 000a0184 000d1153' in output
    if byte == 0: assert 'restore=audio-disabled-no-producer' in output
for args in ([], ['yes'], ['on', 'extra']):
    requests, output, code = run(args)
    assert not requests and code != 0
for kwargs in ({'result': 255}, {'malformed': True}, {'lost': True}):
    requests, output, code = run(['on'], **kwargs)
    assert requests == [b'O\1'] and code != 0
requests, output, code = run(['state'], legacy=True)
assert code == 0 and 'firmware protocol v1' in output
requests, output, code = run(['takeover'], lost=True)
assert requests == [b'O\3'] and code != 0
print('PASS CLI: on/off/state/takeover, live and saved raw registers, ACR arithmetic, restore reason,')
print('     async completion, legacy v1 readback notice, disabled/malformed/lost replies, no mutation retry')

requests, output, code = run(['state'], legacy='v2')
assert code == 0 and 'live_readback=valid' in output

requests, output, code = run(['state'], legacy='v3')
assert code == 0 and 'dma=1' in output and 'dma_phys=' not in output

requests, output, code = run(['state'], legacy='v4')
assert code == 0 and 'dma_phys=' in output and 'auto_restarts=' not in output
