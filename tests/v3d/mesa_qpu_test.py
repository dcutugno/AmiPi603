#!/usr/bin/env python3
"""MPL-2.0. Compile the unmodified local MIT Mesa decoder with tiny host-only libc shims."""
import os
import pathlib
import subprocess
import tempfile
from qpu_asm import ROOT, assemble, shaders

import sys
mesa = pathlib.Path(os.environ.get('MESA_SOURCE', ROOT/'tests/reference/mesa/src'))
if not mesa.is_dir():
    print('SKIP optional Mesa decoder: MESA_SOURCE not supplied')
    sys.exit(0)

with tempfile.TemporaryDirectory(prefix='v3d-mesa-qpu-') as tmp:
    tmp = pathlib.Path(tmp)
    util = tmp / 'util'; util.mkdir()
    (util / 'macros.h').write_text('''#pragma once
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#define ASSERTED
#define ATTRIBUTE_CONST __attribute__((const))
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define STATIC_ASSERT(x) _Static_assert(x, #x)
#define BITFIELD64_BIT(x) (UINT64_C(1) << (x))
#define BITFIELD64_RANGE(b,n) ((UINT64_MAX >> (64-(n))) << (b))
#define UNREACHABLE(x) abort()
''')
    (util / 'bitscan.h').write_text('''#pragma once
#include <strings.h>
#define ffsll(x) __builtin_ffsll(x)
''')
    (util / 'ralloc.h').write_text('''#pragma once
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <assert.h>
static inline void* rzalloc_size(void* ctx, size_t size) { (void)ctx; return calloc(1,size); }
static inline void ralloc_vasprintf_rewrite_tail(char** str, size_t* offset, const char* fmt, va_list args) {
    va_list copy; va_copy(copy,args);
    int n = vsnprintf(NULL,0,fmt,copy); va_end(copy); assert(n>=0);
    *str = realloc(*str,*offset+n+1); assert(*str);
    vsnprintf(*str+*offset,n+1,fmt,args); *offset += n;
}
''')
    (tmp / 'main.c').write_text('''#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include "broadcom/qpu/qpu_disasm.h"
int main(void) {
    struct v3d_device_info info = { .ver=42, .has_accumulators=true };
    uint64_t word;
    while (scanf("%" SCNx64, &word)==1) {
        const char* text = v3d_qpu_disasm(&info, word);
        puts(text); free((void*)text);
    }
    return 0;
}
''')

    command = [os.environ.get('CC', 'cc'), '-std=gnu11', '-O2', '-I'+str(tmp), '-I'+str(mesa)]
    command += [str(mesa / 'broadcom/qpu' / name) for name in ('qpu_pack.c','qpu_instr.c','qpu_disasm.c')]
    built = subprocess.run(command+[str(tmp/'main.c'), '-o', str(tmp/'decode')], text=True, capture_output=True)
    assert built.returncode == 0, built.stderr
    lines = [line for program in shaders().values() for line in program]
    from qpu_mt import blocks
    from qpu_asm import guest_shaders
    lines += [line for block in blocks(guest_shaders()).values() for line in block]
    result = subprocess.run([str(tmp/'decode')], input=''.join(f'{assemble(line):016x}\n' for line in lines),
                            text=True, capture_output=True, check=True)
    normal = lambda line: ''.join(line.split())
    decoded = result.stdout.splitlines()
    assert len(decoded)==len(lines)
    for want, got in zip(lines, decoded):
        assert normal(want)==normal(got), (want, got)
    print(f'PASS unmodified Mesa v42 disassembler: all {len(lines)} generated shader instructions')
