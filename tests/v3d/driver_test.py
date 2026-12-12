#!/usr/bin/env python3
"""MPL-2.0. Compile actual pure driver entry points with minimal host ABI stubs (no private SDK)."""
import os, pathlib, re, subprocess, tempfile
root=pathlib.Path(__file__).resolve().parents[2]
s=(root/'drivers/warp3d/driver.c').read_text()
def extract(name):
    start=s.index('static uint32_t '+name+'(')
    opening=s.index('{',start);end=opening+1;depth=1
    while depth:
        depth+=(s[end]=='{')-(s[end]=='}');end+=1
    return s[start:end]
functions='\n'.join(extract(n) for n in ('W3DHW_Query','W3DHW_SetAlphaMode','W3DHW_SetTexEnv','W3DHW_SetFilter','W3DHW_SetFogParams'))
queries=sorted(set(re.findall(r'W3D_Q_\w+',functions))|{'W3D_Q_FOGGING','W3D_Q_MIPMAPPING'})
source='''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "rtg3d_protocol.h"
#define LOG(...) ((void)0)
#define IN(...) ((void)0)
#define MAX_TEXTURE 1024
#define W3D_SUCCESS 0
#define W3D_FULLY_SUPPORTED 3
#define W3D_PARTIALLY_SUPPORTED 4
#define W3D_NOT_SUPPORTED 5
#define W3D_UNSUPPORTEDATEST 9
#define W3D_UNSUPPORTEDTEXENV 10
#define W3D_ILLEGALINPUT 11
#define W3D_ZFLOAT32_SNONE_BIT 1
#define W3D_ZFLOAT32_SNONE 1
#define W3D_REPLACE 1
#define W3D_BLEND 4
#define W3D_GLOBALTEXENV 1
#define W3D_NEAREST 1
#define W3D_LINEAR 2
#define W3D_NEAREST_MIP_NEAREST 3
#define W3D_NEAREST_MIP_LINEAR 4
#define W3D_LINEAR_MIP_NEAREST 5
#define W3D_LINEAR_MIP_LINEAR 6
#define W3D_UNSUPPORTEDFILTER 12
#define W3D_WARNING 13
#define W3D_FOG_LINEAR 1
#define W3D_FOG_EXP 2
#define W3D_FOG_EXP_2 3
#define W3D_FOG_INTERPOLATED 4
#define W3D_UNSUPPORTEDFOG 14
struct Interface { int unused; };
typedef struct { void* driver; unsigned state; } W3D_Context;
typedef struct { void* driver; unsigned mipmap; } W3D_Texture;
typedef struct { float r,g,b,a; } W3D_Color;
typedef float W3D_Float;
typedef struct { float fog_start,fog_end,fog_density; W3D_Color fog_color; } W3D_Fog;
struct enc { unsigned fog[5]; };
static void enc_fog(struct enc* e,const uint32_t* f) { for(unsigned i=0;i<5;i++)e->fog[i]=f[i]; }
struct dctx { unsigned fog_mode; unsigned afunc,aref; struct enc e; };
struct slot { unsigned env,envcolor,filter; };
static unsigned backend_caps;
static const uint8_t compare[9]={7,0,1,6,3,4,5,2,7};
static const uint8_t environment[5]={1,0,2,1,3};
static unsigned channel(float v) { return v>=1?255:v>0?(unsigned)(v*255+.5f):0; }
static unsigned argb(float r,float g,float b,float a) { return channel(a)<<24|channel(r)<<16|channel(g)<<8|channel(b); }
'''+ 'enum { '+','.join(queries)+' };\n'+functions+r'''
int main(void) {
    struct dctx d={0};struct slot slot={0};W3D_Context c={&d,0};W3D_Texture t={&slot,1};
    W3D_Float ref=.5f;W3D_Color color={1,0,.5f,1};
    for (unsigned backend=0;backend<9;backend++) {
        backend_caps=backend==0?2:backend==1?3:backend==2?27:backend==3?34:backend==4?59:backend==5?98:backend==6?123:backend==7?994:1019;
        assert(W3DHW_Query(0,&c,W3D_Q_DRAW_POINT_X,0)==W3D_FULLY_SUPPORTED);
        assert(W3DHW_Query(0,&c,W3D_Q_DRAW_LINE_X,0)==W3D_FULLY_SUPPORTED);
        unsigned wanted=backend==1?W3D_NOT_SUPPORTED:W3D_FULLY_SUPPORTED;
        assert(W3DHW_Query(0,&c,W3D_Q_ALPHATEST,0)==wanted);
        assert(W3DHW_Query(0,&c,W3D_Q_ALPHATESTMODES,0)==wanted);
        assert(W3DHW_Query(0,&c,W3D_Q_ENV_DECAL,0)==wanted);
        assert(W3DHW_Query(0,&c,W3D_Q_ENV_BLEND,0)==wanted);
        assert(W3DHW_Query(0,&c,W3D_Q_FOGGING,0)==((backend_caps&64)?W3D_FULLY_SUPPORTED:W3D_NOT_SUPPORTED));
        assert(W3DHW_Query(0,&c,W3D_Q_MIPMAPPING,0)==((backend_caps&32)?W3D_FULLY_SUPPORTED:W3D_NOT_SUPPORTED));
        assert(W3DHW_Query(0,&c,W3D_Q_INTERPOLATED,0)==((backend_caps&512)?W3D_FULLY_SUPPORTED:W3D_NOT_SUPPORTED));
        W3D_Fog fog={1,0,.25f,{.25f,.5f,.75f,1}};
        for (unsigned mode=1;mode<=4;mode++) {
            assert(W3DHW_SetFogParams(0,&c,&fog,mode)==((backend_caps&64)&&(mode<=3 || (mode==4 && (backend_caps&512)))?0:W3D_UNSUPPORTEDFOG));
            if ((backend_caps&64)&&mode==1) { assert(d.e.fog[0]==1&&d.e.fog[1]==0x3f800000&&d.e.fog[4]==0xff4080bf); }
        }
        for (unsigned min=1;min<=6;min++) for (unsigned mag=1;mag<=2;mag++) {
            unsigned expected=!(backend_caps&32)&&min>2?W3D_UNSUPPORTEDFILTER:0;
            assert(W3DHW_SetFilter(0,&c,&t,min,mag)==expected);
            if (!expected&&(backend_caps&32)) {
                unsigned mip=min>2?(min==4||min==6?2:1):0;
                assert(slot.filter==(16|(mag==2)|((min==2||min>=5)<<1)|(mip<<2)));
            }
        }
        for (unsigned mode=1;mode<=8;mode++) {
            unsigned expected=backend==1&&mode!=8?W3D_UNSUPPORTEDATEST:0;
            assert(W3DHW_SetAlphaMode(0,&c,mode,&ref)==expected);
            if (!expected) { assert(d.afunc==compare[mode]&&d.aref==128); }
        }
        for (unsigned env=1;env<=4;env++) {
            unsigned expected=backend==1&&(env==2||env==4)?W3D_UNSUPPORTEDTEXENV:0;
            assert(W3DHW_SetTexEnv(0,&c,&t,env,&color)==expected);
            if (!expected) { assert(slot.env==env&&slot.envcolor==0xffff0080); }
        }
    }
    puts("PASS actual driver Query/AlphaMode/TexEnv: software, old/new GPU capabilities; six min/two mag mip filters, linear/EXP/EXP2 fog, old/new capabilities");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='v3d-driver-') as tmp:
    tmp=pathlib.Path(tmp);(tmp/'test.c').write_text(source)
    subprocess.run([os.environ.get('CC','cc'),'-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
        '-I'+str(root/'firmware/include'),str(tmp/'test.c'),'-o',str(tmp/'test')],check=True)
    subprocess.run([str(tmp/'test')],check=True)
