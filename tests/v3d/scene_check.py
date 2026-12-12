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

import math
import pathlib
import struct
import sys
from xml_check import make_packer, compare, triangle, lists
from qpu_asm import shaders, assemble


def scene(test):
    if test < 8:
        return dict(kind=0, fmt=0, reverse=test&1, lequal=(test>>1)&1, equal=test>>2, linear=0, clamp=0, perspective=0)
    if test < 16:
        return dict(kind=1, fmt=0, reverse=0, lequal=0, equal=0, linear=test&1, clamp=(test>>1)&1, perspective=(test>>2)&1)
    return dict(kind=2 if test<20 else 3, fmt=test-16 if test<20 else 1,
                reverse=0, lequal=0, equal=0, linear=int(test==20), clamp=0, perspective=0)


def geometries(s):
    state = 12345
    def rand():
        nonlocal state
        state = (state * 1103515245 + 12345) & 0xffffffff
        return state
    count = 2 if s['kind']==0 else 400 if s['kind']==3 else 1
    for i in range(count):
        x,y,dx,dy,z,scheme = 64,48,512,384,.25,0
        if s['kind']==0:
            far = i ^ s['reverse']
            z = .75 if far and not s['equal'] else .25
            scheme = int(far)
        elif s['kind']==1:
            y,dx,dy,scheme = 64,128,128,2
        elif s['kind']==2:
            scheme = 3
        else:
            word=rand()
            x,y = (word>>8)%580,(word>>18)%420
            dx,dy,z,scheme = 60,60,((word>>4)&255)/256,2
        positions = [(x,y),(x+dx,y),(x,y+dy)]
        colors = ([(1,0,0,1),(0,1,0,1),(0,0,1,1)] if scheme==0 else
                  [(1,1,0,1)]*3 if scheme==1 else
                  [(1,.5,.25,1),(.25,1,.5,1),(.5,.25,1,1)] if scheme==2 else [(1,.25,.5,.5)]*3)
        uv = [(-.25,-.25),(1.75,-.25),(-.25,1.75)] if s['kind']==1 else [(0,0),(1,0),(0,1)]
        rhw = [1,.5,.25] if s['perspective'] else [1,1,1]
        yield positions, z, colors, uv, rhw


