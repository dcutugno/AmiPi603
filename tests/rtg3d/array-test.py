#!/usr/bin/env python3
"""MPL-2.0. Actual driver array/fog callbacks; API facts only, no SDK build dependency."""
from pathlib import Path
import os,re,subprocess,tempfile
root=Path(__file__).resolve().parents[2]
s=(root/'drivers/warp3d/driver.c').read_text()
def function(name):
    start=s.index('static ',s.rfind('\n',0,s.index(name+'('))+1)
    at=s.index('{',start)+1;end=at;depth=1
    while depth:depth+=(s[end]=='{')-(s[end]=='}');end+=1
    return s[start:end]+'\n'
source=s[s.index('struct source {'):s.index('static void fetch(')]
code=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "enc.h"
#include "primitive.h"
struct Interface {int unused;};
enum {W3D_SUCCESS=0,W3D_ILLEGALINPUT=1,W3D_FOG_COORD=1u<<29,W3D_FOGCOORD_FLOAT=0,W3D_FOGCOORD_DOUBLE=1,
 W3D_INDEX_UBYTE=0,W3D_INDEX_UWORD=1,W3D_INDEX_ULONG=2,W3D_VERTEX_F_F_F=0,W3D_VERTEX_F_F_D=1,W3D_VERTEX_D_D_D=2,
 W3D_COLOR_FLOAT=0,W3D_COLOR_UBYTE=0x80000000u,W3D_CMODE_RGB=1,W3D_CMODE_BGR=2,W3D_CMODE_RGBA=4,W3D_CMODE_BGRA=8,W3D_CMODE_ARGB=16,
 W3D_VFORMAT_FOG=1,W3D_VFORMAT_COLOR=2,W3D_VFORMAT_PACK_COLOR=4,W3D_VFORMAT_SCOLOR=8,W3D_VFORMAT_PACK_SCOLOR=16,
 W3D_MAX_TMU=16,W3D_PRIMITIVE_TRIANGLES=0,W3D_PRIMITIVE_LINESTRIP=6,
 W3D_VFORMAT_TCOORD_0=32,W3D_VFORMAT_FOG_FACTOR=1u<<21,W3D_TEXCOORD_NORMALIZED=1};
