#!/usr/bin/env python3
"""MPL-2.0. Rectangle fixtures vs Mesa XML, using guest_check's licensed packet oracle.
No C packet bytes/constants are consumed to construct expected lists.
"""
import struct
from guest_check import expected, compare, pack


def vertex(x, y, z, color):
    return struct.pack('<10f', x, y, z, 1, *color, 0, 0)


def quad(x0, y0, x1, y1):
    color = (64/255, 128/255, 192/255, 128/255)
    return b''.join(vertex(x, y, .25, color) for x, y in
                    [(x0,y0),(x1,y0),(x0,y1),(x0,y1),(x1,y0),(x1,y1)])


def check_lists(case, fmt, flags, edge=False, textured=False):
    box = (1023,767,1,1) if edge else (173,91,327,336)
    common = dict(clear=0, fmt=fmt)
    clear = dict(flags=16 if flags&2 else 0, func=7, mask=15 if flags&1 else 0,
                 scissor=box, vertex_count=6)
    guest = dict(flags=(1|8|16|64)|(6 if textured else 0), env=1 if textured else 0, func=1, src=6, dst=7, mask=11,
                 scissor=(180,100,310,320))
    calls = [dict(clear, rec_index=0, first_vertex=0),
             dict(flags=0,func=7,mask=0,scissor=box,rec_index=1,first_vertex=6)] if edge else [
        dict(guest, rec_index=0, first_vertex=0),
        dict(clear, rec_index=1, first_vertex=3),
        dict(guest, rec_index=2, first_vertex=9)]
    prefix = expected(1024,768,draws=0,**common)[0][:-1]
    bodies=[]; records=[]
    for call in calls:
        bcl, _, _, record = expected(1024,768,**common,**call)
        assert bcl.startswith(prefix)
        bodies.append(bcl[len(prefix):-1]); records.append(record)
    bcl=prefix+b''.join(bodies)+pack('Flush', {})
    _, rcl, tl, _ = expected(1024,768,draws=len(calls),**common)
    x,y,w,h=box
    vertices=quad(x,y,x+w,y+h)
    if edge:
        vertices+=b''.join(vertex(x,y,.5,(1,1,1,1)) for x,y in [(1023,767),(1024,767),(1023,768)])
    if not edge:
        triangle=b''.join(vertex(x,y,.5,(1,1,1,1)) for x,y in [(200,120),(230,120),(200,150)])
        vertices=triangle+vertices+triangle
    for kind,data in [('bcl',bcl),('rcl',rcl),('tile',tl.ljust(64,b'\0')),
                      ('record',b''.join(records)),('vertices',vertices)]:
        compare(f'window-{case}-{kind}.bin',data)


for fmt in range(3):
    for flags in range(1,4):
        check_lists(fmt*3+flags-1,fmt,flags)
for flags in range(1,4):
    check_lists(9+flags-1,0,flags,True)
check_lists(12,0,3,textured=True)
print('PASS Mesa XML rectangle clears: 13 exact BCL/RCL/tile/record/vertex fixtures, ALWAYS Z, masks, restored state, native 565/BGRA')

# Independent pixel-centre coverage, including top-left tie breaking on the shared diagonal.
# The union must equal software clear's half-open rectangle, with no gaps/double fragments.
def triangle_hits(t, px, py):
    for a,b in zip(t,t[1:]+t[:1]):
        dx,dy=b[0]-a[0],b[1]-a[1]
        e=dx*(py-a[1])-dy*(px-a[0])
        top_left=dy<0 or (dy==0 and dx>0)
        if e<0 or (e==0 and not top_left):
            return 0
    return 1

for x0,y0,w,h in [(173,91,327,336),(0,0,1,1),(1023,767,1,1),(3,7,16,16)]:
    p=[(x0,y0),(x0+w,y0),(x0,y0+h),(x0+w,y0+h)]
    triangles=[[p[i] for i in indices] for indices in [(0,1,2),(2,1,3)]]
    for y in range(y0-1,y0+h+1):
        for x in range(x0-1,x0+w+1):
            hits=sum(triangle_hits(t,x+.5,y+.5) for t in triangles)
            assert hits==int(x0<=x<x0+w and y0<=y<y0+h),(x,y,hits)
print('PASS independent pixel-centre clear coverage matches software half-open edges, including shared diagonal and 1-pixel rectangles')
