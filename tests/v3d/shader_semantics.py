#!/usr/bin/env python3
"""MPL-2.0. Scalar data-flow model of OUR readable shaders, not a GPU/timing simulator."""
import math
from collections import deque
from pathlib import Path
import re
import struct
import sys
from qpu_asm import shaders


def run(lines, vertex, uniforms, varying=(), texture=(), payload_w=1, details=False, expected_tmu=None,
        tmu_sampler=None, expected_config=None):
    registers = {"rf0": payload_w}
    varying = iter(varying)
    texture = iter(texture)
    config = []
    requests = []
    responses = deque()
    vpm = dict(enumerate(vertex))
    uniforms = iter(uniforms)
    tlb = []
    flag_a = False
    sample_mask = 15
    depth_write = False
    def read(name):
        if '.' in name:
            register, half = name.split('.')
            return registers[register][0 if half == 'l' else 1]
        return registers[name] if name.startswith('r') else int(name)
    for line in lines:
        slots = [slot.strip() for slot in line.split(';')]
        # The programs intentionally do not dual-issue dependent operations.
        for slot in slots[:2]:
            args = slot.replace(',', '').split()
            op, _, modifier = args[0].partition('.')
            if modifier == 'ifa' and not flag_a: continue
            if modifier == 'ifna' and flag_a: continue
            if op in ('nop', 'vpmwt'):
                continue
            if op == 'ldvpmv_in':
                registers[args[1]] = vpm[read(args[2])]
            elif op == 'stvpmv':
                vpm[read(args[1])] = read(args[2])
            elif op == 'fmul':
                registers[args[1]] = read(args[2]) * read(args[3])
            elif op == 'exp':
                registers[args[1]] = 2**max(-1024, min(1023,read(args[2])))
            elif op in ('fmin','fmax'):
                registers[args[1]] = (min if op=='fmin' else max)(read(args[2]),read(args[3]))
            elif op == 'recip':
                registers[args[1]] = 1/read(args[2])
            elif op == 'fadd':
                registers[args[1]] = read(args[2]) + read(args[3])
            elif op == 'ffloor':
                registers[args[1]] = math.floor(read(args[2]))
            elif op == 'mov':
                if args[1]=='tlbu':
                    assert next(uniforms)==0xffffff84, 'invariant Z then RGBA specifier'
                    depth_write=bool(sample_mask)
                else:
                    registers[args[1]] = read(args[2])
            elif op in ('or','and','shr','sub'):
                a,b=read(args[2]),read(args[3])
                value={'or':lambda:a if a==b else a|b,'and':lambda:a&b,'shr':lambda:a>>b,'sub':lambda:a-b}[op]()
                registers[args[1]]=value
                if modifier=='pushz': flag_a=value==0
                if modifier=='pushn': flag_a=value<0
            elif op=='setmsf':
                sample_mask=read(args[2])
            elif op=='ftouz':
                registers[args[1]]=max(0,int(read(args[2])))
            elif op=='fsub':
                registers[args[1]]=read(args[2])-read(args[3])
            elif op == 'ftoin':
                registers[args[1]] = round(read(args[2]))
            elif op == 'vfpack':
                if args[1] == 'tlbu':
                    assert next(uniforms) == 0xffffffff, 'TLBU consumes the next uniform implicitly'
                else:
                    assert args[1] == 'tlb'
                tlb.extend([read(args[2]), read(args[3])])
            else:
                raise AssertionError(op)
        if any('tmus,' in slot for slot in slots[:2]):
            requests.append((registers['tmus'], registers['tmut']))
            if tmu_sampler:
                assert len(config) == 2*len(requests), 'each lookup consumes its own P0/P1 uniforms'
                assert not responses, 'these shaders retire both words before the next request'
                responses.extend(tmu_sampler(config[-2:], requests[-1]))
        if len(slots) == 3 and slots[2].startswith('ldunif'):
            register = slots[2].split('.', 1)[1] if '.' in slots[2] else 'r5'
            registers[register] = next(uniforms)
        if len(slots) == 3 and slots[2].startswith('ldvary'):
            register = slots[2].split('.',1)[1]
            registers[register], registers['r5'] = next(varying)
        if len(slots) == 3 and slots[2].startswith('ldtmu'):
            registers[slots[2].split('.',1)[1]] = responses.popleft() if tmu_sampler else next(texture)
        if len(slots) == 3 and slots[2] == 'wrtmuc':
            config.append(next(uniforms))
    if config:
        assert config == (expected_config if expected_config is not None else [0x603d03, 0x603d40]*len(requests))
        want=expected_tmu if expected_tmu is not None else [(.25,.75)]
        assert len(want)==len(requests) and all(abs(x-y)<1e-7 for a,b in zip(want,requests) for x,y in zip(a,b)),requests
    assert list(varying)==[] and list(texture)==[] and not responses
    assert list(uniforms) == [], 'unused or misordered uniform'
    return (vpm, tlb, sample_mask, depth_write) if details else (vpm, tlb)


