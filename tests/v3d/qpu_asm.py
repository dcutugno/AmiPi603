#!/usr/bin/env python3
"""Small, deliberately restricted V3D 4.2 assembler; no compiler or opaque input words.

MPL-2.0. Encoding fields/opcode subset adapted from Mesa qpu_pack.c/qpu_instr.h,
5719eb72fdfa70add61954c51e066b7d3642c729. Shader conventions model Mesa's
v3d_nir_lower_io.c, nir_to_vir.c and qpu_schedule.c and are cross-checked with
Random06457's MIT gl_rainbow_triangle.cpp (not its binary shader arrays).
"""
# /*
#     This Source Code Form is subject to the terms of the Mozilla Public
#     License, v. 2.0. If a copy of the MPL was not distributed with this
#     file, You can obtain one at http://mozilla.org/MPL/2.0/.
#
#     QPU encoding/conventions adapted from Mesa qpu_pack.c, qpu_instr.h,
#     v3d_nir_lower_io.c, nir_to_vir.c, v3d_tex.c and qpu_schedule.c at
#     5719eb72fdfa70add61954c51e066b7d3642c729. Vertex VPM flow cross-checked
#     against Random06457 gl_rainbow_triangle.cpp at
#     a4f74ff75963cf387fe5a42b6c6aeb2d67923c5f; hand-assembled, not copied binaries.
#
#     Copyright © 2010 Intel Corporation
#     Copyright © 2014-2017 Broadcom
#     Copyright © 2015 Broadcom
#     Copyright © 2016 Broadcom
#     Copyright © 2016-2018 Broadcom
#     Copyright © 2021 Raspberry Pi Ltd
#     Copyright (c) 2022 Random06457
#
#     Permission is hereby granted, free of charge, to any person obtaining a
#     copy of this software and associated documentation files (the "Software"),
#     to deal in the Software without restriction, including without limitation
#     the rights to use, copy, modify, merge, publish, distribute, sublicense,
#     and/or sell copies of the Software, and to permit persons to whom the
#     Software is furnished to do so, subject to the following conditions:
#
#     The above copyright notice and this permission notice (including the next
#     paragraph) shall be included in all copies or substantial portions of the
#     Software.
#
#     THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
#     IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
#     FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
#     THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
#     LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
#     FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
#     IN THE SOFTWARE.
# */

import argparse
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parents[2]
MAGIC = {**{f'r{i}': i for i in range(6)}, '-': 6, 'tlb': 7, 'tlbu': 8, 'vpm': 14, 'tmut': 34, 'tmus': 33}


