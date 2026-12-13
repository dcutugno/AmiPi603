#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Compile production core for BE AArch64 and compare default/OFF bus objects."""
import hashlib
import pathlib
import struct
import subprocess
import sys
root = pathlib.Path(__file__).resolve().parents[2]
fork = root / 'firmware'
out = pathlib.Path(sys.argv[1])
cc = ['clang', '--target=aarch64_be-none-elf', '-ffreestanding', '-fno-builtin',
      '-mno-outline-atomics', '-O2', '-Wall', '-Wextra', '-Werror', '-DPPC_BOARD=1',
      '-I'+str(fork/'include'), '-I'+str(fork/'src/usb')]
for flag in (0, 1):
    for name in ('usb_pcie', 'usb_xhci', 'usb_storage', 'usb_dt', 'usb_diag', 'usb_mailbox', 'usb_pi', 'usb_port'):
        obj = out / f'{name}-{flag}.o'
        subprocess.run(cc + ['-std=gnu11', '-mgeneral-regs-only', f'-DPPC_USB={flag}',
                            '-DPISTORM_ANY_MODEL', '-c', str(fork/f'src/usb/{name}.c'), '-o', str(obj)], check=True)
        data = obj.read_bytes()
        assert data[:6] == b'\x7fELF\x02\x02' and struct.unpack_from('>H', data, 18)[0] == 183
        if not flag:
            offset = struct.unpack_from('>Q', data, 40)[0]
            size, count = struct.unpack_from('>HH', data, 58)
            for i in range(count):
                sh = struct.unpack_from('>IIQQQQIIQQ', data, offset + i*size)
                assert not (sh[2]&2 and sh[5]), (name, i)
print('PASS BE AArch64: eight USB production sources ON/OFF; OFF allocated sections empty')
bus_cc = cc + ['-std=gnu23', '-Wno-asm-operand-widths', '-Wno-unused-function', '-D_REGLOCK_H',
               '-DPISTORM', '-DPISTORM_ANY_MODEL', '-I'+str(fork/'src/raspi'), '-I'+str(fork/'src/pistorm')]
source = fork/'src/pistorm/ps_protocol.c'
for name, flags in [('default', []), ('off', ['-DPPC_USB=0']), ('on', ['-DPPC_USB=1'])]:
    subprocess.run(bus_cc + flags + ['-c', str(source), '-o', str(out/f'bus-{name}.o')], check=True)
a, b = (out/'bus-default.o').read_bytes(), (out/'bus-off.o').read_bytes()
assert a == b
assert a == (out/'bus-on.o').read_bytes()
print(f'PASS bus objects default/OFF/ON byte-identical: bytes={len(a)} sha256={hashlib.sha256(a).hexdigest()}')
# Working-tree baseline was saved before modifying config/CMake, preserving owner's
# unrelated edits. Optional for repeatability on a fresh checkout.
before = root/'build/usb-host/config-before.h'
bus_before = root/'build/usb-host/ps_protocol-before.c'
if bus_before.exists():
    assert bus_before.read_bytes() == source.read_bytes(), 'bus source changed since pre-task baseline'
if before.exists():
    saved = out/'baseline-include'; saved.mkdir()
    (saved/'config.h').write_bytes(before.read_bytes())
    # ps_protocol has no local config.h; -I baseline must precede production includes.
    subprocess.run(bus_cc[:1] + ['-I'+str(saved)] + bus_cc[1:] +
                   ['-c', str(source), '-o', str(out/'bus-before.o')], check=True)
    assert a == (out/'bus-before.o').read_bytes()
    print('PASS bus object byte-identical to pre-task config baseline (same source path, entire ELF)')
# Compile actual integration call sites too, using this checkout's generated version header.
version=out/'version';version.mkdir()
(version/'version.h').write_text('#define VERSION_STRING "compile-check"\n#define VERSION_MAJOR 0\n#define VERSION_MINOR 0\n#define VERSION_PATCH 0\n#define GIT_SHA "compile-check"\n')
# Generate the same byte-array declarations from the checked-in PiStorm payloads;
# no dependency on a developer's old firmware build directory.
for name in ('firmware_ps16.bin.gz','firmware_ps32.bin.gz'):
    data=(fork/'firmware/pistorm'/name).read_bytes();symbol=name.replace('.','_')
    (version/(name+'.h')).write_text('unsigned char '+symbol+'[] = {'+
        ','.join(str(b) for b in data)+'};\nunsigned int '+symbol+'_len = '+str(len(data))+';\n')
for flag in (0,1):
    for path in ('src/raspi/rc.c','src/raspi/support_rpi.c','src/aarch64/start.c','src/boards/blizzardppc.c'):
        subprocess.run(bus_cc + [f'-DPPC_USB={flag}', '-I'+str(fork/'external/libdeflate'),
            '-I'+str(version), '-c',str(fork/path),'-o',str(out/(path.split('/')[-1]+f'-{flag}.o'))],check=True)
for path in ('src/usb/usb_pi.c','src/raspi/rc.c','src/raspi/support_rpi.c','src/aarch64/start.c'):
    subprocess.run(bus_cc + ['-DPPC_USB=1','-DPPC_V3D=1','-DPPC_HDMI_AUDIO=1','-DPPC_HDMI_AUDIO_DMA=1',
        '-DPPC_PAULA_HDMI=1','-DBPPC_RAM_SIZE=0x20000000u','-I'+str(fork/'external/libdeflate'),'-I'+str(version),
        '-c',str(fork/path),'-o',str(out/(path.split('/')[-1]+'-hardware.o'))],check=True)
print('PASS BE AArch64: USB Pi adapter/call sites with V3D+HDMI DMA+Paula+512MiB hardware profile')
print('PASS BE AArch64: complete rc.c, support_rpi.c, start.c ON/OFF (existing Clang RegLock workaround)')
# Exercise the real CMake option block without fetching firmware or needing GCC.
cmake=(fork/'CMakeLists.txt').read_text()
block=cmake[cmake.index('option(ENABLE_DISASM'):cmake.index('include(ExternalProject)')]
project=out/'options'; project.mkdir()
(project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.14)\nproject(USBOptions NONE)\n'+block+
    '\nfile(WRITE "${CMAKE_BINARY_DIR}/usb.txt" "${PPC_USB}")\n')
for name, flags, expected in [('default', [], 'OFF'), ('on', ['-DPPC_USB=ON'], 'ON')]:
    dest=out/f'options-{name}'
    subprocess.run(['cmake','-S',str(project),'-B',str(dest)]+flags,check=True,stdout=subprocess.DEVNULL)
    assert (dest/'usb.txt').read_text()==expected
print('PASS real CMake option PPC_USB defaults OFF and accepts ON')