programs = shaders()
vertices = [(-.75,.75,0,1), (.75,.75,0,1), (-.75,-.75,0,1)]
for vertex in vertices:
    x, y, z, w = vertex
    cs, _ = run(programs['cs'], vertex, [8192,-8192])
    vs, _ = run(programs['vs'], vertex, [8192,-8192,.5,.5])
    assert [cs[i] for i in range(6)] == [x,y,z,w,int(x*8192),int(y*-8192)]
    assert [vs[i] for i in range(4)] == [int(x*8192),int(y*-8192),.5,1]
    assert (vs[0]/256+32, vs[1]/256+32) in [(8,8),(56,8),(8,56)]
_, color = run(programs['fs'], (), [1.0,0.0,0xffffffff])
assert color == [1,0,0,1]
for code in programs.values():
    assert code[-3:] == ['nop; nop; thrsw', 'nop; nop', 'nop; nop']
assert programs['fs'][2:6] == ['nop; nop; thrsw','nop; nop; thrsw','nop; nop','nop; nop']
print('PASS shader scalar data flow: CS/VS VPM layout, three vertices, FS red, uniform consumption, end sequences')

# Physical RF read-after-write rule, including signal writes. Accumulators have different forwarding.
for name, code in programs.items():
    if name.startswith("guest_") and name.endswith("fs"):
        assert max(map(int,re.findall(r"rf(\d+)"," ".join(code))))<32, "V3D 4-thread RF budget"
    previous=set()
    for line in code:
        reads=set();writes=set()
        slots=[slot.strip() for slot in line.split(';')]
        for text in slots[:2]:
            args=text.replace(',', '').split()
            if args[0] in ('nop','vpmwt'):
                continue
            operands=args[1:] if args[0]=='stvpmv' else args[2:]
            reads.update(re.findall(r'rf\d+', ' '.join(operands)))
            if args[0]!='stvpmv' and args[1].startswith('rf'):
                writes.add(args[1])
        if len(slots)==3 and '.rf' in slots[2]:
            writes.add(slots[2].split('.',1)[1])
        assert not previous&reads,(name,line,'RF write/read without intervening instruction',previous&reads)
        previous=writes
print('PASS all QPU programs: no adjacent physical-RF write/read hazards')
for w in (1,2,4):
    position=(-.5*w,.25*w,-.5*w,w)
    rgba=(1,.5,.25,1);uv=(.25,.75);rhw=1/w
    cs,_=run(programs['scene_cs'],position+uv+(rhw,),[81920,-61440])
    vs,_=run(programs['scene_vs'],position+rgba+uv+(rhw,),[81920,-61440,.5,.5])
    assert [cs[i] for i in range(6)]==list(position)+[-40960,-15360]
    assert [vs[i] for i in range(10)]==[-40960,-15360,.25,rhw]+list(rgba+uv)
    vary=lambda values:[((v-.125)/1.25,.125) for v in values]
    _,out=run(programs['gouraud_fs'],(),[0xffffffff],vary(rgba),payload_w=1.25)
    assert out==list(rgba)
    _,out=run(programs['texture_fs'],(),[0x603d03,0x603d40,0xffffffff],vary(rgba+uv),
              texture=[(.5,.25),(.75,1)],payload_w=1.25)
    assert out==[.5,.125,.1875,1]
print('PASS stage3 shader flow: CS/VS reciprocal-W/VPM, W+C varyings, TMU P0/P1/half unpack/modulate/TLBU')

