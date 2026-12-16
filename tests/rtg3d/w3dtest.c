/* SPDX-License-Identifier: MPL-2.0 */
/*
w3dtest: OS4 Warp3D driver acceptance test through the public IWarp3D,
Picasso96, graphics and intuition APIs, without a C runtime.
Draw into an offscreen 640x480 video bitmap, then copy each scene into a
Workbench window. W3D_CC_BITMAP requires a video-memory bitmap that is not
directly visible (public autodoc); MiniGL uses the same windowed approach.
w3dtest: read pixels and report PASS/FAIL, exit zero when all tests pass.
w3dtest -bench N: render N frames of 400 textured, depth-tested triangles.
w3dtest -upload: time 8192 allocate/upload/free cycles of a 64 KiB texture.
w3dtest -geometry: constant workload, vary only Warp3D draw size.
w3dtest -verifybatch: inspect 1536 coloured triangles across capacity splits.
w3dtest -fhd: 1920x1080 RGB16PC render target, 640x480 preview only.
w3dtest -packed: 1024 triangles per frame, spread over the render target.
w3dtest -fhd -holes: blend disjoint triangles onto alternating P96 backgrounds.
w3dtest -fhd -keepz: check persistent depth across colour-only jobs and time sparse draws.
w3dtest -fhd -packed -offset N: reserve N rows before allocating the FHD16 target.
w3dtest -leak: 300 uploads and live-texture reload, deliberately without cleanup.
w3dtest -ram: preload the Pi 5 test driver from RAM: and require its V3D 7.1 context.
*/
#include <dos/dos.h>
#include <exec/execbase.h>
#include <intuition/intuition.h>
#include <graphics/rastport.h>
#include <libraries/Picasso96.h>
#include <interfaces/exec.h>
#include <interfaces/dos.h>
#include <interfaces/intuition.h>
#include <interfaces/graphics.h>
#include <interfaces/Picasso96API.h>
#include <interfaces/warp3d.h>
#include <stdint.h>

#define W 640
#define H 480

static struct ExecIFace *e;
static struct DOSIFace *d;
static struct IntuitionIFace *in;
static struct GraphicsIFace *gfx;
static struct P96IFace *p96;
static struct Warp3DIFace *w3d;

/* The compiler of this project is a plain PowerPC gcc: it has no linear varargs, so the "..." entries of the system
   (Printf, ...Tags) get their arguments in registers and read rubbish. Arrays are passed instead. */
#include <stdarg.h>
static void pf(const char *f, ...)
{
    uint32_t a[10]; va_list ap; va_start(ap, f);
    for (int i = 0; i < 10; i++) a[i] = va_arg(ap, uint32_t);   /* reads past the last argument, harmless */
    va_end(ap);
    d->VPrintf(d, f, a);
}
#define TAGS(...) ((struct TagItem *)(uint32_t[]){ __VA_ARGS__ })
static struct Window *win;
static struct BitMap *bm;
static struct RastPort rp;
static W3D_Context *ctx;
static int failed;
static unsigned target_width = W, target_height = H;

void *memcpy(void *a, const void *b, __SIZE_TYPE__ n)
{
    for (__SIZE_TYPE__ i = 0; i < n; i++) ((uint8_t *)a)[i] = ((const uint8_t *)b)[i];
    return a;
}
void *memset(void *a, int v, __SIZE_TYPE__ n)
{
    for (__SIZE_TYPE__ i = 0; i < n; i++) ((uint8_t *)a)[i] = v;
    return a;
}

static void *iface(const char *name, int version)
{
    struct Library *lib = e->OpenLibrary(e, name, version);
    void *i = lib ? e->GetInterface(e, lib, "main", 1, 0) : 0;
    if (!i) pf("w3dtest: no %s\n", name);
    return i;
}

static void vertex(W3D_Vertex *v, float x, float y, float z, float u, float t, uint32_t argb)
{
    v->x = x; v->y = y; v->z = z; v->w = 1; v->u = u; v->v = t; v->tex3d = 0;
    v->color.a = (argb >> 24) / 255.0f; v->color.r = (argb >> 16 & 255) / 255.0f;
    v->color.g = (argb >> 8 & 255) / 255.0f; v->color.b = (argb & 255) / 255.0f;
    v->spec.r = v->spec.g = v->spec.b = 0; v->l = 0;
}

static void say(const char *what, uint32_t rc)
{
    if (rc != W3D_SUCCESS) { pf("  %s: error %ld\n", what, (long)(int32_t)rc); failed = 1; }
}
#define TRY(call) say(#call, w3d->call)

/* A frame starts locked and cleared; it ends unlocked (which flushes the driver) and shown in the window */
static void begin(uint32_t colour)
{
    W3D_Double one = 1.0;
    TRY(W3D_LockHardware(w3d, ctx));
    TRY(W3D_ClearDrawRegion(w3d, ctx, colour));
    TRY(W3D_ClearZBuffer(w3d, ctx, &one));
}
static void finish(void)
{
    w3d->W3D_UnLockHardware(w3d, ctx);
    w3d->W3D_FlushFrame(w3d, ctx);
    gfx->BltBitMapRastPort(gfx, bm, 0, 0, win->RPort, win->BorderLeft, win->BorderTop, W, H, 0xc0);
}

/* One pixel of the bitmap as 0x00RRGGBB; on a 16-bit screen 5 or 6 bits per channel are left: tolerance */
static void expect(const char *name, int x, int y, uint32_t want, int tolerance)
{
    uint32_t got = p96->p96ReadPixel(p96, &rp, x, y) & 0xffffff;
    int ok = 1;
    for (int shift = 0; shift < 24; shift += 8) {
        int diff = (int)(got >> shift & 255) - (int)(want >> shift & 255);
        if (diff > tolerance || diff < -tolerance) ok = 0;
    }
    pf("%s %s: pixel %ld,%ld expected %06lx actual %06lx\n", ok ? "PASS" : "FAIL", name, (long)x, (long)y, (long)want, (long)got);
    if (!ok) failed = 1;
}

static void triangle(W3D_Texture *tex, W3D_Triangle *t)
{
    t->tex = tex; t->st_pattern = 0;
    TRY(W3D_DrawTriangle(w3d, ctx, t));
}

