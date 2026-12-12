from pathlib import Path
#!/usr/bin/env python3
"""MPL-2.0. Stage3 oracle: XML fields, separate float geometry/sampler, block/utile traversal.
List ordering follows the same MIT Mesa sources/notices recorded in xml_check.py.
No C constants or encoded byte arrays are read by this oracle.
"""
# /*
#     This Source Code Form is subject to the terms of the Mozilla Public
#     License, v. 2.0. If a copy of the MPL was not distributed with this
#     file, You can obtain one at http://mozilla.org/MPL/2.0/.
#
#     Stage 3 list/record flow follows Mesa v3dx_draw.c/v3dx_rcl.c and
#     the MIT Random06457 gl_rainbow_triangle.cpp (revision recorded in V3D.md).
#     Copyright (c) 2022 Random06457
#
#     The clear-list ordering and GFXH-1742 workaround are adapted from Mesa
#     src/gallium/drivers/v3d/v3dx_rcl.c and
#     src/broadcom/vulkan/v3dvx_meta_common.c, revision
#     5719eb72fdfa70add61954c51e066b7d3642c729. Field layout: cle/v3d_packet.xml, v42.
#
#     Copyright © 2014-2017 Broadcom
#     UIF conversion adapted from src/broadcom/common/v3d_tiling.c (same Mesa revision).
#     Copyright © 2017 Broadcom
#     Copyright © 2021 Raspberry Pi Ltd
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


# Expected state is specified here from the guest frames, not decoded from C output.
import pathlib, struct, sys
from xml_check import make_packer, compare
pack=make_packer(sys.argv[1])
p=lambda name,**kw:pack(name,kw)
base=0x1000000
job=base+0x1800000
code=job+0x13000
record=job+0x18000
tile=job+0x12000

