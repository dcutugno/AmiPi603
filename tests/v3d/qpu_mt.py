#!/usr/bin/env python3
"""MPL-2.0. Readable, preassembled blocks for two V5 combiners; linked using integers on ARM."""

def blocks(old):
    out={}
    end=['vpmwt -; nop','nop; nop; thrsw','nop; nop','nop; nop']
    vs=[f'ldvpmv_in rf{4+i}, {i}; nop' for i in range(13)]
    for component,reg in [(0,20),(1,21)]:
        vs+=['nop; nop; ldunif',f'fadd rf{reg}, r5, rf{4+component}; nop']
    vs+=['nop; nop; ldunif']
    for reg,slot in [(20,0),(21,1)]:
        vs += [f'nop; fmul r0, rf{reg}, r5','ftoin r1, r0; nop',f'stvpmv {slot}, r1; nop']
    vs+=['stvpmv 2, rf6; nop','stvpmv 3, rf7; nop']
    vs += [f'stvpmv {i}, rf{4+i}; nop' for i in range(4,10)]
    vs+=['recip rf18, rf7; nop','nop; nop','nop; nop','nop; nop',
         'nop; fmul rf19, rf16, rf18','nop; nop','nop; fmul r0, rf14, rf19',
         'stvpmv 10, r0; nop','nop; fmul r0, rf15, rf19','stvpmv 11, r0; nop','stvpmv 12, rf19; nop']+end
    out['VS']=vs
    # Factor is independent of geometry Q and both texture-coordinate sets.
    for textures in range(3):
        code=vs[:]
        code.insert(13, 'ldvpmv_in rf17, 13; nop')
        if textures<2:
            code=code[:code.index('recip rf18, rf7; nop')]
            if not textures: code=code[:code.index('stvpmv 8, rf12; nop')]
        else: code=code[:-len(end)]
        out[f'VS_FACTOR{textures}']=code+[f'stvpmv {8 if not textures else 10 if textures==1 else 13}, rf17; nop']+end
    for dual in (0,1):
        head=['nop; mov rf30, rf0','recip rf31, rf0; nop',
              'nop; nop; ldunif','sub.pushz -, r5, 0; nop','nop; mov rf23, rf0',
              'nop; nop; ldunif','nop; mov rf28, r5','or.ifa rf23, r5, r5; nop',
              'nop; nop; ldunif','nop; mov rf29, r5']
        for i in range(9 if dual else 6):
            head+=['nop; nop; ldvary.r0', 'nop; mov r1, r0' if i<4 else f'nop; fmul r1, r0, rf{23 if i<6 else 0}',
                   f'fadd rf{8+i}, r1, r5; nop']
        head+=['nop; nop']+[f'nop; mov rf{4+i}, rf{8+i}' for i in range(4)]
        if dual:
            head += ['nop; mov rf24, rf14','nop; mov rf25, rf15','nop; mov rf26, rf16']
        head+=['nop; mov tmut, rf13','nop; nop; wrtmuc','nop; nop; wrtmuc','nop; mov tmus, rf12',
               'nop; nop; thrsw']
        if not dual: head+=['nop; nop; thrsw']
        head+=['nop; nop','nop; nop','nop; nop; ldtmu.rf17','nop; nop; ldtmu.rf18']
        head += [f'nop; fmul rf{12+i}, rf{17+i//2}.{["l","h"][i%2]}, rf28' for i in range(4)]
        if dual:
            head+=['recip rf27, rf26; nop','nop; nop','nop; nop','nop; nop',
                   'nop; fmul tmut, rf25, rf27','nop; nop; wrtmuc','nop; nop; wrtmuc',
                   'nop; fmul tmus, rf24, rf27','nop; nop; thrsw','nop; nop; thrsw','nop; nop','nop; nop',
                   'nop; nop; ldtmu.rf24','nop; nop; ldtmu.rf25']
            head += [f'nop; fmul rf{16+i}, rf{24+i//2}.{["l","h"][i%2]}, rf28' for i in range(4)]
        out[f'HEAD{dual}']=head+['nop; nop']
    for textures in range(3):
        head=out[f'HEAD{int(textures==2)}'][:]
        at=head.index('nop; nop; ldvary.r0')+(4 if not textures else 6 if textures==1 else 9)*3
        load=['nop; nop; ldvary.r0','nop; mov r1, r0','fadd rf31, r1, r5; nop']
        if not textures:
            head=head[:at]+load+['nop; nop']+[f'nop; mov rf{4+i}, rf{8+i}' for i in range(4)]
            head+=['nop; nop; thrsw','nop; nop; thrsw','nop; nop','nop; nop']
        else: head[at:at]=load
        out[f'HEAD_FACTOR{textures}']=head
    out['FOG_FACTOR']=['fmax r0, 0, rf31; nop','fmin rf27, r0, rf28; nop']
    for i in range(3):
        out['FOG_FACTOR']+=['nop; nop; ldunif',f'fsub r0, rf{8+i}, r5; nop',
                           'nop; fmul r1, r0, rf27',f'fadd rf{8+i}, r1, r5; nop']
    out['FACTOR']=sum((['nop; nop; ldunif',f'nop; mov rf{20+i}, r5'] for i in range(4)),[])
    for arg in range(32):
        for channel in range(4):
            for slot in range(3):
                source=arg&7
                code=['nop; nop']
                if source<=4:
                    reg=[8,4,12,16,20][source]+(3 if arg&8 else channel)
                    code=[f'nop; mov rf{24+slot}, rf{reg}','nop; nop']
                    if arg&16: code += [f'fsub rf{24+slot}, rf28, rf{24+slot}; nop','nop; nop']
                out[f'ARG_{arg}_{channel}_{slot}']=code
    ops={1:['nop; mov r0, rf24'],2:['nop; mov r0, rf25'],3:['nop; mov r0, rf26'],
         4:['nop; fmul r0, rf24, rf25'],5:['fadd r0, rf24, rf25; nop'],6:['fsub r0, rf24, rf25; nop'],
         7:['fadd r0, rf24, rf25; nop','fsub r0, r0, rf29; nop'],
         8:['fsub r0, rf28, rf26; nop','nop; fmul r1, r0, rf25','nop; fmul r2, rf26, rf24','fadd r0, r1, r2; nop'],
         9:['nop; fmul r0, rf24, rf25','fadd r0, r0, rf26; nop']}
    for op,code in ops.items(): out[f'OP{op}']=code
    out['DOT_START']=['nop; mov rf27, 0','nop; nop']
    out['DOT_ADD']=['nop; fmul r0, rf24, rf25','fadd r1, r0, rf27; nop','nop; mov rf27, r1','nop; nop']
    out['DOT_RESULT']=['nop; mov r0, rf27']
    for scale in (1,2,4):
        out[f'SCALE{scale}']=['fadd r0, r0, r0; nop']*(scale.bit_length()-1)+['fmax r1, 0, r0; nop','fmin r0, r1, rf28; nop']
    for c in range(4):out[f'OUT{c}']=[f'nop; mov rf{8+c}, r0','nop; nop']
    tail=old['guest_color_fs'][-5:]
    alpha=old['guest_color_alpha_fs'][len(old['guest_color_fs'])-5:]
    fog=old['guest_color_fog_fs'][6+len(old['guest_color_fs'])-5:-5]
    out['FOG']=['nop; mov rf21, rf31','nop; mov rf22, rf30','nop; nop']+fog
    out['TAIL']=tail;out['ALPHA']=alpha
    return out