static void scenes(int tol)
{
    static uint32_t image_a[2] = { 0xffff0000, 0xff00ff00 }, image_b[2] = { 0xff0000ff, 0xffffff00 };
    static W3D_Vertex array[3];
    static W3D_Vertex quad[4];
    static W3D_Triangle t, near, far;
    uint32 err = 0;
    W3D_Texture *tex = w3d->W3D_AllocTexObj(w3d, ctx, &err, TAGS(W3D_ATO_IMAGE, (uint32_t)image_a, W3D_ATO_FORMAT, W3D_A8R8G8B8,
                                                 W3D_ATO_WIDTH, 2, W3D_ATO_HEIGHT, 1, TAG_DONE));
    if (!tex) { pf("FAIL texture: W3D_AllocTexObj error %ld\n", (long)(int32_t)err); failed = 1; return; }
    TRY(W3D_SetFilter(w3d, ctx, tex, W3D_NEAREST, W3D_NEAREST));
    TRY(W3D_SetWrapMode(w3d, ctx, tex, W3D_CLAMP, W3D_CLAMP, 0));
    TRY(W3D_SetTexEnv(w3d, ctx, tex, W3D_REPLACE, 0));
    TRY(W3D_SetState(w3d, ctx, W3D_GOURAUD, W3D_ENABLE));

    /* The acceptance scene of docs/ARCHITECTURE.md: texture 2x1, u and v in texels */
    vertex(&t.v1, 64, 48, .5f, 0, 0, 0xffffffff); vertex(&t.v2, 576, 48, .5f, 2, 0, 0xffffffff); vertex(&t.v3, 64, 432, .5f, 0, 1, 0xffffffff);
    TRY(W3D_SetState(w3d, ctx, W3D_TEXMAPPING, W3D_ENABLE));
    begin(0xff000000); triangle(tex, &t); finish();
    expect("texture A left", 100, 100, 0xff0000, tol); expect("texture A right", 400, 60, 0x00ff00, tol);
    expect("texture A outside", 600, 460, 0x000000, tol);
    TRY(W3D_UpdateTexImage(w3d, ctx, tex, image_b, 0, 0));
    begin(0xff000000); triangle(tex, &t); finish();
    expect("texture B left", 100, 100, 0x0000ff, tol); expect("texture B right", 400, 60, 0xffff00, tol);
    TRY(W3D_SetState(w3d, ctx, W3D_TEXMAPPING, W3D_DISABLE));

    /* Gouraud, through the vertex arrays: colour at the centre of pixel x,y is the barycentric mix */
    vertex(&array[0], 64, 48, .5f, 0, 0, 0xffff0000); vertex(&array[1], 576, 48, .5f, 0, 0, 0xff00ff00); vertex(&array[2], 64, 432, .5f, 0, 0, 0xff0000ff);
    TRY(W3D_VertexPointer(w3d, ctx, array, sizeof(W3D_Vertex), W3D_VERTEX_F_F_D, 0));
    TRY(W3D_ColorPointer(w3d, ctx, &array[0].color, sizeof(W3D_Vertex), W3D_COLOR_FLOAT, W3D_CMODE_RGBA, 0));
    begin(0xff000000); TRY(W3D_DrawArray(w3d, ctx, W3D_PRIMITIVE_TRIANGLES, 0, 3)); finish();
    static const int at[3][2] = { { 80, 60 }, { 500, 60 }, { 80, 380 } };
    for (int i = 0; i < 3; i++) {
        float g = (at[i][0] + .5f - 64) / 512, b = (at[i][1] + .5f - 48) / 384, r = 1 - g - b;
        expect("gouraud", at[i][0], at[i][1], (uint32_t)(r * 255 + .5f) << 16 | (uint32_t)(g * 255 + .5f) << 8 | (uint32_t)(b * 255 + .5f), tol + 2);
    }

    /* Depth: the near red triangle wins over the far blue one in both orders */
    vertex(&near.v1, 100, 100, .25f, 0, 0, 0xffff0000); vertex(&near.v2, 400, 100, .25f, 0, 0, 0xffff0000); vertex(&near.v3, 100, 400, .25f, 0, 0, 0xffff0000);
    vertex(&far.v1, 150, 120, .75f, 0, 0, 0xff0000ff); vertex(&far.v2, 600, 120, .75f, 0, 0, 0xff0000ff); vertex(&far.v3, 150, 450, .75f, 0, 0, 0xff0000ff);
    TRY(W3D_SetZCompareMode(w3d, ctx, W3D_Z_LESS));
    TRY(W3D_SetState(w3d, ctx, W3D_ZBUFFER, W3D_ENABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_ZBUFFERUPDATE, W3D_ENABLE));
    begin(0xff000000); triangle(0, &near); triangle(0, &far); finish();
    expect("depth near first, overlap", 200, 150, 0xff0000, tol); expect("depth near first, far only", 450, 150, 0x0000ff, tol);
    begin(0xff000000); triangle(0, &far); triangle(0, &near); finish();
    expect("depth far first, overlap", 200, 150, 0xff0000, tol); expect("depth far first, far only", 450, 150, 0x0000ff, tol);
    TRY(W3D_SetState(w3d, ctx, W3D_ZBUFFER, W3D_DISABLE));

    /* Half transparent red quad (a fan) over blue */
    static W3D_Triangles fan = { 4, quad, 0, 0 };
    vertex(&quad[0], 100, 100, .5f, 0, 0, 0x80ff0000); vertex(&quad[1], 500, 100, .5f, 0, 0, 0x80ff0000);
    vertex(&quad[2], 500, 380, .5f, 0, 0, 0x80ff0000); vertex(&quad[3], 100, 380, .5f, 0, 0, 0x80ff0000);
    TRY(W3D_SetBlendMode(w3d, ctx, W3D_SRC_ALPHA, W3D_ONE_MINUS_SRC_ALPHA));
    TRY(W3D_SetState(w3d, ctx, W3D_BLENDING, W3D_ENABLE));
    begin(0xff0000ff); TRY(W3D_DrawTriFan(w3d, ctx, &fan)); finish();
    expect("blend inside", 300, 240, 0x80007f, tol + 2); expect("blend outside", 50, 50, 0x0000ff, tol);
    TRY(W3D_SetState(w3d, ctx, W3D_BLENDING, W3D_DISABLE));
    w3d->W3D_FreeTexObj(w3d, ctx, tex);
}

/* All eight public W3D compare modes, not the differently ordered wire enums. */
static int alphaPass(unsigned mode, unsigned a, unsigned ref)
{
    switch (mode) {
        case 1: return 0;
        case 2: return a < ref;
        case 3: return a >= ref;
        case 4: return a <= ref;
        case 5: return a > ref;
        case 6: return a != ref;
        case 7: return a == ref;
        default: return 1;
    }
}
static void solidTriangle(W3D_Triangle *t, float x, float z, uint32_t color)
{
    vertex(&t->v1, x, 100, z, .5f, .5f, color);
    vertex(&t->v2, x+140, 100, z, .5f, .5f, color);
    vertex(&t->v3, x, 300, z, .5f, .5f, color);
}
static uint32_t environmentColor(unsigned env)
{
    const unsigned c[3]={128,64,32}, t[3]={64,128,192}, ecolor[3]={32,192,64};
    uint32_t result=0;
    for (unsigned i=0;i<3;i++) {
        unsigned v=env==W3D_REPLACE?t[i]:env==W3D_MODULATE?(c[i]*t[i]+127)/255:
                   env==W3D_DECAL?(c[i]*127+t[i]*128+127)/255:
                   (c[i]*(255-t[i])+ecolor[i]*t[i]+127)/255;
        result=(result<<8)|v;
    }
    return result;
}
static void alphaEnvironmentScenes(int tol)
{
    W3D_Triangle t;
    const unsigned alpha[3]={64,128,192};
    W3D_Float ref=128.0f/255;
    TRY(W3D_SetState(w3d, ctx, W3D_TEXMAPPING, W3D_DISABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_BLENDING, W3D_DISABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_GOURAUD, W3D_ENABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_ZBUFFER, W3D_ENABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_ZBUFFERUPDATE, W3D_ENABLE));
    TRY(W3D_SetZCompareMode(w3d, ctx, W3D_Z_LESS));
    for (unsigned mode=1;mode<=8;mode++) {
        begin(0xff000000);
        TRY(W3D_SetAlphaMode(w3d, ctx, mode, &ref));
        TRY(W3D_SetState(w3d, ctx, W3D_ALPHATEST, W3D_ENABLE));
        for (unsigned i=0;i<3;i++) {
            solidTriangle(&t,50+i*180,.25f,(alpha[i]<<24)|0x00ff0000);triangle(0,&t);
        }
        if (mode&1) w3d->W3D_FlushFrame(w3d,ctx); // Test depth preservation across a real visibility fence too.
        TRY(W3D_SetState(w3d, ctx, W3D_ALPHATEST, W3D_DISABLE));
        for (unsigned i=0;i<3;i++) { solidTriangle(&t,50+i*180,.75f,0xff0000ff);triangle(0,&t); }
        finish();
        pf("alpha mode %ld, ref=128 (red=accepted, blue=discarded with Z untouched)\n",(long)mode);
        for (unsigned i=0;i<3;i++) {
            expect("alpha and depth",60+i*180,110,alphaPass(mode,alpha[i],128)?0xff0000:0x0000ff,tol);
        }
    }
    static uint32_t image[1]={0x804080c0};
    uint32 err=0;
    W3D_Texture *tex=w3d->W3D_AllocTexObj(w3d,ctx,&err,TAGS(W3D_ATO_IMAGE,(uint32_t)image,
        W3D_ATO_FORMAT,W3D_A8R8G8B8,W3D_ATO_WIDTH,1,W3D_ATO_HEIGHT,1,TAG_DONE));
    if (!tex) { pf("FAIL alpha/env texture %ld\n",(long)err);failed=1;return; }
    TRY(W3D_SetFilter(w3d,ctx,tex,W3D_NEAREST,W3D_NEAREST));
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_ENABLE));
    W3D_Color envcolor={.r=32.0f/255,.g=192.0f/255,.b=64.0f/255,.a=1};
    const unsigned envs[4]={W3D_REPLACE,W3D_MODULATE,W3D_DECAL,W3D_BLEND};
    for (unsigned i=0;i<4;i++) {
        TRY(W3D_SetTexEnv(w3d,ctx,tex,envs[i],&envcolor));
        for (unsigned atest=0;atest<2;atest++) {
            ref=(envs[i]==W3D_MODULATE||envs[i]==W3D_BLEND)?64.0f/255:128.0f/255;
            TRY(W3D_SetAlphaMode(w3d,ctx,7,&ref)); // Public W3D mode 7 = EQUAL.
            TRY(W3D_SetState(w3d,ctx,W3D_ALPHATEST,atest?W3D_ENABLE:W3D_DISABLE));
            begin(0xff000000);solidTriangle(&t,100,.25f,0x80804020);triangle(tex,&t);finish();
            pf("environment %ld, alpha test %ld\n",(long)envs[i],(long)atest);
            expect(atest?"environment alpha":"environment RGB",110,110,environmentColor(envs[i]),tol+2);
        }
    }
    TRY(W3D_SetState(w3d,ctx,W3D_ALPHATEST,W3D_DISABLE));
    w3d->W3D_FreeTexObj(w3d,ctx,tex);
    // Unlock/FlushFrame must make clear-only colour visible, even without any later draw.
    begin(0xff204060);finish();expect("clear-only visibility",320,240,0x204060,tol);
}