for q in (1,.5,.25,2):
    cs,_=run(programs['guest_cs'],[64,48,.25,q],[-320,-240,256,2/640,-2/480,2,-1])
    assert all(abs(cs[i]-v)<1e-6 for i,v in enumerate([-.8/q,.8/q,-.5/q,1/q,-65536,-49152]))
    vs,_=run(programs['guest_vs'],[64,48,.25,q,1,.5,.25,1,.25,.75],[-320,-240,256])
    assert [vs[i] for i in range(10)]==[-65536,-49152,.25,q,1,.5,.25,1,.25,.75]
for name in ('guest_color_fs','guest_mod_fs','guest_replace_fs'):
    # Affine RGB(A): vary contributes directly; texture UV uses W. Different C proves both paths.
    tex=name!='guest_color_fs'
    values=[(.6,.2),(.2,.3),(.1,.15),(.8,.2)] + ([(.4,.05),(1.2,.15)] if tex else [])
    uniforms=([0x603d03,0x603d40]+([1.] if name=='guest_replace_fs' else []) if tex else [])+[0xffffffff]
    _,out=run(programs[name],[],uniforms,varying=values,texture=[(.5,.25),(.75,1.)] if tex else [],payload_w=.5)
    expected=[.8,.5,.25,1.]
    if name=='guest_mod_fs': expected=[a*b for a,b in zip(expected,[.5,.25,.75,1])]
    if name=='guest_replace_fs': expected=[.5,.25,.75,1]
    assert all(abs(a-b)<1e-7 for a,b in zip(out,expected)),(name,out,expected)
print('PASS guest shader flow: screen/clip coordinates, reciprocal W, affine RGBA, perspective UV, three FS variants')


# All eight comparison truth tables, five environments, low/equal/high alpha and 0/255 endpoints.
# Model checks actual readable instruction flow, including SETMSF and invariant Z before colour.
functions=[lambda a,r:False,lambda a,r:a<r,lambda a,r:a==r,lambda a,r:a<=r,
           lambda a,r:a>r,lambda a,r:a!=r,lambda a,r:a>=r,lambda a,r:True]
for name in ('color','mod','replace','decal','blend'):
    for value in (0,1,63,127,128,129,254,255):
        textured=name!='color'
        ca=value/255
        rgba=[.2,.4,.6,ca]; t=[.5,.25,.75,ca if name=='replace' else 1.]
        env=[.8,.1,.3]
        expect=list(rgba)
        if name=='replace': expect=list(t)
        if name=='mod': expect=[c*x for c,x in zip(rgba,t)]
        if name=='decal': expect=[c*(1-t[3])+x*t[3] for c,x in zip(rgba[:3],t[:3])]+[ca]
        if name=='blend': expect=[c*(1-x)+e*x for c,x,e in zip(rgba[:3],t[:3],env)]+[ca*t[3]]
        varyings=[(c-.125,.125) for c in rgba]+([(.4,.05),(1.2,.15)] if textured else [])
        texture=[tuple(t[:2]),tuple(t[2:])] if textured else []
        head=([0x603d03,0x603d40]+([1.] if name in ('replace','decal','blend') else [])+
              (env if name=='blend' else []) if textured else [])
        _,out=run(programs['guest_'+name+'_fs'],[],head+[0xffffffff],varyings,texture,payload_w=.5)
        assert all(abs(a-b)<1e-6 for a,b in zip(out,expect)),(name,out,expect)
        for ref in (0,1,63,128,254,255):
            for func in range(8):
                _,out,mask,z=run(programs['guest_'+name+'_alpha_fs'],[],
                    head+[255.,.5,ref,func,0xffffff84],varyings,texture,payload_w=.5,details=True)
                accepted=functions[func](int(expect[3]*255+.5),ref)
                assert bool(mask)==accepted and z==accepted,(name,value,ref,func,mask,z)
                assert all(abs(a-b)<1e-6 for a,b in zip(out,expect))
print('PASS ten guest FS: all environments and 1920 alpha decisions, eight functions, reference uniforms, discard suppresses invariant Z and colour')

