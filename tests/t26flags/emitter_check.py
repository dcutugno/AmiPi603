#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Run actual selected emitter bodies on an ARM64 macOS host, without the JIT allocator/runtime.
No performance claims: this checks arithmetic/CR/XER encodings and reports body instruction counts.
"""
from pathlib import Path
import platform
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
INC = ROOT / 'firmware/include'
ARITH = (ROOT / 'firmware/src/PPC_Arithmetic.cpp').read_text()
TRANSLATOR = (ROOT / 'firmware/src/PPC_Translator.cpp').read_text()


def function(source, name):
    start = source.index(name + '(')
    start = source.rfind('\n', 0, start) + 1
    opening = source.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


def check():
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        print('SKIP native emitter execution: ARM64 macOS is required')
        return
    cases = []
    for name, xo, subtract, carry in [('addx', 266, 0, 0), ('subfx', 40, 1, 0),
                                     ('addcx', 10, 0, 1), ('subfcx', 8, 1, 1)]:
        for oe in range(2):
            for rc in range(2):
                for dead in range(8):
                    opcode = (31 << 26) | (16 << 21) | (14 << 16) | (15 << 11) | (xo << 1) | (oe << 10) | rc
                    cases.append((name, opcode, subtract, carry, oe, rc, dead, 0, 0, 0, 0))
    for name, xo in [('orx', 444), ('xorx', 316), ('andx', 28)]:
        for dead in (0, 1):
            opcode = (31 << 26) | (14 << 21) | (16 << 16) | (15 << 11) | (xo << 1) | 1
            cases.append((name, opcode, 0, 0, 0, 1, dead, 0, 0, 0, 0))
    for sh, mb, me in [(3, 30, 31), (4, 27, 27), (5, 8, 15), (0, 0, 31), (17, 28, 3)]:
        for alias in (0, 1):
            for rc in (0, 1):
                opcode = (20 << 26) | ((16 if alias else 14) << 21) | (16 << 16) | (sh << 11) | (mb << 6) | (me << 1) | rc
                cases.append(('rlwimix', opcode, 0, 0, 0, rc, 0, sh, mb, me, alias))
    prelude = r'''
#include <stdint.h>
#include <stdio.h>
#include <vector>
#include "encoders.h"
uint8_t host_flags;
#include <emu68/ppc/flag_liveness.hpp>
using namespace Emu68::PPC;
#define CRn 32
#define XERn 33
#define REG_CR 26,TS_S,2
#define REG_XER 26,TS_S,3
static unsigned next_reg;
struct GPR {
    unsigned n;
    GPR(unsigned value = 31) : n(value) {}
    operator uint8_t() const { return n; }
    unsigned get() const { return n; }
    bool isValid() const { return n != 31; }
    static GPR allocate() { return GPR(next_reg++); }
};
struct PPCTranslatorContext {
    std::vector<uint32_t> code;
    unsigned tc_DeadFlags;
    GPR mapGPRForRead(unsigned r) { return GPR(r == CRn ? 3 : r == XERn ? 4 : r - 14); }
    GPR mapGPRForWrite(unsigned r) { return mapGPRForRead(r); }
    GPR mapGPRForReadAndWrite(unsigned r) { return mapGPRForRead(r); }
    GPR tryGetGPR(unsigned r) { return mapGPRForRead(r); }
    void emit(uint32_t insn) { code.push_back(insn); }
    void emit(std::initializer_list<uint32_t> insns) { code.insert(code.end(), insns); }
    void advancePC(unsigned) {}
};
'''
    helpers = '\n'.join(function(TRANSLATOR, name) for name in ['setCRnLogic', 'setCRnSigned'])
    helpers += '\n' + '\n'.join(function(ARITH, name) for name in
                               ['setOV', 'addx', 'subfx', 'addcx', 'subfcx', 'orx', 'xorx', 'andx', 'rlwimix'])
    generator = prelude + helpers + '\nint main() {\n'
    for i, (name, opcode, _, _, _, _, dead, *_) in enumerate(cases):
        generator += f'''{{
        PPCTranslatorContext tc; next_reg = 5; tc.tc_DeadFlags = PPC_FLAG_OPT ? {dead} : 0;
        {name}(&tc, {opcode}u & ((tc.tc_DeadFlags & FLAG_CR0) ? ~1u : ~0u));
        printf(".globl _f{i}\\n.p2align 2\\n_f{i}:\\nmov x17,x5\\n");
        for (auto insn : tc.code) printf(".long 0x%08x\\n", insn);
        printf("str w2,[x17]\\nstr w3,[x17,#4]\\nstr w4,[x17,#8]\\nret\\n");
        fprintf(stderr, "{i} {name} rc={cases[i][5]} oe={cases[i][4]} dead={dead}: %zu\\n", tc.code.size());
        }}\n'''
    generator += '}\n'
    declarations = ''.join(f'extern "C" void f{i}(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t*);\n'
                           for i in range(len(cases)))
    driver = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
struct Case {
    void (*fn)(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t*);
    unsigned kind, sub, carry, oe, rc, dead, sh, mb, me, alias;
};
'''+declarations+'Case cases[] = {\n'
    for i, (name, _, sub, carry, oe, rc, dead, sh, mb, me, alias) in enumerate(cases):
        kind = {'orx': 1, 'xorx': 2, 'andx': 3, 'rlwimix': 4}.get(name, 0)
        driver += f'{{f{i},{kind},{sub},{carry},{oe},{rc},{dead},{sh},{mb},{me},{alias}}},\n'
    driver += r'''};
int main() {
    uint32_t values[] = {0,1,2,0xffffffff,0xfffffffe,0x80000000,0x7fffffff,0x80000001,0xaaaaaaaa,0x55555555};
    unsigned count = 0;
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        auto c = cases[i];
        if (!PPC_FLAG_OPT) c.dead = 0;
        for (auto a : values) for (auto b : values) for (unsigned seed = 0; seed < 8; ++seed) {
            uint32_t xer = (seed << 29) | 0x55, cr = 0x5a5a5a5a, old = a ^ b;
            uint32_t result, expected_xer = xer, expected_cr = cr;
            if (c.kind == 0) {
                uint64_t wide = c.sub ? uint64_t(b) + uint32_t(~a) + 1 : uint64_t(a) + b;
                result = wide;
                int64_t signed_result = c.sub ? int64_t(int32_t(b)) - int32_t(a) : int64_t(int32_t(a)) + int32_t(b);
                bool overflow = signed_result > 2147483647LL || signed_result < -2147483648LL;
                if (c.carry && !(c.dead & 2)) expected_xer = (expected_xer & ~(1u << 29)) | (uint32_t(wide >> 32) << 29);
                if (c.oe) {
                    if (!(c.dead & 4)) expected_xer = (expected_xer & ~(1u << 30)) | (uint32_t(overflow) << 30);
                    if (overflow) expected_xer |= 1u << 31;
                }
            } else if (c.kind == 1) result = a | b;
            else if (c.kind == 2) result = a ^ b;
            else if (c.kind == 3) result = a & b;
            else {
                uint32_t mask = 0;
                for (unsigned bit = 0; bit < 32; ++bit)
                    if (c.mb <= c.me ? bit >= c.mb && bit <= c.me : bit >= c.mb || bit <= c.me)
                        mask |= 1u << (31-bit);
                uint32_t src = c.alias ? old : a;
                uint32_t rotated = (src << c.sh) | (src >> ((32-c.sh) & 31));
                result = (old & ~mask) | (rotated & mask);
            }
            if (c.rc && !(c.dead & 1)) expected_cr = (cr & 0x0fffffff) |
                ((result == 0 ? 2u : result & 0x80000000 ? 8u : 4u) | (expected_xer >> 31)) << 28;
            uint32_t out[3];
            c.fn(a,b,old,cr,xer,out);
            if (out[0] != result || out[1] != expected_cr || out[2] != expected_xer) {
                printf("FAIL case %u a=%08x b=%08x seed=%u: got %08x %08x %08x expected %08x %08x %08x\n",
                    i,a,b,seed,out[0],out[1],out[2],result,expected_cr,expected_xer);
                return 1;
            }
            ++count;
        }
    }
    printf("PASS native emitter flag %d: %u arithmetic/CR/XER cases\n", PPC_FLAG_OPT, count);
}
'''
    with tempfile.TemporaryDirectory(prefix='ppc-emitter-') as work:
        work = Path(work)
        # The probe supplies its own allocator; use the actual instruction encoders
        # without the unrelated emulator runtime/list dependencies, as in the FPRF test.
        encoders = (INC/'A64.h').read_text().split('#include <RegisterAllocator.h>')[0]
        encoders += '\n#ifdef __cplusplus\n}\n#endif\n#endif\n'
        (work/'encoders.h').write_text(encoders)
        (work/'gen.cpp').write_text(generator)
        (work/'test.cpp').write_text(driver)
        counts = []
        for opt in (0, 1):
            subprocess.run(['clang++', '-std=c++20', '-Wno-invalid-constexpr', '-Wno-c++23-extensions',
                            f'-DPPC_FLAG_OPT={opt}', '-DPPC_SO_PROPAGATION=1', '-I', str(INC),
                            str(work/'gen.cpp'), '-o', str(work/'gen')], check=True)
            result = subprocess.run([str(work/'gen')], text=True, capture_output=True, check=True)
            counts.append(result.stderr.splitlines())
            (work/'code.S').write_text('.text\n'+result.stdout)
            subprocess.run(['clang++', '-std=c++17', f'-DPPC_FLAG_OPT={opt}', str(work/'test.cpp'),
                            str(work/'code.S'), '-o', str(work/'test')], check=True)
            subprocess.run([str(work/'test')], check=True)
        for index in (0, 16, 24, 64, 80, 88, 128, 129, 130, 131, 132, 133, 134, 135):
            print('body count: '+counts[0][index]+' -> '+counts[1][index].rsplit(': ', 1)[1])


if __name__ == '__main__':
    check()