static void mipTriangle(W3D_Texture *tex, float span)
{
    W3D_Triangle t;
    vertex(&t.v1,100,100,.5f,0,0,0xffffffff);
    vertex(&t.v2,164,100,.5f,span,0,0xffffffff);
    vertex(&t.v3,100,164,.5f,0,span,0xffffffff);
    begin(0xff000000);triangle(tex,&t);finish();
}
static void mipScenes(int tol)
{
    uint32_t *storage=e->AllocVecTagList(e,64*64*8,TAGS(TAG_DONE));
    if (!storage) { failed=1;return; }
    void *levels[7]={0};unsigned offset=4096;
    const uint32_t colors[7]={0xffff0000,0xff00ff00,0xff0000ff,0xffffff00,0xffff00ff,0xff00ffff,0xffffffff};
    for (unsigned l=0;l<=6;l++) {
        unsigned n=(64>>l)*(64>>l);uint32_t *image=l?(uint32_t*)levels[l-1]:storage;
        if (l) { image=storage+offset;levels[l-1]=image;offset+=n; }
        for (unsigned i=0;i<n;i++) image[i]=colors[l];
    }
    uint32 err=0;
    W3D_Texture *tex=w3d->W3D_AllocTexObj(w3d,ctx,&err,TAGS(W3D_ATO_IMAGE,(uint32_t)storage,
        W3D_ATO_FORMAT,W3D_A8R8G8B8,W3D_ATO_WIDTH,64,W3D_ATO_HEIGHT,64,
        W3D_ATO_MIPMAP,0,W3D_ATO_MIPMAPPTRS,(uint32_t)levels,TAG_DONE));
    if (!tex) { pf("FAIL mip allocation %ld\n",(long)err);failed=1;e->FreeVec(e,storage);return; }
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_ALPHATEST,W3D_DISABLE));
    TRY(W3D_SetTexEnv(w3d,ctx,tex,W3D_REPLACE,0));
    for (unsigned f=1;f<=6;f++) {
        TRY(W3D_SetFilter(w3d,ctx,tex,f,W3D_NEAREST));mipTriangle(tex,256);
        expect("mip filter LOD2",110,110,f<=2?0xff0000:0x0000ff,tol);
    }
    TRY(W3D_SetFilter(w3d,ctx,tex,W3D_LINEAR_MIP_LINEAR,W3D_LINEAR));mipTriangle(tex,362.03867f);
    expect("mip trilinear LOD2.5",110,110,0x808080,tol+3);
    for (unsigned i=0;i<256;i++) ((uint32_t*)levels[1])[i]=0xff00ffff;
    TRY(W3D_UpdateTexImage(w3d,ctx,tex,levels[1],2,0));mipTriangle(tex,256);
    expect("mip updated level2",110,110,0x00ffff,tol);
    w3d->W3D_FreeTexObj(w3d,ctx,tex);
    for (unsigned i=0;i<4096;i++) storage[i]=0xff4080c0;
    void *none[1]={0};
    tex=w3d->W3D_AllocTexObj(w3d,ctx,&err,TAGS(W3D_ATO_IMAGE,(uint32_t)storage,
        W3D_ATO_FORMAT,W3D_A8R8G8B8,W3D_ATO_WIDTH,64,W3D_ATO_HEIGHT,64,
        W3D_ATO_MIPMAP,63,W3D_ATO_MIPMAPPTRS,(uint32_t)none,TAG_DONE));
    if (!tex) { pf("FAIL auto mip allocation %ld\n",(long)err);failed=1; }
    else {
        TRY(W3D_SetTexEnv(w3d,ctx,tex,W3D_REPLACE,0));
        TRY(W3D_SetFilter(w3d,ctx,tex,W3D_LINEAR_MIP_LINEAR,W3D_LINEAR));mipTriangle(tex,256);
        expect("mip automatic generation",110,110,0x4080c0,tol);
        w3d->W3D_FreeTexObj(w3d,ctx,tex);
    }
    e->FreeVec(e,storage);
}

static void fogScenes(int tol)
{
    const uint32_t expected[3][3]={{0xff0000,0x800080,0x4000bf},{0xc70038,0x9b0064,0x5e00a1},{0xf0000f,0xc70038,0x5e00a1}};
    W3D_Fog fog={.fog_start=1,.fog_end=0,.fog_density=.25f,.fog_color={.r=0,.g=0,.b=1}};
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_PERSPECTIVE,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_FOGGING,W3D_ENABLE));
    for (unsigned mode=1;mode<=3;mode++) {
        TRY(W3D_SetFogParams(w3d,ctx,&fog,mode));begin(0xff000000);
        for (unsigned i=0;i<3;i++) {
            W3D_Triangle t;solidTriangle(&t,50+i*180,.5f,0xffff0000);
            t.v1.w=t.v2.w=t.v3.w=i==0?1:i==1?.5f:.25f;triangle(0,&t);
        }
        finish();
        for (unsigned i=0;i<3;i++) expect("fog W, not screen Z",60+i*180,110,expected[mode-1][i],tol+1);
    }
    TRY(W3D_SetState(w3d,ctx,W3D_FOGGING,W3D_DISABLE));
}

/* Direct factor is distinct from Q; test both pointer types and InterleavedArray's factor bit. */
static void fogFactorScenes(int tol)
{
    W3D_Fog fog={.fog_start=1,.fog_end=0,.fog_density=.25f,.fog_color={.r=0,.g=0,.b=1}};
    struct { float x,y,z,f,r,g,b,a,u,v,q; } a[3];
    double factors[3];
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_MULTITEXTURE,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_ZBUFFER,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_BLENDING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_FOGGING,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_FOG_COORD,W3D_ENABLE));
    for (unsigned path=0;path<3;path++) {
        TRY(W3D_SetFogParams(w3d,ctx,&fog,path==2?W3D_FOG_LINEAR:W3D_FOG_INTERPOLATED));
        for (unsigned sample=0;sample<4;sample++) {
            for (unsigned i=0;i<3;i++) {
                a[i].x=100+(i==1?140:0);a[i].y=100+(i==2?200:0);a[i].z=.5f;
                a[i].f=sample<3?sample*.5f:i*.5f;factors[i]=a[i].f;
                a[i].r=a[i].a=1;a[i].g=a[i].b=a[i].u=a[i].v=0;a[i].q=i==1?.25f:1;
            }
            if (path==2) {
                TRY(W3D_InterleavedArray(w3d,ctx,a,sizeof(a[0]),W3D_VFORMAT_FOG_FACTOR|W3D_VFORMAT_COLOR|W3D_VFORMAT_TCOORD_0,W3D_TEXCOORD_NORMALIZED));
            } else {
                TRY(W3D_VertexPointer(w3d,ctx,a,sizeof(a[0]),W3D_VERTEX_F_F_F,0));
                TRY(W3D_ColorPointer(w3d,ctx,&a[0].r,sizeof(a[0]),W3D_COLOR_FLOAT,W3D_CMODE_RGBA,0));
                TRY(W3D_TexCoordPointer(w3d,ctx,&a[0].u,sizeof(a[0]),0,4,8,W3D_TEXCOORD_NORMALIZED));
                TRY(W3D_FogCoordPointer(w3d,ctx,path?(void*)factors:(void*)&a[0].f,path?sizeof(double):sizeof(a[0]),path?W3D_FOGCOORD_DOUBLE:W3D_FOGCOORD_FLOAT,0));
            }
            begin(0xff000000);TRY(W3D_DrawArray(w3d,ctx,W3D_PRIMITIVE_TRIANGLES,0,3));finish();
            float f=sample<3?sample*.5f:10.5f/140*.5f+10.5f/200;
            unsigned red=(unsigned)(f*255+.5f);
            expect("fog-factor float/double/interleaved",110,110,(red<<16)|(255-red),tol+1);
        }
    }
    TRY(W3D_SetState(w3d,ctx,W3D_FOGGING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_FOG_COORD,W3D_DISABLE));
    TRY(W3D_FogCoordPointer(w3d,ctx,0,0,W3D_FOGCOORD_FLOAT,0));
}