def links(c,dual,fog,alpha,factor=False,textured=True):
    names=[f'HEAD_FACTOR{2 if dual else int(textured)}' if factor else f'HEAD{dual}'];alive=[True,True]
    for stage in range(2):
        s=c[4+11*stage:15+11*stage];names+=['FACTOR']
        for part in range(2):
            op=s[part]
            if not op:alive[part]=False
            if not alive[part]:continue
            channels=[3] if part else range(3)
            if not part and op>=10:
                names+=['DOT_START']
                for ch in range(3):
                    names += [f'ARG_{s[2+k]}_{ch}_{k}' for k in range(2)]+['DOT_ADD']
                for ch in range(4 if op==11 else 3):names+=['DOT_RESULT',f'SCALE{s[8]}',f'OUT{ch}']
            elif not (part and s[0]==11 and alive[0]):
                for ch in channels:
                    names += [f'ARG_{s[2+3*part+k]}_{ch}_{k}' for k in range(3)]
                    names += [f'OP{op}',f'SCALE{s[8+part]}',f'OUT{ch}']
    if fog:names+=['FOG_FACTOR' if factor else 'FOG']
    return names+['ALPHA' if alpha else 'TAIL']

def header(root,old,assemble):
    out=(root/'tests/v3d/qpu_notice.txt').read_text()+'\n#pragma once\n#include <stdint.h>\n'
    out+='// Generated QPU blocks. Runtime only concatenates whole preassembled instructions.\n'
    words=[];slices=[]
    for i,(name,code) in enumerate(blocks(old).items()):
        out+=f'#define V3D_MT_{name} {i}u\n';slices.append((len(words),len(code)));words+=code
    out+='struct V3dMtBlock { uint16_t offset, count; };\nstatic const struct V3dMtBlock v3d_mt_blocks[] = {\n'
    out+=''.join(f'    {{ {a}, {b} }},\n' for a,b in slices)+'};\nstatic const uint64_t v3d_mt_words[] = {\n'
    out+=''.join(f'    UINT64_C(0x{assemble(line):016x}), // {line}\n' for line in words)+'};\n'
    return out