# Same input and fog equations for every generated fog tail, including affine UV and alpha discard.
for name in ('color','mod','replace','decal','blend'):
    textured=name!='color';rgba=[.2,.4,.6,.5];tex=[.5,.25,.75,.5];env=[.8,.1,.3]
    expected=list(rgba)
    if name=='replace':expected=tex
    if name=='mod':expected=[a*b for a,b in zip(rgba,tex)]
    if name=='decal':expected=[a*(1-tex[3])+b*tex[3] for a,b in zip(rgba[:3],tex[:3])]+[rgba[3]]
    if name=='blend':expected=[a*(1-b)+c*b for a,b,c in zip(rgba[:3],tex[:3],env)]+[rgba[3]*tex[3]]
    for q in (.125,.5,1,2):
        for persp in (0,1):
            vary=[(c,0) for c in rgba]+([(u*q if persp else u,0) for u in (.25,.75)] if textured else [])
            head=([0x603d03,0x603d40]+([1.] if name in ('replace','decal','blend') else [])+(env if name=='blend' else []) if textured else [])
            for mode in (1,2,3):
                density=.25;factor=max(0,min(1,q)) if mode==1 else math.exp(-((density/q)**(2 if mode==3 else 1)))
                want=[x*factor+f*(1-factor) for x,f in zip(expected[:3],[.1,.2,.3])]+[expected[3]]
                fog=[1.,0.,density,mode,-math.log2(math.e),1.,.1,.2,.3]
                for alpha in (False,True):
                    program='guest_'+name+('_alpha' if alpha else '')+'_fog_fs'
                    u=[persp,1.]+head+fog+([255.,.5,128,4,0xffffff84] if alpha else [0xffffffff])
                    _,out,mask,z=run(programs[program],[],u,vary,[tuple(tex[:2]),tuple(tex[2:])] if textured else [],1/q,True)
                    assert all(abs(a-b)<1e-6 for a,b in zip(out,want)),(program,mode,q,out,want)
                    if alpha:
                        accepted=int(expected[3]*255+.5)>128
                        assert bool(mask)==accepted and z==accepted
print('PASS fog QPU blocks: linear reciprocal-W, EXP/EXP2 eye distance, five environments, affine/perspective UV, alpha/Z unchanged')

# Linked blocks: independent V5 algebra oracle, including argument selectors/complements and both scales.
from qpu_mt import blocks as mt_blocks, links as mt_links
from qpu_asm import guest_shaders
mt=mt_blocks(guest_shaders())
def mt_reference(c,diffuse,textures):
    previous=list(diffuse);alive=[True,True]
    for stage in range(2):
        s=c[4+stage*11:15+stage*11];factor=[((s[10]>>shift)&255)/255 for shift in (16,8,0,24)]
        source=[previous,diffuse]+textures+[factor];out=list(previous)
        def argument(n,ch):
            v=source[n&7][3 if n&8 else ch]
            return 1-v if n&16 else v
        for part in range(2):
            op=s[part]
            alive[part]&=op!=0
            if not alive[part]:continue
            if part and s[0]==11 and alive[0]:continue
            for ch in ([3] if part else range(4 if op==11 else 3)):
                a,b,d=[argument(n,ch) for n in s[2+3*part:5+3*part]]
                values={1:a,2:b,3:d,4:a*b,5:a+b,6:a-b,7:a+b-.5,8:d*a+(1-d)*b,9:a*b+d}
                v=sum(argument(s[2],i)*argument(s[3],i) for i in range(3)) if op>=10 else values[op]
                out[ch]=max(0,min(1,v*s[8+part]))
        previous=out
    return previous