static void primitiveScenes(int tol)
{
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_FOGGING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_CULLFACE,W3D_ENABLE)); // Must not cull expanded point/line quads.
    W3D_Point point={0};vertex(&point.v1,50,50,.5,0,0,0xffff0000);
    for (unsigned size=1;size<=8;size+=7) {
        point.pointsize=size;begin(0xff000000);TRY(W3D_DrawPoint(w3d,ctx,&point));finish();
        expect("point inside",50,50,0xff0000,tol);expect("point outside",56,50,0,tol);
    }
    W3D_Line line={0};vertex(&line.v1,100,100,.5,0,0,0xffff0000);
    for (unsigned diag=0;diag<2;diag++) {
        vertex(&line.v2,200,diag?200:100,.5,0,0,0xffff0000);line.linewidth=diag?4:1;
        begin(0xff000000);TRY(W3D_DrawLine(w3d,ctx,&line));finish();
        expect("line inside",150,diag?150:100,0xff0000,tol);
        expect("line outside",150,diag?155:103,0,tol);
    }
    W3D_Vertex v[3];vertex(v,100,100,.5,0,0,0xffff0000);vertex(v+1,200,100,.5,0,0,0xffff0000);
    vertex(v+2,200,200,.5,0,0,0xffff0000);
    W3D_Lines lines={.vertexcount=3,.v=v,.tex=0,.linewidth=3,.st_enable=0};
    begin(0xff000000);TRY(W3D_DrawLineStrip(w3d,ctx,&lines));finish();
    expect("line strip inside",200,150,0xff0000,tol);expect("line strip outside",190,150,0,tol);
    begin(0xff000000);TRY(W3D_DrawLineLoop(w3d,ctx,&lines));finish();
    expect("line loop closing edge",150,150,0xff0000,tol);expect("line loop outside",145,150,0,tol);
    TRY(W3D_SetState(w3d,ctx,W3D_CULLFACE,W3D_DISABLE));
}

/* V5 array entry points: independent texture coordinates and all combiner operations. */
static void multiTextureScenes(int tol)
{
    static uint32_t image[2][2]={{0xff804020,0xffff0000},{0xff00ff00,0xff4080c0}};
    static float position[3][3]={{100,100,.5f},{260,100,.5f},{100,260,.5f}};
    static float uv0[3][3]={{.25f,.5f,.5f},{.25f,.5f,.5f},{.25f,.5f,.5f}};
    static float uv1[3][3]={{.75f,.5f,.25f},{.75f,.5f,.25f},{.75f,.5f,.25f}};
    W3D_Texture* tex[2]={0};uint32 err=0;
    for (unsigned unit=0;unit<2;unit++) {
        tex[unit]=w3d->W3D_AllocTexObj(w3d,ctx,&err,TAGS(W3D_ATO_IMAGE,(uint32_t)image[unit],
            W3D_ATO_FORMAT,W3D_A8R8G8B8,W3D_ATO_WIDTH,2,W3D_ATO_HEIGHT,1,TAG_DONE));
        if (!tex[unit]) { pf("FAIL two-TMU texture %ld\n",(long)err);failed=1;goto done; }
        TRY(W3D_SetFilter(w3d,ctx,tex[unit],W3D_NEAREST,W3D_NEAREST));
        TRY(W3D_BindTexture(w3d,ctx,unit,tex[unit]));
        TRY(W3D_TexCoordPointer(w3d,ctx,unit?uv1:uv0,12,unit,4,8,W3D_TEXCOORD_NORMALIZED));
    }
    TRY(W3D_VertexPointer(w3d,ctx,position,12,W3D_VERTEX_F_F_F,0));
    W3D_Color white={1,1,1,1},factor={.2f,.4f,.6f,1};
    TRY(W3D_SetCurrentColor(w3d,ctx,&white));
    TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_FOGGING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_ALPHATEST,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_BLENDING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_CULLFACE,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_PERSPECTIVE,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_MULTITEXTURE,W3D_ENABLE));
    TRY(W3D_SetTextureBlend(w3d,ctx,TAGS(W3D_BLEND_STAGE,0,W3D_ENV_MODE,W3D_MODULATE,TAG_DONE)));
    for(unsigned op=0;op<=11;op++) {
        TRY(W3D_SetTextureBlend(w3d,ctx,TAGS(W3D_BLEND_STAGE,1,
            W3D_COLOR_ARG_A,W3D_ARG_PREVIOUS,W3D_COLOR_ARG_B,W3D_ARG_TEXTURE,
            W3D_COLOR_ARG_C,W3D_ARG_FACTOR,W3D_COLOR_COMBINE,op,W3D_COLOR_SCALE,1,
            W3D_ALPHA_ARG_A,W3D_ARG_PREVIOUS,W3D_ALPHA_ARG_B,W3D_ARG_TEXTURE,
            W3D_ALPHA_COMBINE,W3D_COMBINE_MODULATE,W3D_BLEND_FACTOR,(uint32_t)&factor,TAG_DONE)));
        begin(0xff000000);TRY(W3D_DrawArray(w3d,ctx,W3D_PRIMITIVE_TRIANGLES,0,3));finish();
        unsigned wanted=0;
        for (unsigned ch=0;ch<3;ch++) {
            float a=(image[0][0]>>(16-8*ch)&255)/255.0f,b=(image[1][1]>>(16-8*ch)&255)/255.0f,c=(ch+1)*.2f;
            float v=op==1?a:op==2?b:op==3?c:op==4?a*b:op==5?a+b:op==6?a-b:
                    op==7?a+b-.5f:op==8?c*a+(1-c)*b:op==9?a*b+c:a;
            if(op>=10) { v=0;for(unsigned i=0;i<3;i++)v+=(image[0][0]>>(16-8*i)&255)/255.0f*(image[1][1]>>(16-8*i)&255)/255.0f; }
            unsigned byte=v<=0?0:v>=1?255:(unsigned)(v*255+.5f);wanted|=byte<<(16-8*ch);
        }
        pf("two-TMU combine %ld\n",(long)op);expect("two-TMU array",110,110,wanted,tol+2);
    }
    TRY(W3D_SetState(w3d,ctx,W3D_MULTITEXTURE,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_ENABLE));
done:
    for(unsigned unit=0;unit<2;unit++)if(tex[unit])w3d->W3D_FreeTexObj(w3d,ctx,tex[unit]);
}

