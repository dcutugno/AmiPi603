#!/usr/bin/env python3
"""MPL-2.0. Execute the actual draw callback's scheduling/submission boundary, without SDK dependencies."""
import os
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
source = (root/'drivers/warp3d/driver.c').read_text()
# The real callbacks must opt into the shared ordering tested below, and detach before free.
create = source[source.index('static uint32_t W3DHW_CreateContext('):source.index('static uint32_t W3DHW_DestroyContext(')]
assert 'd->e.batch = &batches;' in create
destroy = source[source.index('static uint32_t W3DHW_DestroyContext('):source.index('static uint32_t flush(')]
assert destroy.index('enc_finish(&d->e)') < destroy.index('sys->FreeVec')
start = source.index('static uint32_t draw(')
end = source.index('{', start)+1
depth = 1
while depth:
    depth += (source[end] == '{')-(source[end] == '}')
    end += 1
body = source[start:end]
bulk = source[source.index('static inline void putVertex('):source.index('static void emit(')]
test = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "enc.h"
enum { W3D_SUCCESS=0, W3D_ILLEGALINPUT=1, W3D_NOTVISIBLE=2,
       W3D_TEXMAPPING=1, W3D_GOURAUD=2, W3D_CULLFACE=4, W3D_TEXCOORD_NORMALIZED=1,
       W3D_PRIMITIVE_TRIANGLES=1, W3D_PRIMITIVE_TRIFAN, W3D_PRIMITIVE_TRISTRIP,
       W3D_PRIMITIVE_POINTS, W3D_PRIMITIVE_LINES, W3D_PRIMITIVE_LINELOOP };