for op in range(12):
    for dual in (0,1):
        for scale in (1,2,4):
            c=[1,0,0,0]+[4,4,0,2,4,8,10,12,1,1,0xff6080a0]+[op,min(op,9),16,3 if dual else 2,4,24,11 if dual else 10,12,scale,scale,0x80604020]
            code=sum((mt[n] for n in mt_links(c,dual,False,False)),[])
            q0=.5;q1=.25;uv0=(.25,.75);uv1=(.625,.125);diffuse=[.2,.4,.6,.8];tex=[[.8,.5,.3,.75],[.6,.25,.5,.4]]
            vary=[(x,0) for x in diffuse]+[(x*q0,0) for x in uv0]
            if dual:vary += [(x*q1,0) for x in uv1]+[(q1,0)]
            uniforms=[1,1,.5]+[0x603d03,0x603d40]*(1+dual)
            for st in range(2):uniforms += [((c[14+11*st]>>shift)&255)/255 for shift in (16,8,0,24)]
            uniforms += [0xffffffff]
            texture=[tuple(t[:2]) for t in []]
            texture=[tuple(tex[0][:2]),tuple(tex[0][2:])]+([tuple(tex[1][:2]),tuple(tex[1][2:])] if dual else [])
            _,actual=run(code,(),uniforms,vary,texture,payload_w=1/q0,expected_tmu=[uv0]+([uv1] if dual else []))
            expected=mt_reference(c,diffuse,tex)
            assert all(abs(a-b)<1e-7 for a,b in zip(actual,expected)),(op,dual,scale,actual,expected)
            previous=set()
            for line in code:
                slots=line.split(';');reads=set();writes=set()
                for slot in slots[:2]:
                    args=slot.replace(',','').split()
                    if args[0] in ('nop','vpmwt'):continue
                    reads.update(re.findall(r'rf\d+',' '.join(args[2:])))
                    if args[1].startswith('rf'):writes.add(args[1])
                if len(slots)>2 and '.rf' in slots[2]:writes.add(slots[2].strip().split('.')[1])
                assert not reads&previous,(line,reads&previous)
                previous=writes
print('PASS linked QPU combiners: two TMUs, independent Q/UV, 12 operations, complements/scales, RF hazards')