/* MiniGL's complete 216-byte record, including unused secondary colour and TMU2. */
static void interleavedScenes(int tol)
{
    struct Mini {float xyz[3],fog,color[4],secondary[4],uv[3][3],pad[33];} a[3];
    _Static_assert(sizeof(struct Mini)==216,"MiniGL vertex stride");
    const float color[3][3]={{1,.5f,.75f},{.5f,1,.5f},{.75f,.25f,1}};
    static uint32_t image[2][2]={{0xff804020,0xffff0000},{0xff00ff00,0xff4080c0}};
    const unsigned at[3][2]={{110,110},{220,110},{110,220}};
    W3D_Texture* tex[2]={0};uint32 err=0;
    for(unsigned i=0;i<3;i++) {
        memset(&a[i],0,sizeof(a[i]));a[i].xyz[0]=100+(i==1?160:0);a[i].xyz[1]=100+(i==2?160:0);a[i].xyz[2]=.5f;
        a[i].fog=.123f;a[i].color[3]=1;
        for(unsigned k=0;k<3;k++)a[i].color[k]=color[i][k];
        for(unsigned k=0;k<4;k++)a[i].secondary[k]=1-a[i].color[k];
        for(unsigned unit=0;unit<3;unit++){a[i].uv[unit][0]=unit==1?.75f:.25f;a[i].uv[unit][1]=.5f;a[i].uv[unit][2]=i==1?.25f:1;}
    }
    for(unsigned unit=0;unit<2;unit++) {
        tex[unit]=w3d->W3D_AllocTexObj(w3d,ctx,&err,TAGS(W3D_ATO_IMAGE,(uint32_t)image[unit],W3D_ATO_FORMAT,W3D_A8R8G8B8,W3D_ATO_WIDTH,2,W3D_ATO_HEIGHT,1,TAG_DONE));
        if(!tex[unit]) {pf("FAIL interleaved texture %ld\n",(long)err);failed=1;goto done;}
        TRY(W3D_SetFilter(w3d,ctx,tex[unit],W3D_NEAREST,W3D_NEAREST));
        TRY(W3D_SetTexEnv(w3d,ctx,tex[unit],W3D_MODULATE,0));
        TRY(W3D_BindTexture(w3d,ctx,unit,tex[unit]));
        TRY(W3D_SetTextureBlend(w3d,ctx,TAGS(W3D_BLEND_STAGE,unit,W3D_ENV_MODE,W3D_MODULATE,TAG_DONE)));
    }
    TRY(W3D_SetState(w3d,ctx,W3D_FOGGING,W3D_DISABLE));TRY(W3D_SetState(w3d,ctx,W3D_FOG_COORD,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_BLENDING,W3D_DISABLE));TRY(W3D_SetState(w3d,ctx,W3D_ALPHATEST,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_ZBUFFER,W3D_DISABLE));TRY(W3D_SetState(w3d,ctx,W3D_CULLFACE,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_ENABLE));TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_PERSPECTIVE,W3D_ENABLE));
    for(unsigned dual=0;dual<2;dual++) {
        uint32_t reference[3];
        TRY(W3D_SetState(w3d,ctx,W3D_MULTITEXTURE,dual?W3D_ENABLE:W3D_DISABLE));
        TRY(W3D_VertexPointer(w3d,ctx,a,sizeof(a[0]),W3D_VERTEX_F_F_F,0));
        TRY(W3D_ColorPointer(w3d,ctx,a[0].color,sizeof(a[0]),W3D_COLOR_FLOAT,W3D_CMODE_RGBA,0));
        for(unsigned unit=0;unit<2;unit++)TRY(W3D_TexCoordPointer(w3d,ctx,a[0].uv[unit],sizeof(a[0]),unit,4,8,W3D_TEXCOORD_NORMALIZED));
        begin(0xff000000);TRY(W3D_DrawArray(w3d,ctx,W3D_PRIMITIVE_TRIANGLES,0,3));finish();
        for(unsigned i=0;i<3;i++) {
            float b=(at[i][0]+.5f-100)/160,c=(at[i][1]+.5f-100)/160;unsigned wanted=0;
            for(unsigned k=0;k<3;k++) {
                float value=color[0][k]*(1-b-c)+color[1][k]*b+color[2][k]*c;
                value*=((image[0][0]>>(16-8*k))&255);
                if(dual)value*=((image[1][1]>>(16-8*k))&255)/255.f;
                wanted|=(unsigned)(value+.5f)<<(16-8*k);
            }
            expect("MiniGL separate pointers reference",at[i][0],at[i][1],wanted,tol+2);
            reference[i]=p96->p96ReadPixel(p96,&rp,at[i][0],at[i][1])&0xffffff;
        }
        TRY(W3D_InterleavedArray(w3d,ctx,a,216,0xEB,W3D_TEXCOORD_NORMALIZED));
        begin(0xff000000);TRY(W3D_DrawArray(w3d,ctx,W3D_PRIMITIVE_TRIANGLES,0,3));finish();
        for(unsigned i=0;i<3;i++)expect("MiniGL interleaved DrawArray",at[i][0],at[i][1],reference[i],tol);
        uint16_t indices[3]={2,0,1};
        begin(0xff000000);TRY(W3D_DrawElements(w3d,ctx,W3D_PRIMITIVE_TRIANGLES,W3D_INDEX_UWORD,3,indices));finish();
        for(unsigned i=0;i<3;i++)expect("MiniGL interleaved DrawElements",at[i][0],at[i][1],reference[i],tol);
    }
    TRY(W3D_SetState(w3d,ctx,W3D_MULTITEXTURE,W3D_DISABLE));
done:
    for(unsigned unit=0;unit<2;unit++)if(tex[unit])w3d->W3D_FreeTexObj(w3d,ctx,tex[unit]);
}

static void stencilResult(const char* label, unsigned got, unsigned want)
{
    pf("%s %s: stencil expected %ld actual %ld\n",got==want?"PASS":"FAIL",label,(long)want,(long)got);
    if(got!=want)failed=1;
}
static void stencilScenes(int tol)
{
    TRY(W3D_AllocStencilBuffer(w3d,ctx));
    TRY(W3D_SetState(w3d,ctx,W3D_STENCILBUFFER,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_FOGGING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_ALPHATEST,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_ZBUFFER,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_ZBUFFERUPDATE,W3D_ENABLE));
    W3D_Triangle t;solidTriangle(&t,100,.5f,0xffff0000);
    const unsigned ops[]={W3D_ST_KEEP,W3D_ST_ZERO,W3D_ST_REPLACE,W3D_ST_INCR,W3D_ST_DECR,W3D_ST_INVERT,W3D_ST_INCR_WRAP,W3D_ST_DECR_WRAP};
    const unsigned results[]={127,0,0x6a,128,126,128,128,126};
    for(unsigned op=0;op<8;op++)for(unsigned branch=0;branch<3;branch++) {
        begin(0xff000000);uint32 clear=127,got=0;
        TRY(W3D_SetWriteMask(w3d,ctx,255));TRY(W3D_ClearStencilBuffer(w3d,ctx,&clear));
        TRY(W3D_SetWriteMask(w3d,ctx,0x5a));
        TRY(W3D_SetStencilFunc(w3d,ctx,branch==0?W3D_ST_NEVER:W3D_ST_ALWAYS,0x6a,255));
        TRY(W3D_SetStencilOp(w3d,ctx,ops[op],ops[op],ops[op]));
        TRY(W3D_SetZCompareMode(w3d,ctx,branch==1?W3D_Z_NEVER:W3D_Z_ALWAYS));
        triangle(0,&t);TRY(W3D_ReadStencilPixel(w3d,ctx,110,110,&got));finish();
        pf("stencil op %ld branch %ld\n",(long)ops[op],(long)branch);
        stencilResult("sfail/zfail/zpass",got,(127&~0x5a)|(results[op]&0x5a));
    }
    const unsigned funcs[]={W3D_ST_NEVER,W3D_ST_ALWAYS,W3D_ST_LESS,W3D_ST_LEQUAL,W3D_ST_EQUAL,W3D_ST_GEQUAL,W3D_ST_GREATER,W3D_ST_NOTEQUAL};
    const unsigned pass[]={0,1,1,1,0,0,0,1};
    TRY(W3D_SetZCompareMode(w3d,ctx,W3D_Z_ALWAYS));
    TRY(W3D_SetStencilOp(w3d,ctx,W3D_ST_KEEP,W3D_ST_KEEP,W3D_ST_KEEP));
    for(unsigned i=0;i<8;i++) {
        begin(0xff000000);uint32 clear=10;
        TRY(W3D_SetWriteMask(w3d,ctx,255));TRY(W3D_ClearStencilBuffer(w3d,ctx,&clear));
        TRY(W3D_SetStencilFunc(w3d,ctx,funcs[i],9,255));triangle(0,&t);finish();
        expect("stencil compare",110,110,pass[i]?0xff0000:0,tol);
    }
    for(unsigned bits=8;bits<=32;bits*=2) {
        begin(0xff000000);uint32 clear=0;uint32 read[3]={0},span[3]={11,22,33};uint8_t mask[3]={1,0,1};
        uint8_t bytes[3]={5,6,7};uint16_t halves[3]={5,6,7};uint32_t words[3]={5,6,7};
        TRY(W3D_ClearStencilBuffer(w3d,ctx,&clear));
        TRY(W3D_FillStencilBuffer(w3d,ctx,10,10,3,1,bits,bits==8?(void*)bytes:bits==16?(void*)halves:(void*)words));
        TRY(W3D_WriteStencilSpan(w3d,ctx,10,10,3,span,mask));TRY(W3D_ReadStencilSpan(w3d,ctx,10,10,3,read));finish();
        stencilResult("fill/span/read",read[0]==11&&read[1]==6&&read[2]==33,1);
    }
    begin(0xff000000);uint32 clear=0,got=0;float alpha_ref=.5f;
    TRY(W3D_ClearStencilBuffer(w3d,ctx,&clear));TRY(W3D_SetStencilFunc(w3d,ctx,W3D_ST_ALWAYS,0x6a,255));
    TRY(W3D_SetStencilOp(w3d,ctx,W3D_ST_REPLACE,W3D_ST_REPLACE,W3D_ST_REPLACE));
    TRY(W3D_SetAlphaMode(w3d,ctx,W3D_A_NEVER,&alpha_ref));TRY(W3D_SetState(w3d,ctx,W3D_ALPHATEST,W3D_ENABLE));
    triangle(0,&t);TRY(W3D_ReadStencilPixel(w3d,ctx,110,110,&got));finish();stencilResult("alpha discard leaves stencil",got,0);
    TRY(W3D_SetState(w3d,ctx,W3D_ALPHATEST,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_STENCILBUFFER,W3D_DISABLE));
    TRY(W3D_SetZCompareMode(w3d,ctx,W3D_Z_LESS));TRY(W3D_FreeStencilBuffer(w3d,ctx));
}

static void targetEdgeScene(int tol)
{
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_BLENDING,W3D_DISABLE));
    begin(0xff204060);W3D_Triangle t;solidTriangle(&t,100,.5f,0xffff0000);triangle(0,&t);finish();
    expect("target full-clear draw",110,110,0xff0000,tol);
    expect("target final row and column",target_width-1,target_height-1,0x204060,tol);
}