def assemble(line):
    parts = [p.strip() for p in line.split(';')]
    assert len(parts) in (2, 3), line
    signal = parts[2] if len(parts) == 3 else ''
    ra = rb = None
    immediate = False

    def src(name):
        nonlocal ra, rb, immediate
        if name in MAGIC and name.startswith('r'):
            return MAGIC[name]
        if name.startswith('rf'):
            index = int(name[2:]); assert 0 <= index < 64
            if ra is None or ra == index:
                ra = index; return 6
            assert not immediate and (rb is None or rb == index), line
            rb = index; return 7
        value = int(name, 0)
        assert 0 <= value <= 15 and (rb is None or (immediate and rb == value)), line
        rb = value; immediate = True; return 7

    def dest(name):
        if name in MAGIC:
            return MAGIC[name], 1
        assert name.startswith('rf') and 0 <= int(name[2:]) < 64, line
        return int(name[2:]), 0

    def parse(text):
        return text.replace(',', '').split()

    a, m = map(parse, parts[:2])
    add_flags = 0
    if '.' in a[0]:
        a[0], flag = a[0].split('.')
        add_flags = {'pushz':1, 'pushn':2, 'ifa':32, 'ifb':36, 'ifna':40, 'ifnb':44}[flag]
    ao, aa, ab, aw, ma = 187, 0, 0, 6, 1
    mo, am, bm, mw, mm = 15, 0, 4, 6, 1
    if a[0] == 'stvpmv':
        ao, aa, ab, aw, ma = 248, src(a[1]), src(a[2]), 0, 0
    elif a[0] == 'vpmwt':
        assert a == ['vpmwt', '-']; aa, ab = 6, 2
    elif a[0] != 'nop':
        aw, ma = dest(a[1])
        if a[0] in ('ldvpmv_in', 'ldvpmg_in'):
            assert not ma
            ao, aa = (188 if a[0] == 'ldvpmv_in' else 189), src(a[2])
            ab = 0 if a[0] == 'ldvpmv_in' else src(a[3])
        elif a[0] == 'exp':
            ao, aa, ab = 188, src(a[2]), 4
        elif a[0] in ('recip', 'setmsf'):
            ao, aa, ab = 186, src(a[2]), 5 if a[0]=='recip' else 6
        elif a[0] in ('ffloor', 'ftouz'):
            ao, aa, ab = 246, src(a[2]), 0 if a[0]=='ffloor' else 3
        elif a[0] in ('ftoin', 'vpmsetup'):
            ao, aa, ab = (245 if a[0] == 'ftoin' else 187), src(a[2]), 3
        else:
            assert a[0] in ('or', 'and', 'shr', 'sub', 'fadd', 'fsub', 'fmin', 'fmax', 'vfpack'), line
            ao = {'or':182, 'and':181, 'shr':125, 'sub':60, 'fadd':5, 'fsub':69, 'vfpack':53, 'fmin':133, 'fmax':133}[a[0]]
            aa, ab = src(a[2]), src(a[3])
            if (a[0] in ('fadd','fmin') and aa > ab) or (a[0] == 'fmax' and aa <= ab):
                aa, ab = ab, aa
    if m[0] != 'nop':
        mw, mm = dest(m[1])
        assert m[0] in ('mov', 'fmul'), line
        def unpack(name):
            parts = name.split('.')
            return src(parts[0]), {'l': 2, 'h': 3}[parts[1]] if len(parts) == 2 else 1
        am, ua = unpack(m[2])
        if m[0] == 'mov':
            mo, bm = 15, 7
        else:
            bm, ub = unpack(m[3])
            mo = 16 | (ua << 2) | ub
    sig, cond = 0, add_flags
    if signal == 'wrtmuc':
        sig = 18
    elif signal in ('thrsw', 'ldunif', 'thrsw,ldunif'):
        sig = {'thrsw': 1, 'ldunif': 2, 'thrsw,ldunif': 3}[signal]
    elif signal:
        assert not add_flags
        name, target = signal.split('.', 1)
        assert name in ('ldunifrf', 'ldvary', 'ldtmu'), line
        sig = {'ldunifrf': 12, 'ldvary': 8, 'ldtmu': 4}[name]
        address, magic = dest(target)
        cond = address | (magic << 6)
    if immediate:
        assert not sig, line
        sig = 15
    return ((mo << 58) | (sig << 53) | (cond << 46) | (mm << 45) | (ma << 44) |
            (mw << 38) | (aw << 32) | (ao << 24) | (bm << 21) | (am << 18) |
            (ab << 15) | (aa << 12) | ((ra or 0) << 6) | (rb or 0))


def shaders():
    # Four clip-space inputs. w=1 is a contract, so no reciprocal/SFU is necessary.
    load = [f'ldvpmv_in rf{4+i}, {i}; nop' for i in range(4)]
    end = ['vpmwt -; nop', 'nop; nop; thrsw', 'nop; nop', 'nop; nop']
    def screen(component, slot):
        # Uniforms: +8192, -8192. Products for this exact triangle are integral;
        # ftoin agrees here with Mesa 4.2 floor+convert, not for general vertices.
        return ['nop; nop; ldunif', f'nop; fmul r0, rf{4+component}, r5',
                'ftoin r1, r0; nop', f'stvpmv {slot}, r1; nop']
    cs = load + [f'stvpmv {i}, rf{4+i}; nop' for i in range(4)]
    cs += screen(0, 4) + screen(1, 5) + end
    vs = load + screen(0, 0) + screen(1, 1)
    vs += ['nop; nop; ldunif', 'nop; fmul r0, rf6, r5',  # z scale .5
           'nop; nop; ldunif', 'fadd r1, r0, r5; nop',  # z offset .5
           'stvpmv 2, r1; nop', 'stvpmv 3, rf7; nop'] + end
    # Uniforms: float 1, float 0, TLB spec 0xffffffff (RGBA F16 per-pixel RT0).
    # Double THRSW enters final section / scoreboard lock, then two delay slots.
    fs = ['nop; nop; ldunifrf.rf4', 'nop; nop; ldunifrf.rf5',
          'nop; nop; thrsw', 'nop; nop; thrsw', 'nop; nop', 'nop; nop',
          'vfpack tlbu, rf4, rf5; nop', 'vfpack tlb, rf5, rf4; nop',
          'nop; nop; thrsw', 'nop; nop', 'nop; nop']
    programs = {'cs': cs, 'vs': vs, 'fs': fs}
    programs.update(scene_shaders())
    programs.update(guest_shaders())
    return programs


