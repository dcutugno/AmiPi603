#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Check the original minirom format and board memory contract. Hardware boot is a separate acceptance gate."""
from pathlib import Path
import re, struct
root = Path(__file__).resolve().parents[2]
import os, sys
image = Path(os.environ.get('MINIROM_IMAGE', root / 'build/artifacts/minirom.bin'))
if not image.is_file():
    image = root / 'build/minirom/minirom.bin'
if not image.is_file():
    print('SKIP minirom binary structure: build minirom or set MINIROM_IMAGE')
    sys.exit(0)
r = image.read_bytes()
BASE = 0xf00000
assert r[:2] == b'\x11\x11', 'Kickstart looks for 0x1111 at 0x00f00000'
assert r[2:8] == bytes.fromhex('13fc00ff00f6') and r[10:12] == b'\x4e\xd5', 'entry: one register write, then jmp (a5)'
tags = []
for o in range(0, len(r) - 26, 2):
    if r[o:o+2] == b'\x4a\xfc' and struct.unpack('>I', r[o+2:o+6])[0] == BASE + o:
        end, flags, ver, typ, pri, name, ids, init = struct.unpack('>IBBBbIII', r[o+6:o+26])
        assert BASE + o < init < end <= BASE + len(r) and flags == 2, hex(o)
        tags.append((pri, r[name - BASE:].split(b'\0')[0].decode()))
assert tags == [(120, 'amigappc.memory'), (106, 'amigappc.board')], tags
# the size register: 16MB units from the board model, and what the ROM adds from it
b = (root / 'firmware/src/boards/blizzardppc.c').read_text()
assert re.search(r'case 8:\s+return RAM_SIZE >> 24;', b), 'register 0x40 of the board model'
s = (root / 'firmware/minirom/minirom.S').read_text()
tail = int(re.search(r'\.equ\s+RAM_TAIL, (0x[0-9a-f]+)', s).group(1), 16)
for size in (0x10000000, 0x20000000):
    assert ((size >> 24) << 24) - tail == size - 0x80000
print('mini ROM %d bytes, residents %s\nPASS' % (len(r), tags))