static void leakTextures(void)
{
    /* intentional abandoned-context probe, never used by the normal acceptance run. */
    uint32_t* images=e->AllocVecTagList(e,2*256*256*4,TAGS(TAG_DONE));
    if (!images) { pf("FAIL leak source allocation\n");failed=1;return; }
    for(unsigned i=0;i<256*256;i++) { images[i]=0xffff0000;images[256*256+i]=0xff00ff00; }
    W3D_Texture* first=0;
    unsigned uploaded=0;
    for(unsigned i=0;i<300;i++) {
        uint32 error=0;
        W3D_Texture* t=w3d->W3D_AllocTexObj(w3d,ctx,&error,TAGS(
            W3D_ATO_IMAGE,(uint32_t)(images+(i?256*256:0)),W3D_ATO_FORMAT,W3D_A8R8G8B8,
            W3D_ATO_WIDTH,256,W3D_ATO_HEIGHT,256,TAG_DONE));
        if(!t) { pf("FAIL leak upload %ld error %ld\n",(long)i,(long)error);failed=1;break; }
        if(!i) {
            first=t;
            TRY(W3D_SetTexEnv(w3d,ctx,first,W3D_REPLACE,0));
            TRY(W3D_SetFilter(w3d,ctx,first,W3D_NEAREST,W3D_NEAREST));
        }
        uploaded++;
    }
    pf("leak: uploaded %ld/300; deliberately keeping textures, source images and context\n",(long)uploaded);
    if(uploaded==300) {
        TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_ENABLE));
        TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_ENABLE));
        begin(0xff000000);W3D_Triangle t;solidTriangle(&t,100,.5f,0xffffffff);triangle(first,&t);finish();
        expect("live texture reloaded after eviction",110,110,0xff0000,ctx->depth>16?1:8);
    }
    /* No frees here: the next invocation must recover without dereferencing any of these objects. */
}

/* No W3D clear. Blend against fresh P96 colours across two 64-bit span words. */
static void checkHoles(void)
{
    static const int xy[][2] = {{4,4}, {1011,119}, {1100,800}, {1876,1036}};
    if (target_width != 1920 || target_height != 1080) {
        pf("FAIL -holes requires -fhd\n"); failed = 1; return;
    }
    TRY(W3D_SetState(w3d, ctx, W3D_GOURAUD, W3D_ENABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_TEXMAPPING, W3D_DISABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_ZBUFFER, W3D_DISABLE));
    TRY(W3D_SetBlendMode(w3d, ctx, W3D_SRC_ALPHA, W3D_ONE_MINUS_SRC_ALPHA));
    TRY(W3D_SetState(w3d, ctx, W3D_BLENDING, W3D_ENABLE));
    for (int frame = 0; frame < 4; frame++) {
        uint32_t bg = frame & 1 ? 0x00ff00 : 0x0000ff;
        uint32_t mix = frame & 1 ? 0x807f00 : 0x80007f;
        p96->p96RectFill(p96, &rp, 0, 0, 1919, 1079, bg);
        gfx->WaitBlit(gfx);
        expect("P96 background", 10, 10, bg, 8);
        TRY(W3D_LockHardware(w3d, ctx));
        for (int i = 0; i < 4; i++) {
            int x = xy[i][0], y = xy[i][1];
            W3D_Triangle t;
            vertex(&t.v1, x, y, .5f, 0, 0, 0x80ff0000);
            vertex(&t.v2, x+40, y, .5f, 0, 0, 0x80ff0000);
            vertex(&t.v3, x, y+40, .5f, 0, 0, 0x80ff0000);
            triangle(0, &t);
        }
        finish();
        for (int i = 0; i < 4; i++) {
            int x = xy[i][0], y = xy[i][1];
            expect("blend", x+6, y+6, mix, 10);
            expect("outside triangle", x+35, y+35, bg, 8);
        }
        expect("across word boundary", 1030, 125, mix, 10);
        expect("gap", 600, 550, bg, 8);
        expect("corner", 1919, 1079, bg, 8);
    }
}

static void checkBatch(void)
{
#if PI5_DENSE_BIN_TEST
    /* Force growth of a few tile lists beyond their initial 128 bytes. */
    if(target_width!=1920 || target_height!=1080){failed=1;return;}
    enum { N = 1536, DX = 5, DY = 5, SIDE = 5, SAMPLE = 9 };
#elif PI5_WIDE_BIN_TEST
    /* -fhd only. Cover many more tile lists with the same primitive count. */
    if(target_width!=1920 || target_height!=1080){failed=1;return;}
    enum { N = 1536, DX = 39, DY = 33, SIDE = 10, SAMPLE = 10 };
#else
    enum { N = 1536, DX = 12, DY = 14, SIDE = 10, SAMPLE = 10 };
#endif
    struct point { float x,y,z,r,g,b,a; };
    struct point *v=e->AllocVecTagList(e,3*N*sizeof(*v),TAGS(TAG_DONE));
    if (!v) { pf("FAIL batch allocation\n"); failed=1; return; }
    for (unsigned i=0;i<N;i++) {
        float x=8+DX*(i%48), y=8+DY*(i/48);
        for (unsigned k=0;k<3;k++) {
            v[3*i+k]=(struct point){x+(k==1?SIDE:0),y+(k==2?SIDE:0),.5f,i%3==0,i%3==1,i%3==2,1};
        }
    }
    TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_DISABLE));
    TRY(W3D_VertexPointer(w3d,ctx,v,sizeof(*v),W3D_VERTEX_F_F_F,0));
    TRY(W3D_ColorPointer(w3d,ctx,&v->r,sizeof(*v),W3D_COLOR_FLOAT,W3D_CMODE_RGBA,0));
    begin(0xff000000);
    TRY(W3D_DrawArray(w3d,ctx,W3D_PRIMITIVE_TRIANGLES,0,N*3));
    finish();
    unsigned matched=0;
    for (unsigned i=0;i<N;i++) {
        unsigned x=SAMPLE+DX*(i%48), y=SAMPLE+DY*(i/48);
        unsigned want=0xff0000u>>(8*(i%3));
        if ((p96->p96ReadPixel(p96,&rp,x,y)&0xffffff)==want) matched++;
        else if (!failed) expect("batch",x,y,want,0);
    }
    if (matched!=N) failed=1;
    pf("batch: %lu of %lu pixels match\n",(long)matched,(long)N);
    e->FreeVec(e,v);
}

static uint32_t timebase(void)
{
    uint32_t t;
    __asm__ volatile("mftb %0":"=r"(t)::"memory");
    return t;
}

static void tilePair(float z, uint32_t color)
{
    for (int i=0; i<2; ++i) {
        int x=i ? 1876 : 111, y=i ? 1036 : 111;
        W3D_Triangle t;
        vertex(&t.v1,x,y,z,0,0,color);
        vertex(&t.v2,x+40,y,z,0,0,color);
        vertex(&t.v3,x,y+40,z,0,0,color);
        triangle(0,&t);
    }
}

static void checkDepthRetention(void)
{
    if (target_width!=1920 || target_height!=1080) {
        pf("FAIL -keepz requires -fhd\n"); failed=1; return;
    }
    TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_DISABLE));
    TRY(W3D_SetZCompareMode(w3d,ctx,W3D_Z_LESS));
    TRY(W3D_SetState(w3d,ctx,W3D_ZBUFFERUPDATE,W3D_ENABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_ZBUFFER,W3D_ENABLE));
    begin(0xff000000); tilePair(.25f,0xff00ff00); finish();
    expect("initial Z draw",129,129,0x00ff00,8);
    expect("initial edge",1880,1040,0x00ff00,8);
    for (unsigned depth=0;depth<2;depth++) {
        TRY(W3D_SetState(w3d,ctx,W3D_ZBUFFER,depth ? W3D_ENABLE : W3D_DISABLE));
        unsigned start=timebase();
        for (int frame=0;frame<64;frame++) {
            TRY(W3D_LockHardware(w3d,ctx));
            tilePair(depth ? .75f : .0625f,depth ? 0xffff0000 : 0xff0000ff);
            w3d->W3D_UnLockHardware(w3d,ctx);
        }
        pf("pair: depth %lu frames 64 tb %lu\n",(long)depth,(long)(timebase()-start));
        expect("pair interior",116,116,0x0000ff,8);
        expect("pair crossing",129,129,0x0000ff,8);
        expect("pair edge",1880,1040,0x0000ff,8);
        expect("untouched",800,600,0,8);
    }
    TRY(W3D_LockHardware(w3d,ctx));
    tilePair(.125f,0xffff0000); finish();
    expect("nearer than original",129,129,0xff0000,8);
    expect("nearer at edge",1880,1040,0xff0000,8);
}

