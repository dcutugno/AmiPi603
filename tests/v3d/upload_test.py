#!/usr/bin/env python3
"""MPL-2.0. Actual mip upload entrypoints, public API field facts; no private SDK."""
import pathlib,subprocess,tempfile,os
root=pathlib.Path(__file__).resolve().parents[2]
s=(root/'drivers/warp3d/driver.c').read_text()
def extract(name):
    result='void' if name=='unload' else 'uint32_t'
    start=s.index('static '+result+' '+name+'(');end=s.index('{',start)+1;n=1
    while n:n+=(s[end]=='{')-(s[end]=='}');end+=1
    return s[start:end]
source=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "residency.h"
#include "enc.h"
#define MAX_TEXTURE 1024
#define W3D_SUCCESS 0
#define W3D_ILLEGALINPUT 1
#define W3D_UNSUPPORTEDTEXFMT 2
#define W3D_NOPALETTE 3
#define W3D_NOGFXMEM 4
#define W3D_NOMEMORY 5
#define W3D_NOMIPMAPS 6
#define W3D_TRUE 1
#define W3D_FALSE 0
#define W3D_MODULATE 3
#define W3D_CHUNKY 9
#define W3D_R8G8B8 10
#define SAY(...) ((void)0)
#define IN(...) ((void)0)
struct Interface { int unused; };
struct dctx { struct enc e; const struct slot* keep_texture; };
typedef struct { void* driver; } W3D_Context;
typedef struct { int left,top,width,height; } W3D_Scissor;
typedef struct { void* driver; int texfmtsrc,texwidth,texheight,bytesperrow,mipmap,resident; void* texsource; void* mipmaps[16]; uint32_t* palette; } W3D_Texture;
static unsigned backend_caps=59, backend_v71;
static const unsigned texture_format[15]={1};
struct TagItem { unsigned tag,value; };
enum { AVT_Type, MEMF_SHARED, AVT_ClearWithValue, TAG_END };
struct Sys { void (*Forbid)(struct Sys*);void (*Permit)(struct Sys*);void* (*AllocVecTagList)(struct Sys*,unsigned,const struct TagItem*); };
static unsigned lock_depth;
static void* allocate(struct Sys* s,unsigned n,const struct TagItem* t) { (void)s;(void)t;assert(lock_depth);return calloc(1,n); }
static void forbid(struct Sys* s) { (void)s;lock_depth++; }
static void permit(struct Sys* s) { (void)s;assert(lock_depth);lock_depth--; }
static struct Sys stub={forbid,permit,allocate};static struct Sys* sys=&stub;
static unsigned created,updated,calls,released,fail_level=99;
static unsigned base_pitch=256;
uint32_t enc_flush(struct enc* e) { (void)e;return 0; }
uint32_t enc_tex_create_level(struct enc* e,uint32_t h,uint32_t l,uint32_t w,uint32_t height,uint32_t ea) {
    (void)e;assert(h==1&&l<=6&&w==(64u>>l)&&height==w);assert(ea==0x100000+l*65536);
    if (backend_v71 && (l || base_pitch <= 1024)) {
        assert(e->create_pitch==(l?w*4:base_pitch) && e->create_format==RTG3D_ARGB8);
    }
    else assert(!e->create_pitch);
    created|=1u<<l;return 0;
}
uint32_t enc_tex_try_create_level(struct enc* e,uint32_t h,uint32_t l,uint32_t w,uint32_t height,uint32_t ea) {
    return enc_tex_create_level(e,h,l,w,height,ea);
}
uint32_t enc_tex_update_level(struct enc* e,uint32_t h,uint32_t l,uint32_t x,uint32_t y,uint32_t w,uint32_t height,uint32_t f,uint32_t ea,uint32_t pitch) {
    (void)e;assert(h==1&&l<=6&&!x&&!y&&w==(64u>>l)&&height==w&&f==RTG3D_ARGB8);
    assert(ea==0x100000+l*65536&&pitch==(l?w*4:base_pitch));
    assert(!e->create_pitch);
    updated|=1u<<l;calls++;return l==fail_level?RTG3D_NO_MEMORY:0;
}
uint32_t enc_tex_release(struct enc* e,uint32_t h) { (void)e;assert(h==1);released++;return 0; }
'''
source+='\n'.join(extract(n) for n in ('texture_error','uploadLevelLocked','uploadLevel','mipLast','upload','unload','updateTexImageLocked','W3DHW_UpdateTexImage','W3DHW_UpdateTexSubImage'))
source+=r'''
int main(void) {
    struct dctx d={0};W3D_Context c={&d};W3D_Texture t={0};
    t.texwidth=t.texheight=64;t.mipmap=1;t.texsource=(void*)0x100000;t.bytesperrow=256;
    for(unsigned i=0;i<6;i++)t.mipmaps[i]=(void*)(uintptr_t)(0x110000+i*65536);
    assert(!upload(&c,&t,0,0,64,64));assert(created==127&&updated==127&&calls==7);
    assert(((struct slot*)t.driver)->levels==127&&t.resident);
    created=updated=calls=0;
    assert(!W3DHW_UpdateTexImage(0,&c,&t,2,4));assert(!created&&updated==28&&calls==3);
    assert(W3DHW_UpdateTexImage(0,&c,&t,7,7)==W3D_ILLEGALINPUT);
    t.mipmap=0;created=updated=calls=0;
    assert(!W3DHW_UpdateTexImage(0,&c,&t,0,6));assert(updated==1&&calls==1&&!created);
    updated=calls=0;W3D_Scissor rect={0,0,64,64};
    assert(!W3DHW_UpdateTexSubImage(0,&c,&t,0,6,&rect));assert(updated==1&&calls==1);
    t.mipmap=1;
    fail_level=2;assert(upload(&c,&t,0,0,64,64)==W3D_NOGFXMEM);assert(!t.resident);
    fail_level=99;assert(!upload(&c,&t,0,0,64,64));assert(t.resident);
    unload(&c,&t);assert(released==1&&!((struct slot*)t.driver)->levels);
    backend_v71=1; created=updated=0;
    assert(!upload(&c,&t,0,0,64,64));assert(t.resident&&created==127&&!updated);
    assert(!upload(&c,&t,0,0,64,64));assert(updated==127);
    unload(&c,&t); assert(released==2); backend_v71=0;
    t.mipmaps[2]=0;
    assert(upload(&c,&t,0,0,64,64)==W3D_UNSUPPORTEDTEXFMT);
    assert(!t.resident&&((struct slot*)t.driver)->levels==7);
    unload(&c,&t);assert(released==3&&!((struct slot*)t.driver)->levels);
    backend_v71=1; t.mipmap=0;
    for (base_pitch=1024; base_pitch<=1028; base_pitch+=4) {
        t.bytesperrow=base_pitch; created=updated=0;
        assert(!upload(&c,&t,0,0,64,64));
        assert(t.resident && created==1 && updated==(base_pitch>1024));
        assert(!d.e.create_pitch);
        unload(&c,&t);
    }
    puts("PASS Pi 5 native CREATE: seven mip levels, subsequent UPDATE, padded 64 KiB boundary and fallback");
    assert(!lock_depth);free(t.driver);
    puts("PASS actual mip driver upload: public mipmaps[0]=level1, complete chain, per-level update, dimensions/stride/addresses, retry, partial-chain release, no-mip last clamp in both callbacks");
}
'''
with tempfile.TemporaryDirectory(prefix='v3d-upload-') as tmp:
    p=pathlib.Path(tmp);(p/'t.c').write_text(source)
    subprocess.run([os.environ.get('CC','cc'),'-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-pointer-to-int-cast','-Wno-unused-parameter',
        '-I'+str(root/'firmware/include'),'-I'+str(root/'drivers/warp3d'),str(p/'t.c'),'-o',str(p/'t')],check=True)
    subprocess.run([str(p/'t')],check=True)