def scene_shaders():
    # Position xyzw; RGBA; uv + reciprocal W. CS only fetches position and uv/rhw.
    # All inputs read before shared VPM writes; V3D 4.2 viewport floor rule.
    end = ['vpmwt -; nop', 'nop; nop; thrsw', 'nop; nop', 'nop; nop']
    def screen(component, slot, rhw):
        return [f'nop; fmul r0, rf{4+component}, rf{rhw}', 'nop; nop; ldunif',
                'nop; fmul r1, r0, r5', 'ffloor r0, r1; nop',
                'ftoin r1, r0; nop', f'stvpmv {slot}, r1; nop']
    cs = [f'ldvpmv_in rf{4+i}, {i}; nop' for i in range(7)]
    cs += [f'stvpmv {i}, rf{4+i}; nop' for i in range(4)]
    cs += screen(0, 4, 10) + screen(1, 5, 10) + end
    vs = [f'ldvpmv_in rf{4+i}, {i}; nop' for i in range(11)]
    vs += ['nop; nop']  # Physical RF14 cannot be read in the instruction immediately after its write.
    vs += screen(0, 0, 14) + screen(1, 1, 14)
    vs += ['nop; fmul r0, rf6, rf14', 'nop; nop; ldunif', 'nop; fmul r1, r0, r5',
           'nop; nop; ldunif', 'fadd r0, r1, r5; nop', 'stvpmv 2, r0; nop',
           'stvpmv 3, rf14; nop']
    vs += [f'stvpmv {4+i}, rf{8+i}; nop' for i in range(6)] + end
    switch = ['nop; nop; thrsw', 'nop; nop; thrsw', 'nop; nop', 'nop; nop']
    tail = ['vfpack tlbu, rf8, rf9; nop', 'vfpack tlb, rf10, rf11; nop',
            'nop; nop; thrsw', 'nop; nop', 'nop; nop']
    def varyings(count):
        # rf0 = centre W, rf1 = centroid W, rf2 = Z. ldvary also supplies C in r5.
        lines = []
        for i in range(count):
            lines += ['nop; nop; ldvary.r0', 'nop; fmul r1, r0, rf0',
                      f'fadd rf{8+i}, r1, r5; nop']
        return lines
    gouraud = varyings(4) + switch + tail
    # P0 returns RG and BA as two half-float pairs; P1 uses normalized coordinates.
    texture = varyings(6) + ['nop; nop', 'nop; mov tmut, rf13', 'nop; nop; wrtmuc',
                            'nop; nop; wrtmuc', 'nop; mov tmus, rf12'] + switch
    texture += ['nop; nop; ldtmu.rf14', 'nop; nop; ldtmu.rf15',
                'nop; fmul rf8, rf14.l, rf8', 'nop; fmul rf9, rf14.h, rf9',
                'nop; fmul rf10, rf15.l, rf10', 'nop; fmul rf11, rf15.h, rf11'] + tail
    return {'scene_cs': cs, 'scene_vs': vs, 'gouraud_fs': gouraud, 'texture_fs': texture}


