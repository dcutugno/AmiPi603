#!/usr/bin/env python3
"""MPL-2.0. Exercise the real CLI with a pipe-backed fake nc; no sockets/network."""
import contextlib
import io
import os
import pathlib
import runpy
import struct
import sys
from unittest.mock import patch

CLIENT = pathlib.Path(__file__).resolve().parents[2] / 'tools' / 'amipi603-console.py'


class FakeNc:
    def __init__(self, status=0):
        read_fd, self.write_fd = os.pipe()
        self.stdout = os.fdopen(read_fd, 'rb', buffering=0)
        self.stdin = self
        self.requests = []
        self.log = b'old log\n'
        self.status = status

    def write(self, request):
        self.requests.append(request)
        if self.write_fd is None:
            return
        if request[:1] == b'L':
            offset = struct.unpack('>I', request[1:])[0]
            # Small chunks exercise multi-packet log collection.
            payload = struct.pack('>II', len(self.log), offset) + self.log[offset:offset + 7]
        elif request[:1] == b'G':
            if self.status is None:
                os.close(self.write_fd)
                self.write_fd = None
                return
            self.log += b'[V3D] RESULT ' + (b'PASS\n' if self.status == 0 else b'FAIL\n')
            payload = bytes([self.status])
        else:
            raise AssertionError(request)
        os.write(self.write_fd, request[:1] + struct.pack('>H', len(payload)) + payload)

    def kill(self):
        if self.write_fd is not None:
            os.close(self.write_fd)
        self.stdout.close()


def run(step, status=0):
    nc = FakeNc(status)
    output = io.StringIO()
    with patch('subprocess.Popen', return_value=nc), patch.object(sys, 'argv', [str(CLIENT), 'test.invalid', 'v3d'] + step):
        with contextlib.redirect_stdout(output):
            try:
                runpy.run_path(str(CLIENT), run_name='__main__')
            except SystemExit as exc:
                code = exc.code
            else:
                raise AssertionError('CLI did not exit')
    return nc.requests, output.getvalue(), code


for step in range(12):
    requests, output, code = run([str(step)])
    assert [r for r in requests if r[:1] == b'G'] == [b'G' + bytes([step])]
    assert output == '[V3D] RESULT PASS\n' and code == 0
requests, _, _ = run([])
assert b'G\x00' in requests
print('PASS CLI steps 0..11, default 0, one G request, only new log lines')
for status in (1, 2, 255):
    requests, output, code = run(['3'], status)
    assert output == '[V3D] RESULT FAIL\n' and code == 1
    assert len([r for r in requests if r[:1] == b'G']) == 1
for bad in ('12', '-1', 'clear'):
    requests, _, code = run([bad])
    assert requests == [] and isinstance(code, str)
print('PASS CLI failure/disabled status and invalid step rejection')
requests, _, code = run(['3'], None)
assert len([r for r in requests if r[:1] == b'G']) == 1 and isinstance(code, str)
print('PASS CLI transport EOF exits without replaying G')

# Check routing policy directly in the real source: the driver also enforces core 2 at runtime.
rc = (CLIENT.parents[1] / 'firmware/src/raspi/rc.c').read_text()
assert "p[0] != 'G'" in rc and 'n >= 44 && f[38] == 0 && f[39] == 10 && p[1] <= 11 ? v3dExperiment(p[1]) : 2' in rc
print('PASS RC G length/step gate and host-fault allowlist')

# Every existing property transaction must participate, from filling FBReq to reading its answer.
source = (CLIENT.parents[1] / 'firmware/src/raspi/support_rpi.c').read_text()
import re
functions = ('mbox_property', 'mbox_property_first', 'get_board_mac', 'get_clock_rate', 'get_max_clock_rate',
             'get_min_clock_rate', 'set_clock_rate', 'get_vc_memory', 'get_display_size',
             'enable_unicam_domain', 'init_display')
for name in functions:
    match = re.search(r'(?:uint32_t|void|struct Size) ' + name + r'\([^)]*\)\n\{', source)
    start = end = match.end()
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    body = source[start:end-1]
    assert body.index('mailboxBegin()') < body.index('FBReq['), name
    assert body.rindex('rpiMailboxRelease()') > body.rindex('FBReq['), name
    assert body.count('mbox_recv(8)') == 1 and body.count('rpiMailboxRelease()') == 1, name
assert source.count('mbox_recv(8)') == len(functions)
print('PASS all eleven legacy mailbox transactions reserve shared transport and FBReq')
