#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
"""Host-only test of the actual resolver's emitted A64 words; does not build or run the fork.
Usage: python3 emit_test.py /path/to/firmware [host-c++-compiler]
The mock allocator checks encoders/branches, not the real allocator or guest execution.
"""
from pathlib import Path
import random
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
compiler = sys.argv[2] if len(sys.argv) > 2 else 'c++'
source = (root / 'src/PPC_FPU.cpp').read_text()
resolver = source[source.index('static void resolveFPRF('):source.index('\n/*\n    The exception bits')]
# Use the repository's instruction encoders, stopping before the unrelated register allocator emitters.
encoders = (root / 'include/A64.h').read_text().split('#include <RegisterAllocator.h>')[0]
encoders += '\n#ifdef __cplusplus\n}\n#endif\n#endif\n'
# These functions are used at runtime in this host probe (the target compiler permits its constexpr extensions).
encoders = encoders.replace('#define __constexpr constexpr', '#define __constexpr inline')
encoders = encoders.replace('static inline constexpr void RESET_FLAGS()', 'static inline void RESET_FLAGS()')
mock = r'''
#include <cstdio>
#include <initializer_list>
#include "encoders.h"
uint8_t host_flags;
struct PPCState { uint64_t fprf_result; uint32_t fprf_pending; };
struct GPR {
    uint8_t reg;
    static GPR allocate() { static uint8_t next = 1; return {next++}; }
    operator uint8_t() const { return reg; }
};
struct PPCTranslatorContext {
    uint32_t code[128];
    uint32_t* tc_CodePtr = code;
    GPR getCTX() { return {0}; }
    void emit(uint32_t insn) { *tc_CodePtr++ = insn; }
    void emit(std::initializer_list<uint32_t> list) { for (auto insn : list) emit(insn); }
};
'''
main = r'''
int main() {
    PPCTranslatorContext tc;
    resolveFPRF(&tc, 6);
    for (auto p = tc.code; p != tc.tc_CodePtr; ++p) {
        const auto bytes = reinterpret_cast<const unsigned char*>(p);
        unsigned insn = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (unsigned(bytes[3]) << 24);
        std::printf("%08x\n", insn);
    }
}
'''
with tempfile.TemporaryDirectory(prefix='fprf-emit-') as tmp:
    tmp = Path(tmp)
    (tmp / 'encoders.h').write_text(encoders)
    (tmp / 'test.cpp').write_text(mock + resolver + main)
    subprocess.run([compiler, '-std=c++17', '-O0', str(tmp / 'test.cpp'), '-o', str(tmp / 'test')], check=True)
    code = [int(x, 16) for x in subprocess.check_output([str(tmp / 'test')], text=True).split()]


def execute(bits, pending, fpscr):
    r = [0] * 32
    r[6] = fpscr
    pc = steps = 0
    z = c = False
    memory = {0: bits, 8: pending}
    while pc < len(code):
        w = code[pc]
        steps += 1
        assert steps < 100, 'bad branch / nontermination'
        pc += 1
        rd, rn, rm = w & 31, (w >> 5) & 31, (w >> 16) & 31
        size = 64 if w >> 31 else 32
        mask = (1 << size) - 1
        if w & 0xffc00000 in (0xb9400000, 0xf9400000, 0xb9000000):
            width = 8 if w >> 30 == 3 else 4
            at = ((w >> 10) & 4095) * width
            if w & 0xffc00000 == 0xb9000000:
                memory[at] = r[rd] & 0xffffffff
            else:
                r[rd] = memory[at]
        elif w & 0xff000000 == 0x34000000:  # CBZ Wt
            if r[rd] & 0xffffffff == 0:
                pc += ((w >> 5) & 0x7ffff) - 1
        elif w & 0xff000010 == 0x54000000:  # B.cond (only forward branches in this emitter)
            if {0: z, 1: not z, 2: c}[w & 15]:
                pc += ((w >> 5) & 0x7ffff) - 1
        elif w & 0xfc000000 == 0x14000000:
            pc += (w & 0x3ffffff) - 1
        elif w & 0x7f800000 == 0x53000000:  # UBFM, including LSR/LSL/UBFX/UBFIZ
            immr, imms = (w >> 16) & 63, (w >> 10) & 63
            if imms >= immr:
                r[rd] = (r[rn] >> immr) & ((1 << (imms - immr + 1)) - 1)
            else:
                r[rd] = ((r[rn] & ((1 << (imms + 1)) - 1)) << (size - immr)) & mask
        elif w & 0x7f800000 == 0x33000000:  # BFM / BFI
            immr, imms = (w >> 16) & 63, (w >> 10) & 63
            assert imms < immr
            shift, width = size - immr, imms + 1
            field = ((1 << width) - 1) << shift
            r[rd] = ((r[rd] & ~field) | ((r[rn] << shift) & field)) & mask
        elif w & 0x7f800000 == 0x52800000:  # MOVZ
            r[rd] = ((w >> 5) & 0xffff) << (((w >> 21) & 3) * 16)
        elif w & 0x7fe0fc00 == 0x1ac02000:  # LSLV
            r[rd] = (r[rn] << (r[rm] % size)) & mask
        elif w & 0x7f000000 == 0x71000000:  # SUBS immediate, Rd=ZR
            assert rd == 31
            b = (w >> 10) & 4095
            a = r[rn] & mask
            z, c = a == b, a >= b
        elif w & 0x7f200000 == 0x6b000000:  # SUBS register, Rd=ZR, LSL #0
            assert rd == 31 and ((w >> 10) & 63) == 0
            a, b = r[rn] & mask, r[rm] & mask
            z, c = a == b, a >= b
        elif w & 0x7f800000 == 0x32000000:  # ORR immediate, all masks here are one bit
            assert ((w >> 10) & 63) == 0
            rotation = (w >> 16) & 63
            r[rd] = (r[rn] | (1 << ((-rotation) % size))) & mask
        elif w & 0x7fe00c00 == 0x1a800000:  # CSEL
            condition = (w >> 12) & 15
            r[rd] = r[rn if {0: z, 1: not z}[condition] else rm] & mask
        else:
            raise AssertionError(f'unknown instruction {w:08x} at {pc - 1}')
        r[31] = 0
    assert memory[8] == 0
    return r[6], steps

# Expected classes are explicit, not computed with the emitter's algorithm.
cases = [(0x7ff8000000000000, 1, 0x11), (0xfff0000000000000, 1, 9),
         (0xbff0000000000000, 1, 8), (0x8000000000000001, 1, 0x18),
         (0x8000000000000000, 1, 0x12), (0, 1, 2), (1, 1, 0x14),
         (0x3ff0000000000000, 1, 4), (0x7ff0000000000000, 1, 5),
         (0x36a0000000000000, 897, 0x14), (0xb6a0000000000000, 897, 0x18),
         (0x3810000000000000, 897, 4), (0xb810000000000000, 897, 8),
         (0x36a0000000000000, 1, 4)]
rng = random.Random(603)
checks = 0
counts = set()
for bits, limit, cls in cases:
    for _ in range(100):
        old = rng.getrandbits(32)
        result, steps = execute(bits, limit, old)
        assert result == (old & ~0x1f000) | (cls << 12)
        counts.add(steps)
        checks += 1
for _ in range(100):
    old = rng.getrandbits(32)
    result, steps = execute(rng.getrandbits(64), 0, old)
    assert result == old and steps == 2
    checks += 1
print(f'PASS fprf emitted resolver: {checks} checks; {len(code)} emitted words; '
      f'pending paths={sorted(counts)}, clean=2 instructions')
