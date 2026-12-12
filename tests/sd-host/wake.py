#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Exercise production JIT exit emission with a tiny instruction recorder.

No firmware build or target execution. We extract the actual loop epilogue and
wait translator, then interpret their exit/loop instructions with INT64 == 0.
A board event is deliberately pending outside INT64, with no timer tick.
"""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
translator = (root / "firmware/src/PPC_Translator.cpp").read_text()
system = (root / "firmware/src/PPC_SystemInstructions.cpp").read_text()
# Exercise the exact production policy and classifier, not a second opcode table.
end = translator.index("    uint32_t *main_block_end = local_translator.tc_CodePtr;")
start = translator.index("    /* Keep memory/MMIO loops")
block = translator[start:end]
classify = translator[translator.index("static bool mayFault("):translator.index("\n#endif", translator.index("static bool mayFault("))]
assert "loop_memory |= faultable;" in translator
wait = system[system.index("int wait(PPCTranslatorContext"):system.index("int eieio(PPCTranslatorContext")]
wait = wait.replace("int wait(", "int emit_wait(", 1)
program = r'''
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#define FALSE false
enum { CTX_INSN_COUNT=0 };
#define kprintf(...) ((void)0)
struct PPCState { uint64_t INT64; };
struct GPR {
    operator int() const { return 0; }
    static GPR allocate() { return {}; }
};
enum { LOAD=1, LOOP=2, RETURN=3, SLEEP=4, STOP=5, BRANCH=6, NONZERO=7 };
uint32_t mov_simd_to_reg(int,int) { return 0; }
uint32_t mov_reg_to_simd(int,int) { return 0; }
uint32_t ldr64_offset(int,int,int) { return LOAD; }
uint32_t cbz_64(int,int) { return LOOP; }
uint32_t bx_lr() { return RETURN; }
uint32_t wfe() { return SLEEP; }
uint32_t add64_immed(int,int,int) { return 0; }
uint32_t ldxr64(int,int) { return LOAD; }
uint32_t cbnz(int,int) { return NONZERO; }
uint32_t b(int) { return BRANCH; }
struct PPCTranslatorContext {
    uint32_t storage[64]{}, guest[4]{0x48000000};
    uint32_t *tc_CodeStart=storage, *tc_CodePtr=storage, *pc=guest;
    int tc_InsnCount=4, advanced=0;
    uint32_t *getPC() { return pc; }
    GPR getCTX() { return {}; }
    void emit(uint32_t op) { *tc_CodePtr++ = op; }
    void emit(std::initializer_list<uint32_t> ops) { for (auto op:ops) emit(op); }
    void flushAllFPRs() {} void flushAllGPRs() {} void flushPC() {}
    uint8_t allocARMRegister() { return 0; }
    void freeARMRegister(int) {}
    void advancePC(int bytes) { advanced += bytes; }
    void emitStop() { emit(STOP); }
    // This policy test models the ordinary dispatcher exit; fast-indirect code is tested separately.
    void emitUnitExit() { emit(RETURN); }
};
''' + classify + r'''
static void epilogue(PPCTranslatorContext &local_translator, bool inner_loop, uint32_t *orig_ppccodeptr, bool loop_memory=false) {
    (void)loop_memory;
''' + block + r'''
    (void)out_code;
}
''' + wait + r'''
// A pending board event does not touch INT64 until RETURN/STOP reaches the dispatcher.
static bool reaches_dispatcher(PPCTranslatorContext &tc, bool int64) {
    for (auto p=tc.tc_CodeStart; p<tc.tc_CodePtr; ++p) {
        if (*p == LOOP && !int64) return false;
        if (*p == BRANCH && !int64) return false;
        if (*p == RETURN || *p == STOP) return true;
    }
    return false;
}
int main() {
    for (int length: {1, 2, 4, 32}) {
        PPCTranslatorContext tc;
        tc.tc_InsnCount=length;
        tc.emit(0);
        epilogue(tc, true, tc.getPC());
        bool exits = PPC_BRIDGE && (length == 1 || (PPC_SYSTEM_MODE && PPC_BRIDGE_IDLE_EXIT));
        assert(reaches_dispatcher(tc, false) == exits);
        assert(reaches_dispatcher(tc, true));
    }
    // The earlier idle-exit policy dispatched all these memory loops. Preserve their back edge.
    // Includes collect's lwz/stw/lbz/stb and indexed, FP, atomic and cache accesses.
    for (uint32_t op: {0x80630000u, 0x90630000u, 0x88630000u, 0x98630000u,
                       (31u<<26)|(23u<<1), (31u<<26)|(151u<<1),
                       (48u<<26), (55u<<26), (31u<<26)|(20u<<1),
                       (31u<<26)|(150u<<1), (31u<<26)|(1014u<<1)}) {
        assert(mayFault(op));
        PPCTranslatorContext memory;
        epilogue(memory, true, memory.getPC(), mayFault(op));
        assert(!reaches_dispatcher(memory, false));
        assert(reaches_dispatcher(memory, true));
    }
    for (uint32_t op: {0x48000000u, 0x38630001u, 0x2c030000u, 0x4200fffcu})
        assert(!mayFault(op)); // branch, addi, cmpwi, bdnz
    PPCTranslatorContext normal;
    epilogue(normal, false, normal.getPC());
    assert(reaches_dispatcher(normal, false));
    PPCTranslatorContext different_end;
    epilogue(different_end, true, different_end.getPC()+1);
    assert(reaches_dispatcher(different_end, false));
    PPCTranslatorContext tc;
    assert(emit_wait(&tc, 0) == 1);
    assert(tc.advanced == 4); // SRR0/resume must not skip the following instruction.
    assert(reaches_dispatcher(tc, false) == bool(PPC_BRIDGE && PPC_BRIDGE_WAIT_YIELD));
    assert(emit_wait(&tc, 1) == -1);
    puts("PASS: production idle/memory-loop and wait policies; PC advances once");
}
'''
out = Path(sys.argv[1])
(out / "wake.cpp").write_text(program)
from itertools import product
for bridge, system_mode, idle, wait_yield, counter in product((0, 1), repeat=5):
    flags = [f"-D{name}={value}" for name, value in zip(
        ("PPC_BRIDGE", "PPC_SYSTEM_MODE", "PPC_BRIDGE_IDLE_EXIT", "PPC_BRIDGE_WAIT_YIELD", "EMU68_INSN_COUNTER"),
        (bridge, system_mode, idle, wait_yield, counter))]
    subprocess.run([sys.argv[2], "-x", "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    *flags, str(out / "wake.cpp"), "-o", str(out / "wake")], check=True)
    subprocess.run([str(out / "wake")], check=True)

# Compile the production accessors, then check the ordering instructions. A
# native stress test alone cannot prove ordering on a strongly ordered host.
import re
board = (root / "firmware/src/boards/blizzardppc.c").read_text()
bridge_source = (root / "firmware/src/PPC_Bridge.cpp").read_text()
def accessors(source):
    start = source.index('#if PPC_BRIDGE_ORDERED')
    return source[start:source.index('#endif', start) + len('#endif')]
publication = '''#include <stdint.h>
#define LE32(x) (x)
uint32_t bppc_page[64];
namespace Board {
''' + accessors(board) + '''
}
namespace Bridge {
static volatile uint32_t *const br = bppc_page;
''' + accessors(bridge_source) + '''
}
extern "C" void board_publish(uint32_t level, uint32_t seq) { Board::put(4,level); Board::put(6,seq); }
extern "C" uint32_t bridge_read() { return Bridge::get(6) ^ Bridge::get(4); }
extern "C" uint32_t board_read() { return Board::get(7); }
extern "C" void bridge_publish(uint32_t value) { Bridge::put(7,value); }
'''
(out / 'publication.cpp').write_text(publication)
for ordered in (0, 1):
    subprocess.run([sys.argv[2], '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-S',
                    f'-DPPC_BRIDGE_ORDERED={ordered}', str(out / 'publication.cpp'),
                    '-o', str(out / 'publication.s')], check=True)
    assembly = (out / 'publication.s').read_text()
    acquires = len(re.findall(r'\b(?:ldar|ldapr)\b', assembly))
    releases = len(re.findall(r'\bstlr\b', assembly))
    if ordered:
        assert acquires >= 3, 'bridge publication lacks acquire loads'
        assert releases >= 3, 'bridge publication lacks release stores'
    else:
        assert acquires == releases == 0, 'isolation switch retained ordered accessors'
print('PASS: production board/bridge ordered and legacy accessors compile as selected')