def pattern(x,y):
    return 32+3*x, 32+3*y, 192 if ((x//8)^(y//8))&1 else 64, 255


def reference(s, x, y):
    color = [18,52,86,255]; depth=1
    for pos,z,colors,uv,rhw in geometries(s):
        bx = (x+.5-pos[0][0])/(pos[1][0]-pos[0][0])
        by = (y+.5-pos[0][1])/(pos[2][1]-pos[0][1])
        bary = [1-bx-by,bx,by]
        if min(bary)<-1e-10:
            continue
        if min(abs(v) for v in bary)<1e-10:
            return None
        if z>depth or (z==depth and not s['lequal']):
            continue
        depth=z
        weights=[b*w for b,w in zip(bary,rhw)]
        weights=[w/sum(weights) for w in weights]
        shade=[sum(weights[j]*colors[j][c] for j in range(3)) for c in range(4)]
        if s['kind'] in (1,3):
            tx,ty=[sum(weights[j]*uv[j][c] for j in range(3))*64 for c in range(2)]
            if s['linear']:
                tx-=.5;ty-=.5
            ix,iy=math.floor(tx),math.floor(ty)
            fx,fy=(tx-ix,ty-iy) if s['linear'] else (0,0)
            wrap=lambda n:max(0,min(63,n)) if s['clamp'] else n%64
            tex=[sum(pattern(wrap(ix+dx),wrap(iy+dy))[c] * (fx if dx else 1-fx) * (fy if dy else 1-fy)
                     for dx in (0,1) for dy in (0,1)) for c in range(4)]
            color=[shade[c]*tex[c] for c in range(4)]
        elif s['kind']==2:
            color=[shade[c]*255*.5+color[c]*.5 for c in range(4)]
        else:
            color=[v*255 for v in shade]
    return color


def build(pack,s,base,tile,pool,target,tex):
    p=lambda name,**kw:pack(name,kw)
    geometry=list(geometries(s)); count=len(geometry); textured=s['kind'] in (1,3)
    bcl=p('Number of Layers', **{'Number of Layers':1})
    bcl+=p('Tile Binning Mode Cfg', **{'Width (in pixels)':640,'Height (in pixels)':480,
        'Number of Render Targets':1,'tile allocation initial block size':'tile allocation initial block size 128b'})
    bcl+=p('Flush VCD cache')+p('Occlusion Query Counter')+p('Start Tile Binning')
    bcl+=p('clip_window', **{'Clip Window Width in pixels':640,'Clip Window Height in pixels':480})
    bcl+=p('Cfg Bits', **{'Enable Forward Facing Primitive':1,'Enable Reverse Facing Primitive':1,
        'Depth-Test Function':'ALWAYS' if s['kind']==2 else 'LEQUAL' if s['lequal'] else 'LESS',
        'Z updates enable':s['kind']!=2,'Blend enable':s['kind']==2})
    bcl+=p('Point size',**{'Point Size':1.})+p('Line width',**{'Line width':1.})
    bcl+=p('Clipper XY Scaling',**{'Viewport Half-Width in 1/256th of pixel':81920.,'Viewport Half-Height in 1/256th of pixel':-61440.})
    bcl+=p('Clipper Z Scale and Offset',**{'Viewport Z Scale (Zc to Zs)':.5,'Viewport Z Offset (Zc to Zs)':.5})
    bcl+=p('Clipper Z min/max clipping planes',**{'Minimum Zw':0.,'Maximum Zw':1.})
    bcl+=p('Viewport Offset',**{'Fine X':320,'Fine Y':240})+p('Color Write Masks')
    bcl+=p('Blend Enables',Mask=s['kind']==2)
    bcl+=p('Blend Cfg',**{'Render Target Mask':1,'Color blend dst factor':'INV_SRC_ALPHA',
        'Color blend src factor':'SRC_ALPHA','Alpha blend dst factor':'INV_SRC_ALPHA','Alpha blend src factor':'SRC_ALPHA'})
    bcl+=p('Zero All Flat Shade Flags')+p('Zero All Non-perspective Flags')+p('Zero All Centroid Flags')
    bcl+=p('Transform Feedback Specs')+p('Sample State',Coverage=1.,Mask=15)
    bcl+=p('VCM Cache Size',**{'Number of 16-vertex batches for rendering':4,'Number of 16-vertex batches for binning':4})
    bcl+=p('GL Shader State',address=base+0x2000,**{'number of attribute arrays':3})
    for i in range(count):
        bcl+=p('Vertex Array Prims',mode='TRIANGLES',Length=3,**{'Index of First Vertex':i*3})
    bcl+=p('Flush')
    rec={'Enable clipping':1,'Turn off early-z test':1,'Disable implicit point/line varyings':1,
        'Fragment shader uses real pixel centre W in addition to centroid W2':1,
        'Number of varyings in Fragment Shader':6 if textured else 4,
        'Coordinate Shader output VPM segment size':1,'Coordinate Shader input VPM segment size':1,
        'Vertex Shader output VPM segment size':2,'Vertex Shader input VPM segment size':2,
        'Min Coord Shader input segments required in play':1,'Min Vertex Shader input segments required in play':1,
        'Address of default attribute values':base+0x3d80}
    for name,code,unif,final in [('Coordinate',0x3000,0x3c00,1),('Vertex',0x3400,0x3c10,1),('Fragment',0x3800,0x3c20,0)]:
        rec[name+' Shader Code Address']=base+code
        rec[name+' Shader Uniforms Address']=base+unif
        rec[name+' Shader 4-way threadable']=1
        rec[name+' Shader start in final thread section']=final
        rec[name+' Shader Propagate NaNs']=1
    record=p('GL Shader State Record',**rec)
    for index,(size,cs,vs) in enumerate([(0,4,4),(0,0,4),(3,3,3)]):
        record+=p('GL Shader State Attribute Record',Address=base+0x4000+16*index,Stride=44,**{
            'Vec size':size,'Type':'Attribute float','Number of values read by Coordinate shader':cs,
            'Number of values read by Vertex shader':vs,'Maximum Index':count*3-1})
    tstate=p('Texture Shader State',**{'Texture base pointer':tex,'Array Stride (64-byte aligned)':256,
        'Image Width':64,'Image Height':64,'Image Depth':1,'Texture type':'Texture Data Format RGBA8',
        'Extended':1,'Swizzle R':2,'Swizzle G':3,'Swizzle B':4,'Swizzle A':5,'Level 0 is strictly UIF':1,'UIF XOR disable':1})
    sampler=p('Sampler State',**{'Wrap R':'CLAMP' if s['clamp'] else 'REPEAT',
        'Wrap S':'CLAMP' if s['clamp'] else 'REPEAT','Wrap T':'CLAMP' if s['clamp'] else 'REPEAT',
        'Mip filter Nearest':1,'Min filter Nearest':not s['linear'],'Mag filter Nearest':not s['linear']})
    uniform=struct.pack('<2f8x4f',81920.,-61440.,81920.,-61440.,.5,.5)
    if textured:
        uniform+=p('TMU Config Parameter 0',**{'Texture state address':base+0x3d00,'Return words of texture data':3})
        uniform+=p('TMU Config Parameter 1',**{'Sampler state address':base+0x3d40})
    uniform+=struct.pack('<I',0xffffffff)
    draw=bytearray(73728)
    def put(offset,data):draw[offset:offset+len(data)]=data
    put(0,bcl);put(0x2000,record);put(0x3c00,uniform);put(0x3d00,tstate);put(0x3d40,sampler)
    for i in range(3):put(0x3d80+16*i,struct.pack('<4f',0,0,0,1))
    for name,offset in [('scene_cs',0x3000),('scene_vs',0x3400),('texture_fs' if textured else 'gouraud_fs',0x3800)]:
        put(offset,b''.join(struct.pack('<Q',assemble(line)) for line in shaders()[name]))
    vertices=b''
    for positions,z,colors,uv,rhw in geometry:
        for (x,y),color,tc,iw in zip(positions,colors,uv,rhw):
            vertices+=struct.pack('<11f',(x/320-1)/iw,(1-y/240)/iw,(2*z-1)/iw,1/iw,*color,*tc,iw)
    put(0x4000,vertices)
    common=p('Tile Rendering Mode Cfg (Common)',**{'Number of Render Targets':1,'Image Width (pixels)':640,
        'Image Height (pixels)':480,'Early-Z disable':1,'Internal Depth Type':'depth_24'})
    rcl=common+p('Tile Rendering Mode Cfg (Clear Colors Part1)',**{'Clear Color low 32 bits':0xff563412})
    rcl+=p('Tile Rendering Mode Cfg (Color)',**{'Render Target 0 Internal Type':'8'})
    rcl+=p('Tile Rendering Mode Cfg (ZS Clear Values)',**{'Z Clear Value':1.})
    rcl+=p('Tile List Initial Block Size',**{'Use auto-chained tile lists':1,'Size of first block in chained tile lists':1})
    rcl+=p('Multicore Rendering Tile List Set Base',address=pool)
    rcl+=p('Multicore Rendering Supertile Cfg',**{'Number of Bin Tile Lists':1,'Total Frame Height in Tiles':8,
        'Total Frame Width in Tiles':10,'Total Frame Height in Supertiles':8,'Total Frame Width in Supertiles':10,
        'Supertile Height in Tiles':1,'Supertile Width in Tiles':1})
    clear=p('Clear Tile Buffers',**{'Clear Z/Stencil Buffer':1,'Clear all Render Targets':1})
    for i in range(2):
        rcl+=p('Tile Coordinates')+p('End of Loads')+p('Store Tile Buffer General',**{'Buffer to Store':'None'})
        if not i:rcl+=clear
        rcl+=p('End of Tile Marker')
    rcl+=p('Flush VCD cache')
    tilelist=p('Tile Coordinates Implicit')+p('End of Loads')+p('Prim List Format',**{'primitive type':'List Triangles'})
    tilelist+=p('Branch to Implicit Tile List')
    tilelist+=p('Store Tile Buffer General',Address=target,**{'Output Image Format':'bgr565' if s['fmt']==2 else 'rgba8',
        'Height in UB or Stride':640*(2 if s['fmt']==2 else 4),'R/B swap':s['fmt'] in (1,3),'Channel Reverse':s['fmt']==3})
    tilelist+=clear+p('End of Tile Marker')+p('Return from sub-list')
    rcl+=p('Start Address of Generic Tile List',start=tile,end=tile+len(tilelist))
    for y in range(8):
        for x in range(10):
            rcl+=p('Supertile Coordinates',**{'column number in supertiles':x,'row number in supertiles':y})
    rcl+=p('End of rendering')
    return draw,bcl,rcl,tilelist


pack=make_packer(sys.argv[1])
for test in range(21):
    s=scene(test)
    for reloc in range(2):
        o=0x12000000 if reloc else 0
        for label,data in zip(['draw','bcl','rcl','tile'],build(pack,s,0x600000+o,0x11000+o,0x800000+o,0x401000+o,0xa00000+o)):
            compare(f'scene-{test}-{reloc}-{label}.bin',data)
print('PASS stage3 Mesa XML: 21 states x 2 relocations; BCL, RCL343/23, record36+48, texture/sampler/TMU; all draw bytes')
# Independent traversal: two 4-block-wide columns, 8 block rows, 2x2 utiles per block.
expected=bytearray()
for column in range(2):
    for by in range(8):
        for bx in range(4):
            for uy in range(2):
                for ux in range(2):
                    for py in range(4):
                        for px in range(4):
                            expected+=bytes(pattern(column*32+bx*8+ux*4+px,by*8+uy*4+py))
compare('scene-0-0-texture.bin',expected)
print('PASS UIF64 independent block/utile traversal, all 4096 RGBA texels')
compare('scene-0-0-ratios.bin',b''.join(struct.pack('<f',i*19/240) for i in range(-1000,1001)))
print('PASS integer IEEE binary32 conversion against 2001 Python float ratios')
checked=0
for test in range(21):
    data=pathlib.Path(f'scene-{test}-0-refs.bin').read_bytes()
    for off in range(0,len(data),9):
        x,y,valid=struct.unpack_from('<HHB',data,off)
        expected=reference(scene(test),x,y)
        assert bool(valid)==(expected is not None),(test,x,y,valid,expected)
        if valid:
            actual=data[off+5:off+9]
            assert all(abs(a-e)<2.1 for a,e in zip(actual,expected)),(test,x,y,actual,expected)
            checked+=1
print(f'PASS independent float reference: {checked} depth/order/Gouraud/perspective/nearest/bilinear/wrap/blend pixels')

for test in range(21):
    s=scene(test); valid=0
    for i in range(16):
        if s['kind']==1 and i<10:
            x,y=68+(i%5)*23,69+(i//5)*19
        elif i<10:
            x,y=96+(i%5)*64,96+(i//5)*120
        else:
            x,y=(639 if i&1 else 0),(479 if i==15 else (i-10)*95)
        valid+=reference(s,x,y) is not None
    assert valid>=12,(test,valid)
print('PASS runtime probe sets: at least 12 unambiguous samples in each scene')