def guest_shaders():
    end=['vpmwt -; nop','nop; nop; thrsw','nop; nop','nop; nop']
    # CS: screen xy,z,q -> clip xyzw and relative viewport fixed xy. Uniforms documented in V3D.md.
    cs=[f'ldvpmv_in rf{4+i}, {i}; nop' for i in range(4)]
    cs+=['nop; nop','recip rf15, rf7; nop','nop; nop','nop; nop','nop; nop']
    for component,reg in [(0,8),(1,9)]:
        cs+=['nop; nop; ldunif',f'fadd rf{reg}, r5, rf{4+component}; nop']
    cs+=['nop; nop; ldunif','nop; fmul r0, rf8, r5','ftoin r1, r0; nop','stvpmv 4, r1; nop',
         'nop; fmul r0, rf9, r5','ftoin r1, r0; nop','stvpmv 5, r1; nop']
    for reg,slot in [(8,0),(9,1)]:
        cs+=['nop; nop; ldunif',f'nop; fmul r0, rf{reg}, r5',
             'nop; fmul r1, r0, rf15',f'stvpmv {slot}, r1; nop']
    cs+=['nop; nop; ldunif','nop; fmul r0, rf6, r5','nop; nop; ldunif','fadd r1, r0, r5; nop',
         'nop; fmul r0, r1, rf15','stvpmv 2, r0; nop','stvpmv 3, rf15; nop']+end
    vs=[f'ldvpmv_in rf{4+i}, {i}; nop' for i in range(10)]
    for component,reg in [(0,14),(1,15)]:
        vs+=['nop; nop; ldunif',f'fadd rf{reg}, r5, rf{4+component}; nop']
    vs+=['nop; nop; ldunif']
    for reg,slot in [(14,0),(15,1)]:
        vs += [f'nop; fmul r0, rf{reg}, r5','ftoin r1, r0; nop',f'stvpmv {slot}, r1; nop']
    vs+=['stvpmv 2, rf6; nop','stvpmv 3, rf7; nop']
    vs += [f'stvpmv {i}, rf{4+i}; nop' for i in range(4,10)]+end
    existing=scene_shaders()
    fs=[]
    for name in ['gouraud_fs','texture_fs']:
        lines=list(existing[name]); seen=0
        for i,line in enumerate(lines):
            if line=='nop; fmul r1, r0, rf0' and seen<4:
                lines[i]='nop; mov r1, r0';seen+=1
        fs.append(lines)
    replace=list(fs[1]);start=replace.index('nop; fmul rf8, rf14.l, rf8')
    replace[start:start+4]=['nop; nop; ldunif']+[
        f'nop; fmul rf{8+i}, rf{14+i//2}.{["l","h"][i%2]}, r5' for i in range(4)]
    # Each environment produces normalized RGBA in rf8..11. Same canonical formulas as rtg3d.c.
    tex_prefix=fs[1][:start]
    unpack=['nop; nop; ldunif'] + [
        f'nop; fmul rf{16+i}, rf{14+i//2}.{["l","h"][i%2]}, r5' for i in range(4)]
    tail=fs[1][-5:]
    decal=tex_prefix+unpack+['nop; nop','fsub r0, r5, rf19; nop']
    for i in range(3):
        decal += [f'nop; fmul rf{8+i}, rf{8+i}, r0',f'nop; fmul r1, rf{16+i}, rf19',
                  f'fadd rf{8+i}, r1, rf{8+i}; nop']
    decal+=tail
    blend=tex_prefix+unpack+['nop; mov rf20, r5','nop; nop']
    for i in range(3):
        blend += [f'fsub r0, rf20, rf{16+i}; nop',f'nop; fmul r1, rf{8+i}, r0',
                  'nop; nop; ldunif',f'nop; fmul r2, rf{16+i}, r5',f'fadd rf{8+i}, r1, r2; nop']
    blend+=['nop; fmul rf11, rf11, rf19']+tail
    result=dict(guest_cs=cs,guest_vs=vs,guest_color_fs=fs[0],guest_mod_fs=fs[1],
                guest_replace_fs=replace,guest_decal_fs=decal,guest_blend_fs=blend)
    # Alpha compares round(clamp(A)*255) with an integer reference, as the software backend.
    # Uniform func is a 3-bit truth table indexed by {less,equal,greater}; enums already equal that mask.
    # Mesa nir_to_vir emit_frag_end: SETMSF discard + invariant Z before colour, record DoesZWrites=1.
    test=['nop; nop; ldunif','nop; fmul r0, rf11, r5','nop; nop; ldunif',
          'fadd r1, r0, r5; nop','ftouz r0, r1; nop','nop; nop; ldunif',
          'sub.pushn -, r0, r5; nop','nop; mov r2, 2','or.ifa r2, 0, 0; nop',
          'sub.pushz -, r0, r5; nop','or.ifa r2, 1, 1; nop','nop; nop; ldunif',
          'shr r0, r5, r2; nop','and.pushz -, r0, 1; nop','setmsf.ifa -, 0; nop',
          'nop; mov tlbu, 0','vfpack tlb, rf8, rf9; nop','vfpack tlb, rf10, rf11; nop',
          'nop; nop; thrsw','nop; nop','nop; nop']
    for name in ('color','mod','replace','decal','blend'):
        result['guest_'+name+'_alpha_fs']=result['guest_'+name+'_fs'][:-5]+test
    # Fog variants share one mode-selected block; rf21=q, rf22=eye distance 1/q.
    # Affine UV remains affine when geometry preserves q for fog.
    fog_head=['nop; mov rf22, rf0','recip rf21, rf0; nop','nop; nop; ldunif',
              'sub.pushz -, r5, 0; nop','nop; nop; ldunif','or.ifa rf0, r5, r5; nop']
    fog_tail=['nop; nop; ldunif','nop; fmul r0, rf21, r5','nop; nop; ldunif',
              'fadd rf24, r0, r5; nop','nop; nop; ldunif','nop; fmul r0, rf22, r5',
              'nop; fmul r1, r0, r0','nop; nop; ldunif','nop; mov rf23, r5',
              'sub.pushz -, r5, 3; nop','or.ifa r0, r1, r1; nop','nop; nop; ldunif',
              'nop; fmul r1, r0, r5','exp rf25, r1; nop','nop; nop; ldunif',
              'nop; mov rf26, r5','sub.pushz -, rf23, 1; nop','or.ifa rf25, rf24, rf24; nop',
              'nop; nop','fmax r0, 0, rf25; nop','fmin rf27, r0, rf26; nop','nop; nop']
    for i in range(3):
        fog_tail+=['nop; nop; ldunif',f'fsub r0, rf{8+i}, r5; nop','nop; fmul r1, r0, rf27',f'fadd rf{8+i}, r1, r5; nop']
    for name in ('color','mod','replace','decal','blend'):
        base=result['guest_'+name+'_fs'][:-5]
        result['guest_'+name+'_fog_fs']=fog_head+base+fog_tail+tail
        result['guest_'+name+'_alpha_fog_fs']=fog_head+base+fog_tail+test
    return result