def expected(w,h,clear=3,draws=1,flags=3,env=0,func=1,src=1,dst=0,mask=15,linear=0,wrap_u=0,wrap_v=0,fmt=1,scissor=None,rec_index=0,first_vertex=0,vertex_count=3,alpha_func=7,alpha_ref=0,env_color=0,fog=False,multi=False,dual=False,stencil=None,color_address=None,color_pitch=None,factor=False):
    multi=multi or factor
    textured=bool(flags&2)
    variant=0 if not textured else {0:2,1:1,2:3,3:4}[env]
    alpha=bool(flags&32 and alpha_func!=7)
    if alpha:variant+=5
    pitch=((w+63)//64)*64*(4 if fmt==1 else 2)
    if color_pitch is not None:pitch=color_pitch
    depth_pitch=((w+63)//64)*256
    record=job+0x18000+rec_index*256
    cx,cy,cw,ch=scissor or (0,0,w,h)
    bcl=p('Number of Layers',**{'Number of Layers':1})
    bcl+=p('Tile Binning Mode Cfg',**{'Width (in pixels)':w,'Height (in pixels)':h,
        'Number of Render Targets':1,'tile allocation initial block size':'tile allocation initial block size 128b'})
    bcl+=p('Flush VCD cache')+p('Occlusion Query Counter')+p('Start Tile Binning')
    bcl+=p('Point size',**{'Point Size':1.})+p('Line width',**{'Line width':1.})
    bcl+=p('Clipper XY Scaling',**{'Viewport Half-Width in 1/256th of pixel':w*128.,'Viewport Half-Height in 1/256th of pixel':h*-128.})
    bcl+=p('Clipper Z Scale and Offset',**{'Viewport Z Scale (Zc to Zs)':.5,'Viewport Z Offset (Zc to Zs)':.5})
    bcl+=p('Clipper Z min/max clipping planes',**{'Minimum Zw':0.,'Maximum Zw':1.})
    bcl+=p('Viewport Offset',**{'Fine X':w/2,'Fine Y':h/2})
    bcl+=p('Zero All Flat Shade Flags')+p('Zero All Non-perspective Flags')
    bcl+=p('Non-perspective Flags',**{'Non-perspective Flags for varyings V0*24':15})
    bcl+=p('Zero All Centroid Flags')+p('Transform Feedback Specs')+p('Sample State',Coverage=1.,Mask=15)
    bcl+=p('VCM Cache Size',**{'Number of 16-vertex batches for rendering':4,'Number of 16-vertex batches for binning':4})
    for i in range(draws):
        bcl+=p('clip_window',**{'Clip Window Left Pixel Coordinate':cx,'Clip Window Bottom Pixel Coordinate':cy,'Clip Window Width in pixels':cw,'Clip Window Height in pixels':ch})
        bcl+=p('Cfg Bits',**{'Enable Forward Facing Primitive':1,'Enable Reverse Facing Primitive':1,
            'Depth-Test Function':func if flags&8 else 7,'Z updates enable':bool(flags&16),'Blend enable':bool(flags&64),'Stencil enable':bool(stencil)})
        if stencil:
            bcl+=p('Stencil Cfg',**{'Stencil Ref Value':stencil[2],'Stencil Test Mask':stencil[3],
                'Stencil Test Function':stencil[1],'Stencil Write Mask':stencil[4],
                'Stencil Test Fail Op':stencil[5],'Depth Test Fail Op':stencil[6],'Stencil Pass Op':stencil[7],
                'Front Config':1,'Back Config':1})
        bcl+=p('Color Write Masks',Mask=(mask^15)|(0 if fmt==1 else 8))+p('Blend Enables',Mask=bool(flags&64))
        bcl+=p('Blend Cfg',**{'Render Target Mask':1,'Color blend dst factor':14 if dst==10 else dst,
            'Color blend src factor':14 if src==10 else src,'Alpha blend dst factor':1 if dst==10 else dst,
            'Alpha blend src factor':1 if src==10 else src})
        if factor:bcl+=p('Non-perspective Flags',**{'Non-perspective Flags for varyings V0*24':15 | (1 << (9 if dual else 6 if textured else 4))})
        bcl+=p('GL Shader State',address=record+i*256,**{'number of attribute arrays':4 if dual or factor else 3})
        bcl+=p('Vertex Array Prims',mode='TRIANGLES',Length=vertex_count,**{'Index of First Vertex':first_vertex+i*vertex_count})
        if factor:bcl+=p('Non-perspective Flags',**{'Non-perspective Flags for varyings V0*24':15})
    bcl+=p('Flush')
    rec={'Fragment shader does Z writes':alpha,'Enable clipping':1,'Turn off early-z test':1,'Disable implicit point/line varyings':1,
        'Fragment shader uses real pixel centre W in addition to centroid W2':1,
        'Number of varyings in Fragment Shader':(9 if dual else 6 if textured else 4)+factor,
        'Coordinate Shader output VPM segment size':1,'Coordinate Shader input VPM segment size':1,
        'Vertex Shader output VPM segment size':2,'Vertex Shader input VPM segment size':2,
        'Min Coord Shader input segments required in play':1,'Min Vertex Shader input segments required in play':1,
        'Address of default attribute values':code+16448}
    for name,address,unif,final in [('Coordinate',code,code+16384,1),('Vertex',job+0x130000+(3 if dual else 2 if textured else 1)*1024 if factor else job+0x130000 if dual else code+1024,code+16384,1),
                                   ('Fragment',job+0x180000 if multi else job+0x40000+variant*2048 if fog else code+2048+variant*1024,job+0x140000+rec_index*128 if multi else job+0x50000+rec_index*128 if fog else record+192,0)]:
        rec[name+' Shader Code Address']=address
        rec[name+' Shader Uniforms Address']=unif
        rec[name+' Shader 4-way threadable']=1
        rec[name+' Shader start in final thread section']=final
        rec[name+' Shader Propagate NaNs']=1
    r=p('GL Shader State Record',**rec)
    # Mesa v3dx_state.c: vec_size = nr_channels & 3, so three components encode as 3.
    for index,(size,cs,vs) in enumerate([(0,4,4),(0,0,4),(2,0,2)]+([(0,0,4)] if factor else [(3,0,3)] if dual else [])):
        r+=p('GL Shader State Attribute Record',Address=job+(0x380000 if factor else 0x100000 if dual else 0x80000)+(40 if index==3 else 16*index),Stride=56 if factor else 52 if dual else 40,**{
            'Vec size':size,'Type':'Attribute float','Number of values read by Coordinate shader':cs,
            'Number of values read by Vertex shader':vs,'Maximum Index':first_vertex+vertex_count-1})
    data=bytearray(256);data[:len(r)]=r
    uniform=b''
    if textured:
        uniform=p('TMU Config Parameter 0',**{'Texture state address':record+128,'Return words of texture data':3})
        uniform+=p('TMU Config Parameter 1',**{'Sampler state address':record+160})
        if env!=1:uniform+=struct.pack('<f',1.)
        if env==3:uniform+=struct.pack('<3f',*((env_color>>shift&255)/255 for shift in (16,8,0)))
        ts=p('Texture Shader State',**{'Texture base pointer':base+0x1000000,'Array Stride (64-byte aligned)':16,
            'Image Width':2,'Image Height':1,'Image Depth':1,'Texture type':'Texture Data Format RGBA8',
            'Extended':1,'Swizzle R':2,'Swizzle G':3,'Swizzle B':4,'Swizzle A':5,'Level 0 is strictly UIF':1,'UIF XOR disable':1})
        sampler=p('Sampler State',**{'Wrap R':'REPEAT','Wrap S':'REPEAT' if wrap_u else 'CLAMP',
            'Wrap T':'REPEAT' if wrap_v else 'CLAMP','Mip filter Nearest':1,
            'Min filter Nearest':not linear,'Mag filter Nearest':not linear})
        data[128:128+len(ts)]=ts;data[160:160+len(sampler)]=sampler
    if alpha:uniform+=struct.pack('<ffII',255.,.5,alpha_ref,alpha_func)
    uniform+=struct.pack('<I',0xffffff84 if alpha else 0xffffffff);data[192:192+len(uniform)]=uniform if not (fog or multi) else bytes(len(uniform))
    clear_tile=p('Clear Tile Buffers',**{'Clear Z/Stencil Buffer':1,'Clear all Render Targets':1})
    def image(load,depth):
        return p('Load Tile Buffer General' if load else 'Store Tile Buffer General',Address=base+0x800000 if depth else color_address if color_address is not None else base,**{
            ('Buffer to Load' if load else 'Buffer to Store'):'Z' if depth else 'Render target 0',
            ('Input Image Format' if load else 'Output Image Format'):'d32f' if depth else 'rgba8' if fmt==1 else 'bgr565',
            'R/B swap':not depth and fmt==1,'Height in UB or Stride':depth_pitch if depth else pitch,
            **({'Force alpha 1':not depth and fmt!=1} if load else {})})
    tl=p('Tile Coordinates Implicit')
    if not clear&1:tl+=image(True,False)
    if not clear&2:tl+=image(True,True)
    if stencil:tl+=p('Load Tile Buffer General',**{'Buffer to Load':10,'Input Image Format':'s8','Height in UB or Stride':depth_pitch//4,'Address':base+0x2000000})
    tl+=p('End of Loads')
    if draws:tl+=p('Prim List Format',**{'primitive type':'List Triangles'})+p('Branch to Implicit Tile List')
    tl+=image(False,False)+image(False,True)
    if stencil:tl+=p('Store Tile Buffer General',**{'Buffer to Store':10,'Output Image Format':'s8','Height in UB or Stride':depth_pitch//4,'Address':base+0x2000000})
    tl+=clear_tile+p('End of Tile Marker')+p('Return from sub-list')
    rcl=p('Tile Rendering Mode Cfg (Common)',**{'Number of Render Targets':1,'Image Width (pixels)':w,
        'Image Height (pixels)':h,'Early-Z disable':1,'Internal Depth Type':'depth_32f'})
    rcl+=p('Tile Rendering Mode Cfg (Clear Colors Part1)',**{'Clear Color low 32 bits':0xff000000})
    rcl+=p('Tile Rendering Mode Cfg (Color)',**{'Render Target 0 Internal Type':'8'})
    rcl+=p('Tile Rendering Mode Cfg (ZS Clear Values)',**{'Z Clear Value':1.})
    rcl+=p('Tile List Initial Block Size',**{'Use auto-chained tile lists':1,'Size of first block in chained tile lists':int(bool(draws))})
    if draws:rcl+=p('Multicore Rendering Tile List Set Base',address=base+0x1c00000)
    tx,ty=(w+63)//64,(h+63)//64;sx,sy=(tx+1)//2,(ty+1)//2
    rcl+=p('Multicore Rendering Supertile Cfg',**{'Number of Bin Tile Lists':1,'Total Frame Height in Tiles':ty,
        'Total Frame Width in Tiles':tx,'Total Frame Height in Supertiles':sy,'Total Frame Width in Supertiles':sx,
        'Supertile Height in Tiles':2,'Supertile Width in Tiles':2})
    for i in range(2):
        rcl+=p('Tile Coordinates')+p('End of Loads')+p('Store Tile Buffer General',**{'Buffer to Store':'None'})
        if not i:rcl+=clear_tile
        rcl+=p('End of Tile Marker')
    rcl+=p('Flush VCD cache')+p('Start Address of Generic Tile List',start=tile,end=tile+len(tl))
    for y in range(sy):
        for x in range(sx):rcl+=p('Supertile Coordinates',**{'column number in supertiles':x,'row number in supertiles':y})
    rcl+=p('End of rendering')
    return bcl,rcl,tl,bytes(data)

def check_base():
    for frame in range(2):
        bcl,rcl,tl,record_data=expected(640,480)
        for kind,data in [('bcl',bcl),('rcl',rcl),('tile',tl.ljust(64,b'\0')),('record',record_data)]:
            compare(f'guest-{frame}-{kind}.bin',data)
        vertex=b''.join(struct.pack('<10f',x,y,.5,1,1,1,1,1,u,v) for x,y,u,v in [(64,48,0,0),(576,48,1,0),(64,432,0,1)])
        compare(f'guest-{frame}-vertices.bin',vertex)
        tex=bytearray(4096)
        tex[:8]=bytes([255,0,0,255,0,255,0,255] if not frame else [0,0,255,255,255,255,0,255])
        compare(f'guest-{frame}-texture.bin',tex)
    print('PASS GPU driver A/B frames: full BCL/RCL/tile lists, shader/texture/sampler records against Mesa XML; BE vertices/UIF bytes')

    for case in range(24):
        w,h=(641,479) if case&1 else (1920,1080)
        flags=1 | (2 if case%3 else 0) | 8 | 16 | 64
        kwargs=dict(clear=case%4,draws=0 if case==23 else 1,flags=flags,env=case%2,func=case%8,
                    src=case%11,dst=(case+1)%11,mask=case%16,linear=case%2,wrap_u=case%2,wrap_v=(case//2)%2,fmt=case%3)
        result=expected(w,h,**kwargs)
        for kind,data in zip(['bcl','rcl','tile','record'],result):
            if kind=='record' and case==23:data=b'' # No referenced shader record in a clear-only RCL.
            compare(f'job-{case}-{kind}.bin',data)
    print('PASS GPU 24 jobs: all depth functions, blend factors, masks, filters, load/clear paths, odd/max dimensions against XML')

    for case in range(40):
        kind,func=divmod(case,8)
        flags=1|8|16|32|(2 if kind else 0)
        env=0 if kind==2 else 1 if kind==1 else kind-1 if kind else 0
        result=expected(640,480,flags=flags,env=env,alpha_func=func,alpha_ref=(case*7)%256,env_color=0x805020c0)
        for name,data in zip(['bcl','rcl','tile','record'],result): compare(f'job-{24+case}-{name}.bin',data)
    print('PASS Mesa XML 40 shader jobs: five environments, all alpha functions, late-Z record, uniform order and reference/env colour')

    from qpu_asm import shaders, assemble
    programs=shaders();image=bytearray(16512)
    names=['cs','vs','color_fs','mod_fs','replace_fs','decal_fs','blend_fs',
           'color_alpha_fs','mod_alpha_fs','replace_alpha_fs','decal_alpha_fs','blend_alpha_fs']
    for i,name in enumerate(names):
        data=b''.join(struct.pack('<Q',assemble(line)) for line in programs['guest_'+name])
        assert len(data)<=1024
        image[i*1024:i*1024+len(data)]=data
    image[16384:16384+28]=struct.pack('<7f',-320,-240,256,2/640,-2/480,2,-1)
    compare('job-64-programs.bin',image)
    print('PASS runtime shader upload: all twelve programs, slot addresses, LE words, viewport uniforms and zero default attributes')

if __name__ == "__main__":
    check_base()

# A real migrated 64x64 chain: packet fields derived from Mesa XML, not builder bit positions.
if pathlib.Path('mip-record.bin').exists():
    data=Path('mip-record.bin').read_bytes()
    texture=pack('Texture Shader State',{'Texture base pointer':0x2000000+16384+8192,
        'Array Stride (64-byte aligned)':256,'Image Width':64,'Image Height':64,'Image Depth':1,
        'Texture type':'Texture Data Format RGBA8','Extended':1,'Swizzle R':2,'Swizzle G':3,
        'Swizzle B':4,'Swizzle A':5,'Max Level':6,'Level 0 is strictly UIF':1,'UIF XOR disable':1})
    sampler=pack('Sampler State',{'Wrap R':'REPEAT','Wrap S':'CLAMP','Wrap T':'CLAMP',
        'Mip filter Nearest':0,'Min filter Nearest':0,'Mag filter Nearest':0,'Max Level-of-Detail':6})
    assert data[128:128+len(texture)]==texture
    assert data[160:160+len(sampler)]==sampler
    for mip in range(3):
        for min_linear in range(2):
            for mag_linear in range(2):
                f=16+4*mip+2*min_linear+mag_linear
                data=Path(f'mip-filter-{f}-record.bin').read_bytes()
                sampler=pack('Sampler State',{'Wrap R':'REPEAT','Wrap S':'CLAMP','Wrap T':'CLAMP',
                    'Mip filter Nearest':mip!=2,'Min filter Nearest':not min_linear,
                    'Mag filter Nearest':not mag_linear,'Max Level-of-Detail':6 if mip else 1/256})
                assert data[128:128+len(texture)]==texture
                assert data[160:160+len(sampler)]==sampler
    print('PASS Mesa XML mip chain address/max level and all 12 min/mag/mip sampler combinations')

if Path('job-95-programs.bin').exists():
    from qpu_asm import shaders, assemble
    programs=shaders();image=bytearray(20480)
    names=['color','mod','replace','decal','blend']
    for i in range(10):
        name='guest_'+names[i%5]+('_alpha' if i>=5 else '')+'_fog_fs'
        data=b''.join(struct.pack('<Q',assemble(line)) for line in programs[name]);assert len(data)<=2048
        image[i*2048:i*2048+len(data)]=data
    compare('job-95-programs.bin',image)
    for case in range(30):
        kind=case//6;mode=case%3+1;alpha=case//3%2
        env=0 if kind==2 else 1 if kind==1 else kind-1 if kind else 0
        flags=1|8|16|128|(2 if kind else 0)|(32 if alpha else 0)
        result=expected(640,480,flags=flags,env=env,alpha_func=4,alpha_ref=128,env_color=0x805020c0,fog=True)
        for name,data in zip(['bcl','rcl','tile','record'],result):compare(f'job-{65+case}-{name}.bin',data)
        u=struct.pack('<If',0,1.)
        if kind:
            u+=p('TMU Config Parameter 0',**{'Texture state address':record+128,'Return words of texture data':3})
            u+=p('TMU Config Parameter 1',**{'Sampler state address':record+160})
            if env!=1:u+=struct.pack('<f',1.)
            if env==3:u+=struct.pack('<3f',80/255,32/255,192/255)
        u+=struct.pack('<3fI5f',1.,0.,.25,mode,-1.4426950408889634,1.,32/255,64/255,96/255)
        if alpha:u+=struct.pack('<2f3I',255.,.5,128,4,0xffffff84)
        else:u+=struct.pack('<I',0xffffffff)
        compare(f'job-{65+case}-uniform.bin',u.ljust(128,b'\0'))
    print('PASS Mesa XML 30 fog jobs: three modes x five environments x alpha, private uniforms and generated program slots')

if Path('primitive-0-bcl.bin').exists():
    for case in range(4):
        bcl,rcl,tl,record0=expected(64,64,flags=1,draws=2,func=1)
        record1=expected(64,64,flags=1,rec_index=1,first_vertex=3)[3]
        for kind,data in [('bcl',bcl),('rcl',rcl),('tile',tl.ljust(64,b'\0')),('record',record0+record1)]:
            compare(f'primitive-{case}-{kind}.bin',data)
        wire=Path(f'primitive-{case}-input.bin').read_bytes();vertices=b''
        for i in range(6):
            x,y,z,q,u,v,color,_=struct.unpack_from('>6f2I',wire,i*32)
            vertices+=struct.pack('<10f',x,y,z,q,*((color>>sh&255)/255 for sh in (16,8,0,24)),u,v)
        compare(f'primitive-{case}-vertices.bin',vertices)
    print('PASS Mesa XML expanded primitives: four complete BCL/RCL/record frames and exact BE-to-LE vertex conversion')

if Path('mt-0-record.bin').exists():
    from qpu_mt import blocks,links
    from qpu_asm import guest_shaders,assemble
    block=blocks(guest_shaders())
    vs=b''.join(struct.pack('<Q',assemble(x)) for x in block['VS']).ljust(1024,b'\0')
    for op in range(12):
        c=[2,0,0,0]+[4,4,0,2,4,8,10,12,1,1,0xffffffff]+[op,min(op,9),16,3,4,24,11,12,2,4,0x80604020]
        bcl,rcl,tl,rec=expected(64,64,flags=1|2|4|256|512,multi=True,dual=True)
        rec=bytearray(rec)
        ts=p('Texture Shader State',**{'Texture base pointer':base+0x1000000+4096,'Array Stride (64-byte aligned)':16,
            'Image Width':2,'Image Height':1,'Image Depth':1,'Texture type':'Texture Data Format RGBA8','Extended':1,
            'Swizzle R':2,'Swizzle G':3,'Swizzle B':4,'Swizzle A':5,'Level 0 is strictly UIF':1,'UIF XOR disable':1})
        sampler=p('Sampler State',**{'Wrap R':'REPEAT','Wrap S':'CLAMP','Wrap T':'CLAMP','Mip filter Nearest':1,
            'Min filter Nearest':1,'Mag filter Nearest':1})
        rec[192:192+len(ts)]=ts;rec[224:224+len(sampler)]=sampler
        for name,data in [('bcl',bcl),('rcl',rcl),('record',rec),('vs',vs)]:compare(f'mt-{op}-{name}.bin',data)
        uni=struct.pack('<Iff',1,1.,.5)
        for t in range(2):
            uni+=p('TMU Config Parameter 0',**{'Texture state address':record+128+64*t,'Return words of texture data':3})
            uni+=p('TMU Config Parameter 1',**{'Sampler state address':record+160+64*t})
        for st in range(2):uni+=struct.pack('<4f',*((c[14+11*st]>>shift&255)/255 for shift in (16,8,0,24)))
        uni+=struct.pack('<I',0xffffffff);compare(f'mt-{op}-uniform.bin',uni.ljust(128,b'\0'))
        mt_code=b''.join(struct.pack('<Q',assemble(x)) for name in links(c,1,False,False) for x in block[name])
        assert len(mt_code)<=4096
        compare(f'mt-{op}-code.bin',mt_code.ljust((len(mt_code)+63)//64*64,b'\0'))
        vertices=b''.join(struct.pack('<13f',8+(48 if v==1 else 0),8+(48 if v==2 else 0),.5,.5,1,1,1,1,.25,.75,.625,.125,.25) for v in range(3))
        compare(f'mt-{op}-vertices.bin',vertices)
    print('PASS Mesa XML two-TMU lists/records/attributes/samplers, BE vertices and 12 runtime programs against readable QPU blocks')

if Path('stencil-0-bcl.bin').exists():
    for i in range(8):
        st=[1,i,0x6a,0xf3,0x5a,i,(i+1)%8,(i+2)%8]
        bcl,rcl,tl,rec=expected(64,64,flags=1|8|16,stencil=st)
        for name,data in [('bcl',bcl),('rcl',rcl),('tile',tl.ljust(128,b'\0')),('record',rec)]:compare(f'stencil-{i}-{name}.bin',data)
    print('PASS Mesa XML stencil: eight BCL/RCL/S8 load-store/record fixtures, both faces and three independent operations')

if Path('direct-1-bcl.bin').exists():
    for case,fmt in [(1,1),(6,0)]:
        bcl,rcl,tl,rec=expected(128,64,flags=1,fmt=fmt,color_address=0x4000040,color_pitch=128*(4 if fmt==1 else 2)+64)
        for name,data in [('bcl',bcl),('rcl',rcl),('tile',tl.ljust(128,b'\0')),('record',rec)]:compare(f'direct-{case}-{name}.bin',data)
    print('PASS Mesa XML direct RGB565/BGRA8: leased GPU VA, guest row stride and unchanged bin/shader/depth packets')

if Path('factor-bcl.bin').exists():
    want=dict(zip(('bcl','rcl','tile','record'),expected(64,64,clear=3,flags=129,fog=True,factor=True)))
    for name in ('bcl','rcl','record'):
        assert Path('factor-'+name+'.bin').read_bytes()==want[name],name
    factor_tile=Path('factor-tile.bin').read_bytes()
    assert factor_tile[:len(want['tile'])]==want['tile']
    from qpu_mt import blocks,links
    from qpu_asm import guest_shaders,assemble
    blocks=blocks(guest_shaders())
    factor_code=sum((blocks[n] for n in links([0]*26,0,True,False,True,False)),[])
    actual=Path('factor-fs.bin').read_bytes()
    wanted=b''.join(struct.pack('<Q',assemble(line)) for line in factor_code)
    assert actual==wanted+bytes((-len(wanted))%64)
    vs=b''.join(struct.pack('<Q',assemble(line)) for line in blocks['VS_FACTOR0'])
    assert Path('factor-vs.bin').read_bytes()[:len(vs)]==vs
    u=struct.pack('<I2f',0,1,.5)+bytes(32)+struct.pack('<3fI',0,0,1,0xffffffff)
    assert Path('factor-uniform.bin').read_bytes()==u+bytes(128-len(u))
    vertices=b''.join(struct.pack('<14f',5+(50 if i==1 else 0),5+(50 if i==2 else 0),.5,.5,1,0,0,1,0,0,0,0,1,.25) for i in range(3))
    assert Path('factor-vertex.bin').read_bytes()==vertices
    print('PASS Mesa XML fog-factor: BCL affine varying/reset, RCL load/store, four attributes, uniforms and generated CS/VS/FS')