static void geometryBench(int packed)
{
    unsigned N = packed ? 1024 : 384, FRAMES = packed ? 64 : 96;
    static float pos[3*1024][3];
    const unsigned batches[] = {N, 16, 1};
    W3D_Color white = {1,1,1,1};
    for (unsigned i = 0; i < N; i++) {
        float x = (int)(i%24)*.07f-.8f, y = (int)(i/24)*.1f-.8f;
        for (unsigned j = 0; j < 3; j++) {
            pos[3*i+j][0] = 160*(1+x+(j==1?.04f:0));
            pos[3*i+j][1] = 120*(1-y-(j==2?.04f:0));
            pos[3*i+j][2] = .5f;
            if (packed) {
                pos[3*i+j][0] = (i%32)*target_width/32 + (j==1 ? 12 : 1);
                pos[3*i+j][1] = (i/32)*target_height/32 + (j==2 ? 12 : 1);
            }
        }
    }
    TRY(W3D_SetState(w3d,ctx,W3D_GOURAUD,W3D_DISABLE));
    TRY(W3D_SetState(w3d,ctx,W3D_TEXMAPPING,W3D_DISABLE));
    TRY(W3D_SetCurrentColor(w3d,ctx,&white));
    TRY(W3D_VertexPointer(w3d,ctx,pos,12,W3D_VERTEX_F_F_F,0));
    for (unsigned k=0; k<sizeof(batches)/sizeof(*batches); k++) {
        unsigned batch=batches[k], t=0, draw_ticks=0;
        for (int f=-3; f<(int)FRAMES && !failed; f++) {
            if (!f) t=timebase();
            TRY(W3D_LockHardware(w3d,ctx));
            unsigned start=packed ? timebase() : 0;
            for (unsigned i=0; i<N && !failed; i+=batch)
                TRY(W3D_DrawArray(w3d,ctx,W3D_PRIMITIVE_TRIANGLES,3*i,3*batch));
            if (packed && f>=0) draw_ticks+=timebase()-start;
            w3d->W3D_UnLockHardware(w3d,ctx);
        }
        pf("geometry: batch %lu frames %lu calls %lu tb %lu\n", (long)batch,(long)FRAMES,
            (long)(FRAMES*N/batch),(long)(timebase()-t));
        if (packed) pf("draw loop: batch %lu tb %lu\n",(long)batch,(long)draw_ticks);
        if (failed) break;
    }
}

static void uploadBench(void)
{
    static uint32_t image[128 * 128];
    struct DateStamp t0, t1;
    uint32 err = 0;
    for (unsigned i = 0; i < 128 * 128; i++) image[i] = 0xff000000 | i;
    d->DateStamp(d, &t0);
    for (unsigned i = 0; i < 8192; i++) {
        image[0] = 0xffff0000 | i;
        W3D_Texture *tex = w3d->W3D_AllocTexObj(w3d, ctx, &err, TAGS(
            W3D_ATO_IMAGE, (uint32_t)image, W3D_ATO_FORMAT, W3D_A8R8G8B8,
            W3D_ATO_WIDTH, 128, W3D_ATO_HEIGHT, 128, TAG_DONE));
        if (!tex || !tex->resident) {
            pf("FAIL upload %ld, err %ld\n", (long)i, (long)err);
            failed = 1;
            if (tex) w3d->W3D_FreeTexObj(w3d, ctx, tex);
            return;
        }
        w3d->W3D_FreeTexObj(w3d, ctx, tex);
    }
    d->DateStamp(d, &t1);
    long ticks = (t1.ds_Days - t0.ds_Days) * 24 * 60 * 3000 + (t1.ds_Minute - t0.ds_Minute) * 3000 + (t1.ds_Tick - t0.ds_Tick);
    pf("upload: 8192 x 128x128 ARGB8 allocate/upload/free in %ld ticks\n", ticks);
}

static void bench(int frames)
{
    static uint32_t image[64 * 64];
    static W3D_Triangle t;
    struct DateStamp t0, t1;
    uint32 err = 0; uint32_t seed = 12345;
    for (int i = 0; i < 64 * 64; i++) image[i] = ((i ^ i >> 6) & 8) ? 0xffffffff : 0xff4060c0;
    W3D_Texture *tex = w3d->W3D_AllocTexObj(w3d, ctx, &err, TAGS(W3D_ATO_IMAGE, (uint32_t)image, W3D_ATO_FORMAT, W3D_A8R8G8B8,
                                                 W3D_ATO_WIDTH, 64, W3D_ATO_HEIGHT, 64, TAG_DONE));
    if (!tex) { pf("bench: W3D_AllocTexObj error %ld\n", (long)(int32_t)err); failed = 1; return; }
    TRY(W3D_SetFilter(w3d, ctx, tex, W3D_LINEAR, W3D_LINEAR));
    TRY(W3D_SetTexEnv(w3d, ctx, tex, W3D_MODULATE, 0));
    TRY(W3D_SetState(w3d, ctx, W3D_GOURAUD, W3D_ENABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_TEXMAPPING, W3D_ENABLE));
    TRY(W3D_SetZCompareMode(w3d, ctx, W3D_Z_LESS));
    TRY(W3D_SetState(w3d, ctx, W3D_ZBUFFER, W3D_ENABLE));
    TRY(W3D_SetState(w3d, ctx, W3D_ZBUFFERUPDATE, W3D_ENABLE));
    d->DateStamp(d, &t0);
    for (int f = 0; f < frames && !failed; f++) {
        begin(0xff000000);
        for (int i = 0; i < 400; i++) {
            seed = seed * 1103515245u + 12345u;
            float x = (seed >> 8) % (target_width - 60), y = (seed >> 18) % (target_height - 60), z = (seed >> 4 & 255) / 256.0f;
            vertex(&t.v1, x, y, z, 0, 0, 0xffffffff); vertex(&t.v2, x + 60, y, z, 64, 0, 0xffff8080); vertex(&t.v3, x, y + 60, z, 0, 64, 0xff80ff80);
            t.tex = tex; t.st_pattern = 0;
            if (w3d->W3D_DrawTriangle(w3d, ctx, &t) != W3D_SUCCESS) failed = 1;
        }
        finish();
    }
    d->DateStamp(d, &t1);
    long ticks = (t1.ds_Days - t0.ds_Days) * 24 * 60 * 3000 + (t1.ds_Minute - t0.ds_Minute) * 3000 + (t1.ds_Tick - t0.ds_Tick);
    if (ticks < 1) ticks = 1;
    long fps10 = (long)frames * 500 / ticks;
    pf("bench: %ld frames of 400 textured z-tested triangles in %ld ticks: %ld.%ld frames per second\n",
              (long)frames, ticks, fps10 / 10, fps10 % 10);
    w3d->W3D_FreeTexObj(w3d, ctx, tex);
}