def header():
    notice = (ROOT / 'tests/v3d/qpu_notice.txt').read_text()
    result = notice + '\n#pragma once\n#include <stdint.h>\n\n'
    result += '// Generated by tests/v3d/qpu_asm.py --write; each instruction is stored explicitly LE at runtime.\n'
    for name, lines in shaders().items():
        result += f'\nstatic const uint64_t v3d_{name}_words[] = {{\n'
        result += ''.join(f'    UINT64_C(0x{assemble(line):016x}), // {line}\n' for line in lines)
        result += '};\n'
    return result


def check():
    import os, pathlib
    reference = pathlib.Path(os.environ.get('MESA_SOURCE', ROOT/'tests/reference/mesa/src'))/'broadcom/qpu/tests/qpu_disasm.c'
    if reference.is_file():
        source = reference.read_text()
        pairs = re.findall(r'\{ 42, (0x[0-9a-f]+)ull, "([^"]+)"', source)
        chosen = ('ldvary.rf0', 'fadd r1, r1, r5', 'vpmsetup -, r5', 'or rf0, r3, r3',
                  'vfpack tlb, r0, r1', 'ldvpmg_in rf7, r2, r2', 'stvpmv 1, rf8')
        count = 0
        for word, mnemonic in pairs:
            if any(s in mnemonic for s in chosen):
                actual = assemble(mnemonic)
                assert actual == int(word, 16), (mnemonic, hex(actual), word)
                count += 1
        assert count == len(chosen)
        print(f'PASS QPU encoder against {count} Mesa v42 instruction/disassembly pairs')
    else:
        print('SKIP optional Mesa instruction oracle: MESA_SOURCE not supplied')
    path = ROOT / 'firmware/src/raspi/v3d_shaders.h'
    assert path.read_text() == header(), 'embedded shader constants differ: run qpu_asm.py --write'
    print('PASS QPU reproducible CS/VS/FS words and commented mnemonics')
    from qpu_mt import header as mt_header
    assert (ROOT/'firmware/src/raspi/v3d_mt_blocks.h').read_text()==mt_header(ROOT,guest_shaders(),assemble)
    print('PASS QPU reproducible two-stage combiner blocks')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--write', action='store_true')
    args = parser.parse_args()
    if args.write:
        (ROOT / 'firmware/src/raspi/v3d_shaders.h').write_text(header())
        from qpu_mt import header as mt_header
        (ROOT/'firmware/src/raspi/v3d_mt_blocks.h').write_text(mt_header(ROOT,guest_shaders(),assemble))
    else:
        check()