# The old model injected a complete VPM input and canned TMU replies. That could
# not detect a scalar attribute accidentally used for the three UV1/Q1 values.
# Read bytes emitted by the actual C builder, not a second hand-written record.
if len(sys.argv) > 1:
    fixture = Path(sys.argv[1])
    record = (fixture/'mt-0-record.bin').read_bytes()
    vertices = (fixture/'mt-0-vertices.bin').read_bytes()
    uniform_bytes = (fixture/'mt-0-uniform.bin').read_bytes()
    configs = list(struct.unpack_from('<4I', uniform_bytes, 12))
    vertex_base = struct.unpack_from('<I', record, 36)[0]
    record_base = (configs[0] & ~31)-128

    def fetch_attributes(rec, data, vertex_index):
        values = []
        for attr in range(4):
            address, fmt, counts, divisor, stride, maximum = struct.unpack_from('<IBBHII', rec, 36+16*attr)
            assert (fmt >> 2) & 7 == 2 and not divisor, 'float, per-vertex attribute'
            assert vertex_index <= maximum
            components = (fmt & 3) or 4
            consumed = counts >> 4
            offset = address-vertex_base+vertex_index*stride
            fetched = struct.unpack_from('<'+'f'*components, data, offset)
            # Firmware's default attribute table is zero. Missing Y/Z therefore
            # become zero even though the VS requests three values from this slot.
            values.extend(fetched[i] if i < components else 0. for i in range(consumed))
        return values

    fetched = fetch_attributes(record, vertices, 0)
    assert fetched == list(struct.unpack_from('<13f', vertices)), ('attribute fetch lost UV1/Q1', fetched)
    bad_record = bytearray(record)
    bad_record[36+3*16+4] = (bad_record[36+3*16+4] & ~3) | 1
    assert fetch_attributes(bad_record, vertices, 0)[10:] == [fetched[10], 0., 0.]
    print('PASS two-TMU attribute fetch: actual record supplies U1/V1/Q1; scalar-size negative control loses V1/Q1')

    images = [[0xff804020, 0xffff0000], [0xff00ff00, 0xff4080c0]]
    rgba = lambda pixel: [(pixel >> shift & 255)/255 for shift in (16,8,0,24)]
    samples = [rgba(images[0][0]), rgba(images[1][1])]
    def sample_from_request(config, uv):
        unit = 0 if config == configs[:2] else 1
        assert config == configs[unit*2:unit*2+2]
        state_offset = (config[0] & ~31)-record_base
        sampler_offset = (config[1] & ~31)-record_base
        assert (state_offset, sampler_offset) == (128+64*unit, 160+64*unit)
        state = int.from_bytes(record[state_offset:state_offset+24], 'little')
        assert (state >> 58 & 16383, state >> 72 & 16383) == (2,1)
        assert record[sampler_offset] & 3 == 3, 'nearest min/mag'
        assert all(math.isfinite(x) for x in uv), ('nonfinite TMU coordinates', unit, uv)
        # Both dimensions in these fixtures clamp to edge. Distinct responses
        # are selected by actual shader coordinates and bound state, not by LDTMU count.
        assert record[sampler_offset+6] & 63 == 9
        index = max(0, min(1, math.floor(uv[0]*2)))
        color = rgba(images[unit][index])
        return [tuple(color[:2]), tuple(color[2:])]

    hardware_actual = [0x844121,0x844121,0x00ff00,0x31659c,0x004100,0x84ff21,
                       0x840021,0x00be00,0x18b210,0x31a69c,0x424142,0x424142]
    for op in range(12):
        # Exactly the two stages in w3dtest: diffuse*texture0, then OP(previous, texture1, factor).
        c = [2,0,0,0]+[4,4,0,2,4,8,10,12,1,1,0xffffffff]+[op,4,0,3,4,8,11,12,1,1,0xff336699]
        code = sum((mt[n] for n in mt_links(c,1,False,False)), [])
        for vertex_index in range(3):
            # Match the on-device test's constant UVs/Qs, still fetched through the real descriptor.
            data = bytearray(vertices)
            struct.pack_into('<2f', data, vertex_index*52+32, .25, .5)
            struct.pack_into('<3f', data, vertex_index*52+40, .75, .5, .25)
            v = fetch_attributes(record, data, vertex_index)
            vs, _ = run(mt['VS'], v, [-32,-32,256])
            # Constant vertices produce C coefficients; use real VS outputs, not assumed UV/Q values.
            vary = [(0.,vs[i]) for i in range(4,13)]
            uniforms = [1,1,.5]+configs+[1]*4+rgba(0xff336699)+[0xffffffff]
            _, actual = run(code, (), uniforms, vary, payload_w=1/v[3],
                            expected_tmu=[(.25,.5),(.75,.5)], tmu_sampler=sample_from_request,
                            expected_config=configs)
            expected = mt_reference(c, v[4:8], samples)
            assert all(abs(a-b)<1e-7 for a,b in zip(actual,expected)), (op,actual,expected)
        # One wrong input explains every measured row within one RGB565 quantisation step.
        wrong = mt_reference(c, [1]*4, [samples[0],rgba(images[1][0])])
        for channel, shift in enumerate((16,8,0)):
            assert abs(wrong[channel]*255-(hardware_actual[op]>>shift & 255)) <= 9, (op,wrong)
    print('PASS two-TMU end-to-end: attribute/VPM/varyings, distinct bound samples, uniform FIFO and all 12 software formulas')
    print('PASS hardware failure signature: green TMU1 texel explains all 12 measured combine rows')

# Combined path: Q0 geometry/fog and Q1 texture are independent; alpha follows both stages and fog.
c=[2,0,0,0]+[4,4,0,2,4,8,10,12,1,1,0xffffffff]*2
c[18]=3;c[21]=11
for q0 in (.125,.5,2):
 for q1 in (.25,1,4):
  v=[10,20,.5,q0,.2,.4,.6,.8,.25,.75,.625,.125,q1]
  out,_=run(mt['VS'],v,[-32,-32,256])
  assert all(abs(out[i]-x)<1e-7 for i,x in enumerate([-5632,-3072,.5,q0,.2,.4,.6,.8,.25,.75,.625*q1/q0,.125*q1/q0,q1/q0]))
  for persp in (0,1):
   vary=[(x,0) for x in v[4:8]]+[(x*q0 if persp else x,0) for x in (.25,.75)]
   vary += [(x*(q1 if persp else 1),0) for x in (.625,.125)]+[(q1 if persp else 1,0)]
   for mode in (1,2,3):
    for func in range(8):
     tex=[[.8,.5,.3,.75],[.6,.25,.5,.4]];expected=mt_reference(c,v[4:8],tex)
     fog=[1,0,.25,mode,-math.log2(math.e),1,.1,.2,.3]
     uniforms=[persp,1,.5]+[0x603d03,0x603d40]*2+[1]*8+fog+[255,.5,64,func,0xffffff84]
     code=sum((mt[n] for n in mt_links(c,1,True,True)),[])
     _,actual,mask,z=run(code,(),uniforms,vary,[tuple(t[i:i+2]) for t in tex for i in (0,2)],1/q0,True,[(.25,.75),(.625,.125)])
     f=max(0,min(1,q0)) if mode==1 else math.exp(-((.25/q0)**(2 if mode==3 else 1)))
     wanted=[a*f+b*(1-f) for a,b in zip(expected[:3],[.1,.2,.3])]+[expected[3]]
     assert all(abs(a-b)<1e-6 for a,b in zip(actual,wanted)),(actual,wanted)
     accepted=functions[func](int(expected[3]*255+.5),64)
     assert bool(mask)==accepted and z==accepted