int _start(char *args, int length, struct ExecBase *sys)
{
    static const struct { uint32_t q; const char *name; } queries[] = {
        { W3D_Q_DRAW_TRIANGLE, "DRAW_TRIANGLE" }, { W3D_Q_TEXMAPPING, "TEXMAPPING" }, { W3D_Q_MIPMAPPING, "MIPMAPPING" },
        { W3D_Q_BILINEARFILTER, "BILINEARFILTER" }, { W3D_Q_PERSPECTIVE, "PERSPECTIVE" }, { W3D_Q_GOURAUDSHADING, "GOURAUDSHADING" },
        { W3D_Q_ZBUFFER, "ZBUFFER" }, { W3D_Q_ALPHATEST, "ALPHATEST" }, { W3D_Q_BLENDING, "BLENDING" }, { W3D_Q_FOGGING, "FOGGING" },
        { W3D_Q_SCISSOR, "SCISSOR" }, { W3D_Q_STENCILBUFFER, "STENCILBUFFER" }, { W3D_Q_CULLFACE, "CULLFACE" },
        { W3D_Q_MAXTEXWIDTH, "MAXTEXWIDTH" }, { W3D_Q_MAXTEXHEIGHT, "MAXTEXHEIGHT" }, { W3D_Q_NUM_TMU, "NUM_TMU" } };
    int frames = 0, leak = 0, ram = 0, uploads = 0, geometry = 0, verify = 0;
    struct Library *driver = 0;
    struct Screen *scr = 0;
    struct BitMap *pad = 0;
    unsigned reserve = 0;
    uint32 err = 0;
    e = (struct ExecIFace *)sys->MainInterface;
    struct Library *dos = e->OpenLibrary(e, "dos.library", 50);
    d = dos ? (struct DOSIFace *)e->GetInterface(e, dos, "main", 1, 0) : 0;
    if (!d) return 20;
    int packed = 0, holes = 0, keepz = 0;
    for (int i=0; i+7<length; i++) {
        if (args[i]!='-' || args[i+1]!='o' || args[i+2]!='f' || args[i+3]!='f' ||
            args[i+4]!='s' || args[i+5]!='e' || args[i+6]!='t') continue;
        i+=7;
        while (i<length && args[i]==' ') ++i;
        while (i<length && args[i]>='0' && args[i]<='9') {
            reserve=10*reserve+args[i++]-'0';
            if (reserve>1080) return 20;
        }
        break;
    }
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'k') keepz = 1;
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'h') holes = 1;
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'a') target_height = 512;
    for (int i = 0; i + 3 < length; i++)
        if (args[i]=='-' && args[i+1]=='f' && args[i+2]=='h' && args[i+3]=='d') {
            target_width=1920; target_height=1080;
        }
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'p') packed = geometry = 1;
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'l') leak = 1;
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'r') ram = 1;
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'u') uploads = 1;
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'g') geometry = 1;
    for (int i = 0; i + 1 < length; i++) if (args[i] == '-' && args[i+1] == 'v') verify = 1;
    for (int i = 0; i + 1 < length; i++)
        if (args[i] == '-' && args[i + 1] == 'b') {
            for (i += 2; i < length && (args[i] < '0' || args[i] > '9'); i++) {}
            for (; i < length && args[i] >= '0' && args[i] <= '9'; i++) frames = frames * 10 + args[i] - '0';
            if (!frames) frames = 50;
        }
    if (ram) {
        driver = e->OpenLibrary(e, "RAM:W3D_AmigaPPC.library", 53);
        if (!driver) { pf("FAIL opening RAM:W3D_AmigaPPC.library\n"); return 20; }
        pf("preload: %ld.%ld\n", (long)driver->lib_Version, (long)driver->lib_Revision);
        if (driver->lib_Version == 53 && driver->lib_Revision < 2) {
            pf("FAIL old driver resident, try again after reboot\n");
            e->CloseLibrary(e, driver);
            return 20;
        }
    }
    in = iface("intuition.library", 50); gfx = iface("graphics.library", 50);
    p96 = iface("Picasso96API.library", 2); w3d = iface("Warp3D.library", 4);
    if (driver) e->CloseLibrary(e, driver);
    if (!in || !gfx || !p96 || !w3d) return 20;

    pf("W3D_CheckDriver: %ld (4 = hardware driver, 8 = CPU driver)\n", (long)w3d->W3D_CheckDriver(w3d));
    for (W3D_Driver **list = w3d->W3D_GetDrivers(w3d); list && *list; list++)
        pf("driver: chip %ld, formats %08lx, %s, \"%s\"\n", (long)(*list)->ChipID, (long)(*list)->formats,
                  (*list)->swdriver ? "software" : "hardware", (*list)->name);

    if ((scr = in->LockPubScreen(in, 0))) {
        struct BitMap *friend = scr->RastPort.BitMap;
        if (reserve) {
            pad=p96->p96AllocBitMap(p96,1920,reserve,16,BMF_DISPLAYABLE,friend,RGBFB_R5G6B5PC);
            uint8_t *base=0;
            APTR key=pad ? gfx->LockBitMapTagList(gfx,pad,TAGS(LBM_BaseAddress,(ULONG)&base,TAG_DONE)) : 0;
            if (key) gfx->UnlockBitMap(gfx,key);
            if (!base || !key) {
                if (pad) p96->p96FreeBitMap(p96,pad);
                in->UnlockPubScreen(in,0,scr); pf("FAIL VRAM reservation\n"); return 20;
            }
            pf("reserved %lu rows at %08lx\n",(long)reserve,(long)base);
        }
        bm = p96->p96AllocBitMap(p96, target_width, target_height, p96->p96GetBitMapAttr(p96, friend, P96BMA_DEPTH), BMF_DISPLAYABLE, friend,
                                 p96->p96GetBitMapAttr(p96, friend, P96BMA_RGBFORMAT));
        win = in->OpenWindowTagList(in, 0, TAGS(WA_Title, (uint32_t)"w3dtest", WA_InnerWidth, W, WA_InnerHeight, H, WA_PubScreen, (uint32_t)scr,
                                 WA_DragBar, 1, WA_DepthGadget, 1, WA_Activate, 1, TAG_DONE));
    }
    if (!bm || !win) { pf("w3dtest: no window or bitmap\n"); failed = 1; }
    else {
        gfx->InitRastPort(gfx, &rp); rp.BitMap = bm;
        pf("bitmap: depth %ld, format %ld, on board %ld, memory %08lx\n", (long)p96->p96GetBitMapAttr(p96, bm, P96BMA_DEPTH),
                  (long)p96->p96GetBitMapAttr(p96, bm, P96BMA_RGBFORMAT), (long)p96->p96GetBitMapAttr(p96, bm, P96BMA_ISONBOARD),
                  (long)p96->p96GetBitMapAttr(p96, bm, P96BMA_MEMORY));
        if (reserve && !p96->p96GetBitMapAttr(p96,bm,P96BMA_ISONBOARD)) {
            pf("FAIL target outside VRAM after reservation\n"); failed=1;
        } else {
            ctx = w3d->W3D_CreateContext(w3d, &err, TAGS(W3D_CC_BITMAP, (uint32_t)bm, W3D_CC_YOFFSET, 0, W3D_CC_DRIVERTYPE, W3D_DRIVER_BEST, TAG_DONE));
            if (!ctx) { pf("FAIL W3D_CreateContext: error %ld\n", (long)(int32_t)err); failed = 1; }
        }
    }
    if (ctx) {
        const char *name = "?";
        for (W3D_Driver **list = w3d->W3D_GetDrivers(w3d); list && *list; list++) if ((*list)->ChipID == ctx->CurrentChip) name = (*list)->name;
        pf("context: chip %ld (\"%s\"), driver version %ld, format %08lx, %ldx%ld, row %ld\n", (long)ctx->CurrentChip, name,
                  (long)ctx->DriverVersion, (long)ctx->format, (long)ctx->width, (long)ctx->height, (long)ctx->bprow);
        if (ram) {
            const char *want = "AmiPi603 V3D 7.1", *got = name;
            while (*want && *got == *want) { got++; want++; }
            if (*got != *want) { pf("FAIL unexpected GPU driver\n"); failed = 1; }
        }
        for (unsigned i = 0; i < sizeof(queries) / sizeof(queries[0]); i++)
            pf("W3D_Query %s: %ld\n", queries[i].name, (long)w3d->W3D_Query(w3d, ctx, queries[i].q, ctx->format));
        pf("(3 = fully supported, 4 = partially, 5 = not supported, otherwise a number)\n");
        if (target_width==1920 && (ctx->width!=1920 || ctx->height!=1080 || ctx->depth!=16 || ctx->bprow!=3840 ||
            p96->p96GetBitMapAttr(p96,bm,P96BMA_RGBFORMAT)!=RGBFB_R5G6B5PC)) {
            pf("FAIL expected 1920x1080 RGB16PC row 3840\n"); failed=1;
        }
        if (failed) goto destroy;
        TRY(W3D_AllocZBuffer(w3d, ctx));
        if (failed) goto destroy;
        if (leak) leakTextures();
        else if (holes) checkHoles();
        else if (keepz) checkDepthRetention();
        else if (verify) checkBatch();
        else if (geometry) geometryBench(packed);
        else if (uploads) uploadBench();
        else if (frames) bench(frames);
        else { scenes(ctx->depth > 16 ? 1 : 8); alphaEnvironmentScenes(ctx->depth > 16 ? 1 : 8); mipScenes(ctx->depth > 16 ? 1 : 8); fogScenes(ctx->depth > 16 ? 1 : 8); fogFactorScenes(ctx->depth > 16 ? 1 : 8); primitiveScenes(ctx->depth > 16 ? 1 : 8); multiTextureScenes(ctx->depth > 16 ? 1 : 8); interleavedScenes(ctx->depth > 16 ? 1 : 8); stencilScenes(ctx->depth > 16 ? 1 : 8); targetEdgeScene(ctx->depth > 16 ? 1 : 8); }
        if (!leak) w3d->W3D_FreeZBuffer(w3d, ctx);
destroy:
        if (!leak || failed) w3d->W3D_DestroyContext(w3d, ctx);
        if (!frames && !uploads && !geometry) d->Delay(d, 150);
    }
    if (win) in->CloseWindow(in, win);
    if (bm) p96->p96FreeBitMap(p96, bm);
    if (pad) p96->p96FreeBitMap(p96, pad);
    if (scr) in->UnlockPubScreen(in, 0, scr);
    pf(failed ? "w3dtest: FAILED\n" : "w3dtest: all passed\n");
    return failed ? 10 : 0;
}