struct dctx { struct enc e; unsigned color; };
typedef struct { struct dctx* driver; unsigned state, TPFlags[2]; } W3D_Context;
typedef struct { unsigned texwidth,texheight; } W3D_Texture;
struct vx { float x,y,z,q,u,v; unsigned argb; float u1,v1,q1,fog_factor; };
static unsigned backend_v71;
struct source { void* v; void* pv; void* index; W3D_Context* c; unsigned dual,gouraud,flat; float su,sv,primitive_width; };
struct w3d_profile { unsigned calls,vertices,small,arrays,indexed,lists,fast,dual,draw_ticks,submit_ticks,nested_ticks; };
static struct { unsigned measuring; struct w3d_profile stats; } storage,*driver_base=&storage;
static uint32_t profileClock(void) { static unsigned t; return ++t; }
struct Sys { void (*Forbid)(struct Sys*); void (*Permit)(struct Sys*); };
static unsigned locked,submitted,ended,fail_begin,fail_state,fail_submit;
static void forbid(struct Sys* s) { (void)s; locked++; }
static void permit(struct Sys* s) { (void)s; assert(locked);locked--; }
static struct Sys api={forbid,permit};static struct Sys* sys=&api;
static unsigned begin(W3D_Context* c,int* mine) { (void)c;*mine=0;assert(!locked);return fail_begin; }
static void end(W3D_Context* c,int mine) { (void)c;(void)mine;assert(!locked);ended++; }
static unsigned use_state(W3D_Context* c,W3D_Texture* t,unsigned arrays) {
    (void)c;(void)t;(void)arrays;assert(locked);return fail_state;
}
static void fetch(const struct source* s,unsigned i,struct vx* v) {
    (void)s; *v=(struct vx){1,2,.5,1,0,0,i,1,2,1,.25};assert(locked);
}
static unsigned order[16], capture;
static void triangle(W3D_Context* c,const struct vx* a,const struct vx* b,const struct vx* v) {
    assert(locked);
    if(capture) {
        assert(capture<=16);
        order[capture++-1]=a->argb*100+b->argb*10+v->argb;
    }
    uint32_t* p=enc_vertices(&c->driver->e,RTG3D_TRIANGLES,3);assert(p);
    enc_vertex(p,0,0,.5f,1,0,0,0xffffffff);
    enc_vertex(p+8,64,0,.5f,1,0,0,0xffffffff);
    enc_vertex(p+16,0,64,.5f,1,0,0,0xffffffff);
}
static void expandedPrimitive(W3D_Context* c,const struct vx* a,const struct vx* b,float w) {
    (void)w;triangle(c,a,b,a);
}
static uint32_t submit(uint32_t ea,uint32_t bytes) {
    (void)ea;assert(locked && bytes);submitted++;return fail_submit;
}
static void guard(int enter) { if(enter)forbid(sys);else permit(sys); }
'''+bulk+body+r'''
int main(void) {
    struct dctx d={0};struct enc_batch batch={.guard=guard};
    void* arena=calloc(1,ENC_ARENA_BYTES);assert(arena);
    enc_init(&d.e,arena,0x10000,submit);d.e.target_ok=1;d.e.batch=&batch;
    W3D_Context c={.driver=&d};struct source s={0};
    for(unsigned frame=0;frame<200;frame++) {
        unsigned before=submitted;
        for(unsigned i=0;i<400;i++) assert(!draw(&c,0,W3D_PRIMITIVE_TRIANGLES,3,&s));
        assert(submitted==before && batch.pending==&d.e);
        assert(!enc_finish(&d.e));assert(submitted==before+1 && !batch.pending);
    }
    puts("PASS actual Draw callback: 200 x 400 draws = 200 submissions, one per explicit frame flush");
    unsigned before=submitted;
    for(unsigned i=0;i<2500;i++) assert(!draw(&c,0,W3D_PRIMITIVE_TRIANGLES,3,&s));
    assert(submitted==before+2);assert(!enc_finish(&d.e));assert(submitted==before+3);
    puts("PASS actual Draw callback: 2500 draws = 3 submissions (1024 + 1024 + 452 triangles), no per-draw submit");
    fail_state=9;assert(draw(&c,0,W3D_PRIMITIVE_TRIANGLES,3,&s)==9);fail_state=0;
    d.e.target_ok=0;assert(draw(&c,0,W3D_PRIMITIVE_TRIANGLES,3,&s)==W3D_NOTVISIBLE);d.e.target_ok=1;
    assert(!draw(&c,0,W3D_PRIMITIVE_TRIANGLES,3,&s));
    fail_submit=RTG3D_UNSUPPORTED;assert(enc_finish(&d.e)==RTG3D_UNSUPPORTED);fail_submit=0;
    fail_begin=7;assert(draw(&c,0,W3D_PRIMITIVE_TRIANGLES,3,&s)==7);
    assert(!locked && !batch.pending && !d.e.words);
    assert(ended==82503);
    fail_begin=0; backend_v71=1; storage.measuring=1;
    for(unsigned dual=0;dual<2;dual++) {
        d.e.state[0]=dual?RTG3D_TEXTURE1:0;
        unsigned stride=dual?11:8, cap=ENC_VERTICES*8/stride/3*3;
        before=submitted;
        assert(!draw(&c,0,W3D_PRIMITIVE_TRIANGLES,cap-3,&s));
        assert(d.e.vertices==cap-3 && d.e.open_count==cap-3);
        assert(enc_be(d.e.vtx[(cap-4)*stride+6])==cap-4);
        assert(!draw(&c,0,W3D_PRIMITIVE_TRIANGLES,cap+11,&s));
        assert(submitted==before+2 && d.e.vertices==6 && d.e.open_count==6);
        assert(enc_be(d.e.vtx[6])==cap+3 && enc_be(d.e.vtx[5*stride+6])==cap+8);
        assert(enc_be(d.e.vtx[7])==0x3e800000);
        if(dual)assert(enc_be(d.e.vtx[9])==0x40000000);
        assert(!enc_finish(&d.e));
    }
    assert(storage.stats.calls==4 && storage.stats.fast==4 && storage.stats.dual==2);
    assert(storage.stats.draw_ticks==4 && !storage.stats.nested_ticks);
    storage.measuring=0;
    const unsigned indices[2][12]={{0,1,2,0,2,3,0,3,4,0,4,5},{0,1,2,2,1,3,2,3,4,4,3,5}};
    for(unsigned dual=0;dual<2;dual++) {
        d.e.state[0]=dual?RTG3D_TEXTURE1:0;
        unsigned stride=dual?11:8;
        for(unsigned strip=0;strip<2;strip++) {
            assert(!draw(&c,0,strip?W3D_PRIMITIVE_TRISTRIP:W3D_PRIMITIVE_TRIFAN,6,&s));
            assert(d.e.vertices==12 && !locked);
            for(unsigned i=0;i<12;i++){
                assert(enc_be(d.e.vtx[i*stride+6])==indices[strip][i]);
                assert(enc_be(d.e.vtx[i*stride+7])==0x3e800000);
                if(dual)assert(enc_be(d.e.vtx[i*stride+9])==0x40000000);
            }
            assert(!enc_finish(&d.e));
        }
    }
    puts("PASS contiguous fans/strips: vertex order with fog and single/dual texture");
    d.e.state[0]=0; c.state=W3D_CULLFACE;
    capture=1;assert(!draw(&c,0,W3D_PRIMITIVE_TRIFAN,6,&s));
    assert(capture==5 && order[0]==12 && order[1]==23 && order[2]==34 && order[3]==45);
    capture=1;assert(!draw(&c,0,W3D_PRIMITIVE_TRISTRIP,6,&s));
    assert(capture==5 && order[0]==12 && order[1]==213 && order[2]==234 && order[3]==435);
    c.state=W3D_CULLFACE;capture=1;assert(!draw(&c,0,W3D_PRIMITIVE_TRIANGLES,7,&s));
    assert(capture==3 && order[0]==12 && order[1]==345);
    capture=0;c.state=0;backend_v71=0;assert(!enc_finish(&d.e));
    puts("PASS rotating vertex storage: fan anchor, strip winding, cull path and incomplete tail");
    puts("PASS single/dual triangle lists: partial arena, two splits, tails, ordering, fog and UV1");
    fail_begin=0;struct dctx d2={0};W3D_Context c2={.driver=&d2};
    void* arena2=calloc(1,ENC_ARENA_BYTES);assert(arena2);
    enc_init(&d2.e,arena2,0x40000,submit);d2.e.target_ok=1;d2.e.batch=&batch;
    before=submitted;
    assert(!draw(&c,0,W3D_PRIMITIVE_TRIANGLES,3,&s));
    assert(!draw(&c2,0,W3D_PRIMITIVE_TRIANGLES,3,&s));
    assert(submitted==before+1 && !d.e.words && batch.pending==&d2.e);
    unsigned commands=0;
    for(unsigned at=0;at<d2.e.words;at+=enc_be(d2.e.cmd[at+1])) commands++;
    fail_submit=RTG3D_UNSUPPORTED;
    assert(enc_tex_release(&d.e,1)==RTG3D_UNSUPPORTED);
    assert(submitted==before+1+commands && !d2.e.words && !batch.pending && !locked);
    fail_submit=0;
    assert(enc_finish(&d2.e)==RTG3D_UNSUPPORTED); // deferred error belongs to its original context
    assert(!batch.pending);
    batch.skip_empty=1;
    assert(!enc_finish(&d.e));before=submitted;
    assert(!enc_finish(&d.e) && !enc_finish(&d2.e) && submitted==before);
    assert(!draw(&c2,0,W3D_PRIMITIVE_TRIANGLES,3,&s));
    assert(!enc_finish(&d.e) && submitted==before+2);
    assert(!enc_finish(&d2.e) && submitted==before+2);
    assert(!draw(&c,0,W3D_PRIMITIVE_TRIANGLES,3,&s));assert(!enc_flush(&d.e));
    fail_submit=RTG3D_UNSUPPORTED;
    assert(enc_finish(&d.e)==RTG3D_UNSUPPORTED && !batch.finished);
    fail_submit=0;before=submitted;
    assert(!enc_finish(&d2.e) && submitted==before+1);
    puts("PASS redundant fences: empty, handoff, deferred work, failed fence and retry");
    free(arena2);free(arena);
    puts("PASS pending arena handoff: context switch submits once; failed old submit prevents mutation; detach before free");
    puts("PASS actual Draw callback: balanced scheduling, flush error reported and pending arena detached");
}
'''
with tempfile.TemporaryDirectory(prefix='v3d-driver-residency-') as tmp:
    p = pathlib.Path(tmp)
    (p/'test.c').write_text(test)
    subprocess.run([os.environ.get('CC','cc'), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I'+str(root/'firmware/include'), '-I'+str(root/'drivers/warp3d'),
                    str(p/'test.c'), str(root/'drivers/warp3d/enc.c'), '-o', str(p/'test')], check=True)
    subprocess.run([str(p/'test')], check=True)