print('PASS linked QPU: dual VS VPM, independent Q1, affine/perspective UV with three fog modes and all alpha/depth decisions')
# A constructive upper bound: longest input block x 3, longest algebra op, max scale, all channels/stages.
max_arg=max(len(v) for k,v in mt.items() if k.startswith('ARG_'))
scalar=3*max_arg+max(len(mt[f'OP{i}']) for i in range(1,10))+len(mt['SCALE4'])+len(mt['OUT0'])
dot=len(mt['DOT_START'])+3*(2*max_arg+len(mt['DOT_ADD']))+4*(len(mt['DOT_RESULT'])+len(mt['SCALE4'])+len(mt['OUT0']))
upper=len(mt['HEAD1'])+2*(len(mt['FACTOR'])+max(4*scalar,dot+scalar))+len(mt['FOG'])+len(mt['ALPHA'])
assert upper*8<=4096,upper*8
print('PASS linked QPU program bound: all valid combiners fit 4096 bytes including fog, alpha and alignment')

# A distinct affine factor must never consume Q0, Q1, a TMU response, or combiner scratch.
for textures in range(3):
 for q0 in (.25, 2):
  for f in (-.25, 0, .35, 1, 1.25):
   v=[10,20,.5,q0,.2,.4,.6,.8,.25,.75,.625,.125,.5,f]
   out,_=run(mt[f'VS_FACTOR{textures}'],v,[-32,-32,256])
   factor_slot=8 if textures==0 else 10 if textures==1 else 13
   assert out[factor_slot]==f and out[3]==q0
   for op in range(12):
    c=[2,0,0,0]+[4,4,0,2,4,8,10,12,1,1,0x80604020]+[op,op if op<10 else 1,0,3,4,8,11,12,1,1,0x805020c0]
    if not textures:c[4]=c[5]=0
    if textures<2:c[15]=c[16]=0
    tex=[[.8,.5,.3,.75],[.6,.25,.5,.4]]
    expected=mt_reference(c,v[4:8],tex)
    vary=[(x,0) for x in v[4:8]]
    if textures:vary += [(x*q0,0) for x in (.25,.75)]
    if textures==2:vary += [(x*.5,0) for x in (.625,.125)]+[(.5,0)]
    vary += [(f*.6,f*.4)] # Exercise both varying coefficients, not merely constant samples.
    configs=[0x603d03,0x603d40]*textures
    colors=[(color>>shift&255)/255 for color in (c[14],c[25]) for shift in (16,8,0,24)]
    code=sum((mt[n] for n in mt_links(c,int(textures==2),True,True,True,bool(textures))),[])
    for func in range(8):
     uniforms=[1,1,.5]+configs+colors+[.1,.2,.3]+[255,.5,128,func,0xffffff84]
     _,actual,mask,z=run(code,(),uniforms,vary,[tuple(t[i:i+2]) for t in tex[:textures] for i in (0,2)],1/q0,True,
                        [(.25,.75),(.625,.125)][:textures])
     weight=max(0,min(1,f));wanted=[a*weight+b*(1-weight) for a,b in zip(expected[:3],[.1,.2,.3])]+[expected[3]]
     assert all(abs(a-b)<1e-6 for a,b in zip(actual,wanted)),(textures,op,f,actual,wanted)
     accepted=functions[func](int(expected[3]*255+.5),128)
     assert bool(mask)==accepted and z==accepted
print('PASS fog-factor QPU: affine coefficients/clamp, independent W and both TMUs, all combiners, alpha/discard depth')