typedef struct {float r,g,b,a;} W3D_Color;
typedef struct {float x,y;double z;float w,u,v;W3D_Color color;} W3D_Vertex;
typedef struct {unsigned texwidth,texheight;} W3D_Texture;
struct dctx {unsigned fog_mode,fog_factor_array;struct enc e;};
typedef struct {
 struct dctx* driver;unsigned state,VPMode,VPFlags,CPMode,CPFlags,TPFlags[2],FCPMode,FCPStride,FCPFlags;
 void *VertexPointer,*ColorPointer,*TexCoordPointer[2],*FogCoordPointer;
 int VPStride,CPStride,TPStride[2],TPVOffs[2],TPWOffs[2];W3D_Texture* CurrentTex[2];
} W3D_Context;
#define IN(c, ...) assert((c) && (c)->driver)
#define LOG(...) ((void)0)
#define L(x) ((long)(x))
'''+source+function('channel')+function('argb')+function('fetch')+function('W3DHW_FogCoordPointer')+function('W3DHW_InterleavedArray')+function('W3DHW_VertexPointer')+function('W3DHW_TexCoordPointer')+function('W3DHW_ColorPointer')+r'''
static struct vx captured[3];
static unsigned backend_caps=RTG3D_CAP_MULTITEXTURE;
static uint32_t draw(W3D_Context* c,W3D_Texture* t,uint32_t primitive,uint32_t n,struct source* src) {
 (void)t;assert(primitive==W3D_PRIMITIVE_TRIANGLES && n==3);
 src->c=c;src->dual=!!(c->driver->e.state[0]&RTG3D_TEXTURE1);src->gouraud=1;src->su=src->sv=1;
 memset(captured,0,sizeof(captured));for(unsigned i=0;i<3;i++)fetch(src,i,captured+i);
 return 0;
}
'''+function('W3DHW_DrawArray')+function('W3DHW_DrawElements')+function('W3DHW_BindTexture')+r'''
int main(void) {
 struct dctx d={0};W3D_Context c={.driver=&d,.state=W3D_FOG_COORD};
 float vertices[3][11]={{1,2,.5,.25,1,0,0,1,.2,.3,.5},{3,4,.5,.5,0,1,0,1,.4,.5,1},{5,6,.5,1,0,0,1,1,.6,.7,2}};
 assert(!W3DHW_InterleavedArray(0,&c,(uint8_t*)vertices,44,W3D_VFORMAT_FOG_FACTOR|W3D_VFORMAT_COLOR|W3D_VFORMAT_TCOORD_0,1));
 assert(d.fog_factor_array && c.FogCoordPointer==&vertices[0][3]);
 struct source src={.c=&c,.su=1,.sv=1,.gouraud=1};struct vx v;
 for(unsigned i=0;i<3;i++) {
   fetch(&src,i,&v);assert(v.fog_factor==vertices[i][3]&&v.q==vertices[i][10]&&v.x==vertices[i][0]);
 }
 double factors[3]={.1,.2,.3};c.FogCoordPointer=factors+2;c.FCPStride=(unsigned)-8;c.FCPMode=W3D_FOGCOORD_DOUBLE;
 assert(!W3DHW_FogCoordPointer(0,&c)&&!d.fog_factor_array);
 for(unsigned i=0;i<3;i++){fetch(&src,i,&v);assert(fabs(v.fog_factor-factors[2-i])<1e-7);}
 uint16_t indices[3]={2,0,1};src.index=indices;src.index_type=W3D_INDEX_UWORD;fetch(&src,0,&v);assert(fabs(v.fog_factor-.1)<1e-7);
 c.FogCoordPointer=0;c.FCPMode=99;assert(!W3DHW_FogCoordPointer(0,&c));fetch(&src,0,&v);assert(v.fog_factor==1);
 assert(!W3DHW_InterleavedArray(0,&c,0,0,0,0)&&!c.FogCoordPointer);
 struct vx q[6];assert(primitiveQuad(&v,0,1,q));assert(q[0].fog_factor==v.fog_factor);
 // GLQuake/MiniGL describes three sets; only 1 or 2 are enabled. Padding is deliberate.
 struct {float xyz[3],fog,color[4],secondary[4],uv[3][3],pad[33];} mini[3];
 _Static_assert(sizeof(mini[0])==216,"MiniGL stride");
 W3D_Texture texture={2,1};c.CurrentTex[0]=c.CurrentTex[1]=&texture;c.state=0;
 for(unsigned i=0;i<3;i++) {
  memset(mini+i,0xa5,sizeof(mini[i]));
  for(unsigned k=0;k<3;k++)mini[i].xyz[k]=vertices[i][k];mini[i].fog=.123f;
  for(unsigned k=0;k<4;k++){mini[i].color[k]=vertices[i][4+k];mini[i].secondary[k]=1-mini[i].color[k];}
  for(unsigned k=0;k<3;k++){mini[i].uv[0][k]=vertices[i][8+k];mini[i].uv[1][k]=.1f*(i+k+1);mini[i].uv[2][k]=999.f;}
 }
 for(unsigned dual=0;dual<2;dual++) {
  struct vx reference[3];d.e.state[0]=dual?RTG3D_TEXTURE1:0;
  c.VertexPointer=mini;c.VPStride=216;c.VPMode=W3D_VERTEX_F_F_F;
  c.ColorPointer=mini[0].color;c.CPStride=216;c.CPMode=W3D_COLOR_FLOAT|W3D_CMODE_RGBA;
  for(unsigned unit=0;unit<2;unit++) {
   c.TexCoordPointer[unit]=mini[0].uv[unit];c.TPStride[unit]=216;c.TPVOffs[unit]=4;c.TPWOffs[unit]=8;c.TPFlags[unit]=1;
  }
  assert(!W3DHW_VertexPointer(0,&c)&&!W3DHW_ColorPointer(0,&c));
  assert(!W3DHW_TexCoordPointer(0,&c,0xdeadbeef)); // r5 is deliberately not treated as unit.
  assert(!W3DHW_DrawArray(0,&c,0,0,3));memcpy(reference,captured,sizeof(reference));
  assert(!W3DHW_InterleavedArray(0,&c,(uint8_t*)mini,216,0xEB,1));
  assert(!W3DHW_DrawArray(0,&c,0,0,3));assert(!memcmp(reference,captured,sizeof(reference)));
  uint8_t ib[3]={2,0,1};uint16_t iw[3]={2,0,1};uint32_t il[3]={2,0,1};void* indices[]={ib,iw,il};
  for(unsigned type=0;type<3;type++) {
   assert(!W3DHW_DrawElements(0,&c,0,type,3,indices[type]));
   for(unsigned i=0;i<3;i++)assert(!memcmp(reference+ib[i],captured+i,sizeof(struct vx)));
  }
 }
 c.VertexPointer=0;c.VPMode=999;assert(!W3DHW_VertexPointer(0,&c));
 assert(!W3DHW_BindTexture(0,&c,15,0));assert(W3DHW_BindTexture(0,&c,2,&texture)==W3D_ILLEGALINPUT);
 puts("PASS actual MiniGL array callbacks: format 0xEB stride 216 flags 1, DrawArray/Elements x three index types, one/two TMUs vs separate pointers");
 puts("PASS actual driver fog arrays: float/double, negative stride, index order, factor layout and optional NULL");
}
'''
with tempfile.TemporaryDirectory(prefix='rtg3d-array-') as tmp:
 p=Path(tmp);(p/'test.c').write_text(code)
 subprocess.run([os.environ.get('CC','cc'),'-std=c11','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
 '-I'+str(root/'firmware/include'),'-I'+str(root/'drivers/warp3d'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)

# Optional comparison against a separately supplied interface table.
import os
note = Path(os.environ.get('W3D_INTERFACE_TABLE', root/'tests/reference/interface-table.md'))
if not note.is_file():
    print('SKIP optional interface-table comparison: no input supplied')
else:
    # Same order as the ELF checker, but no dependency on a stale locally-built binary.
    abi=note.read_text()
    abi=abi[abi.index('### 2.2'):abi.index('### 2.3')]
    expected={int(m.group(1)):m.group(2) for m in re.finditer(r'^\| (\d+) \| `?(-?\w+)',abi,re.M)}
    table=s[s.index('const APTR main_vectors[]'):s.index('_Static_assert(sizeof(main_vectors)')]
    methods=re.findall(r'V\((\w+)\)',table)
    assert methods==[expected[o] for o in range(76,392,4)]
    assert len(methods)+4==83 and '(APTR)-1' in table
    print('PASS source driver vectors: 83 entries and terminator agree with check-vectors ABI order')
