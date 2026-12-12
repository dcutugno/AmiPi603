#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Check a built driver ELF; an optional local interface table enables extra checks."""
import re
import struct
import sys

elf_path = sys.argv[1]
abi_path = sys.argv[2] if len(sys.argv) > 2 else None
data = open(elf_path, 'rb').read()
assert data[:6] == b'\x7fELF\x01\x02', 'not a 32-bit big-endian ELF'
e_type, e_machine = struct.unpack_from('>HH', data, 16)
shoff, = struct.unpack_from('>I', data, 32)
shentsize, shnum, shstrndx = struct.unpack_from('>HHH', data, 46)
sections = [struct.unpack_from('>IIIIIIIIII', data, shoff + i * shentsize) for i in range(shnum)]


def at(address, size=4):
    for _, kind, _, addr, offset, length, *_ in sections:
        if kind == 1 and addr <= address < addr + length:   # PROGBITS
            return data[offset + address - addr:offset + address - addr + size]
    return None


def word(address):
    b = at(address)
    return struct.unpack('>I', b)[0] if b else None


def string(address):
    out = b''
    while (c := at(address + len(out), 1)) and c != b'\0':
        out += c
    return out.decode('latin-1')


symtab = next(s for s in sections if s[1] == 2)
strtab = sections[symtab[6]]
symbols, functions = {}, {}
for i in range(symtab[5] // 16):
    name, value, size, info, _, _ = struct.unpack_from('>IIIBBH', data, symtab[4] + i * 16)
    end = data.index(b'\0', strtab[4] + name)
    text = data[strtab[4] + name:end].decode()
    symbols[text] = value
    if info & 15 == 2:
        functions[value] = text

fail = []
def check(ok, text):
    print(('ok   ' if ok else 'FAIL ') + text)
    if not ok:
        fail.append(text)

check(e_type == 2 and e_machine == 20, f'ELF executable for PowerPC (type {e_type}, machine {e_machine})')
check(any(s[1] == 4 for s in sections), 'relocations kept (SHT_RELA sections present)')

r = symbols['resident']
match, tag, end, flags, version, kind, pri, name, ident, init = struct.unpack('>HIIBBBbIII', at(r, 26))
check(match == 0x4afc and tag == r, f'resident: match word {match:04x}, points at itself')
check(flags == 0xa0, f'resident: flags {flags:02x} = RTF_NATIVE|RTF_AUTOINIT')
check(kind == 9 and version == 53, f'resident: NT_LIBRARY, version {version}')
check(string(name) == 'W3D_AmigaPPC.library', f'resident: name "{string(name)}", id "{string(ident)}"')

# rt_Init is the CreateLibrary tag list; one of its values is the NULL-terminated array of interface tag lists
def tags(address):
    out = []
    while (t := word(address)) not in (0, None) and len(out) < 16:
        out.append((t, word(address + 4)))
        address += 8
    return out

interfaces = {}
for _, value in tags(init):
    i = 0
    while value and (p := word(value + 4 * i)) not in (0, None) and i < 4:
        entries = tags(p)
        names = [string(v) for _, v in entries if v and at(v, 1) and string(v) in ('__library', 'main')]
        if names:
            interfaces[names[0]] = [v for _, v in entries]
        i += 1
check('__library' in interfaces, 'interface "__library" declared')
vectors = symbols['main_vectors']
check('main' in interfaces and vectors in interfaces['main'] and 1 in interfaces['main'],
      'interface "main": version 1, vector table is main_vectors')

# An independently supplied interface table is optional.
from pathlib import Path
if not abi_path or not Path(abi_path).is_file():
    print('SKIP optional interface-table comparison: no input supplied')
    sys.exit(1 if fail else 0)

# The table of the description: | offset | `Method(args)` | ... |
abi = open(abi_path, encoding='utf-8').read()
abi = abi[abi.index('### 2.2'):abi.index('### 2.3')]
expected = {int(m.group(1)): m.group(2) for m in re.finditer(r'^\| (\d+) \| `?(-?\w+)', abi, re.M)}
check(sorted(expected) == list(range(60, 396, 4)), f'description lists offsets 60..392 without gaps ({len(expected)} rows)')
bad = 0
for offset in sorted(expected):
    value = word(vectors + offset - 60)
    want = expected[offset]
    if offset in (60, 64):
        ok = functions.get(value) == want.lower()
    elif offset in (68, 72):
        ok = value == 0
    elif offset == 392:
        ok = value == 0xffffffff
    else:
        ok = functions.get(value) == 'W3DHW_' + want
    if not ok:
        bad += 1
        print(f'     offset {offset}: expected {want}, found {functions.get(value, hex(value or 0))}')
count = next(i for i in range(200) if word(vectors + 4 * i) == 0xffffffff)
check(not bad, 'every vector is the function the description names for its offset')
check(count == 83, f'{count} vectors before the -1 terminator')
methods = [word(vectors + 4 * i) for i in range(4, count)]
check(all(methods) and all(m in functions for m in methods), 'no empty slot from offset 76 up')
sys.exit(1 if fail else 0)
