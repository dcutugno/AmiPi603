/* SPDX-License-Identifier: MPL-2.0 */
/*
 * SoftComposite: CompositeTagList for the Raspberry Pi 4 / CM4 RTG card, which has no compositing hardware.
 *
 * graphics.library composes in software only in rectangle mode and not at all in triangle (vertex array) mode
 * ("triangle mode only works with hardware accelerated rendering", autodoc), and SDL2's compositing renderer
 * asks for triangles with COMPFLAG_HardwareOnly: its windows stay black. This resident extension does on the
 * CPU what a card would do, for the cases programs use, and passes everything else on unchanged:
 *   - rectangle mode and triangle mode (implicit or indexed), nearest pixel, affine texture coordinates
 *   - operators Clear, Src, Src_Over_Dest; Dest leaves the destination as it is
 *   - source and destination in a 32-bit format (ARGB, BGRA, RGBA, ABGR) or a solid colour source
 *   - COMPTAG_SrcAlpha (with or without COMPFLAG_SrcAlphaOverride), COMPFLAG_Color1Modulate,
 *     COMPFLAG_IgnoreDestAlpha; COMPFLAG_SrcFilter is ignored (allowed for software)
 * Not handled (passed on): alpha masks, 16-bit and other formats, the other operators.
 *
 * Usage: SoftComposite        install for good (Run >NIL: from S:User-Startup); a second start does nothing
 *        SoftComposite LOG    install, and every 2 s print each kind of call and whether it was handled
 */
#include <stdint.h>
#include <stddef.h>
#ifndef SOFTCOMP_HOST       /* tests/rtg/softcomp-test.c compiles the pixel and triangle code on the host */
#include <dos/dos.h>
#include <exec/execbase.h>
#include <exec/semaphores.h>
#include <graphics/composite.h>
#include <graphics/gfx.h>
#include <interfaces/exec.h>
#include <interfaces/dos.h>
#include <interfaces/graphics.h>
#endif

#define ID "AmigaPPCRTG.SoftComposite"

#ifndef SOFTCOMP_HOST
typedef uint32 (*CompositeFn)(struct GraphicsIFace *, CONST uint32, CONST struct BitMap *, CONST struct BitMap *,
                              CONST struct TagItem *);
static CompositeFn previous;
static struct GraphicsIFace *gfx;
static struct SignalSemaphore marker;

/* the compiler calls memset to clear structures; there is no C library here */
void *memset(void *d, int c, size_t n)
{
    uint8 *p = d;
    while (n--) *p++ = (uint8)c;
    return d;
}
#endif

/* ---------------------------------------------------------------- pixels */

/* Byte positions (shifts) of A, R, G, B in a big-endian 32-bit pixel for the four 32-bit formats; 0 if not one */
static int layout(uint32 fmt, int sh[4])
{
    static const int8_t table[][4] = {
        /* A   R   G   B */
        { 24, 16,  8,  0 },     /* PIXF_A8R8G8B8 */
        { 24,  0,  8, 16 },     /* PIXF_A8B8G8R8 */
        {  0, 24, 16,  8 },     /* PIXF_R8G8B8A8 */
        {  0,  8, 16, 24 },     /* PIXF_B8G8R8A8 */
    };
    int i = fmt == PIXF_A8R8G8B8 ? 0 : fmt == PIXF_A8B8G8R8 ? 1 : fmt == PIXF_R8G8B8A8 ? 2 : fmt == PIXF_B8G8R8A8 ? 3 : -1;
    if (i < 0) return 0;
    for (int k = 0; k < 4; k++) sh[k] = table[i][k];
    return 1;
}

static inline uint32 mul8(uint32 a, uint32 b) { uint32 t = a * b + 128; return (t + (t >> 8)) >> 8; }   /* a*b/255 */

/* Everything one call needs, filled from the tag list */
struct Job {
    uint32 op, flags, src_alpha;        /* src_alpha 0..255 */
    uint8 *src, *dst;
    uint32 src_bpr, dst_bpr, src_w, src_h;
    int ssh[4], dsh[4];
    uint32 solid;                       /* ARGB of a solid colour source */
    uint32 mod_a, mod_r, mod_g, mod_b;  /* Color1Modulate, 0..255 each */
    int clip_x0, clip_y0, clip_x1, clip_y1;   /* destination rectangle, exclusive end */
};

/* One pixel: source ARGB (already modulated) onto the destination pixel at d */
static inline void put(const struct Job *j, uint32 *d, uint32 a, uint32 r, uint32 g, uint32 b)
{
    const int *s = j->dsh;
    if (j->op == COMPOSITE_Clear) { *d = (j->flags & COMPFLAG_IgnoreDestAlpha) ? *d & (0xffu << s[0]) : 0; return; }
    if (j->op == COMPOSITE_Src || a == 255) {
        /* premultiplied result of Src: colour times alpha, alpha */
        if (a != 255) { r = mul8(r, a); g = mul8(g, a); b = mul8(b, a); }
        const uint32 da = (j->flags & COMPFLAG_IgnoreDestAlpha) ? (*d >> s[0]) & 255 : a;
        *d = da << s[0] | r << s[1] | g << s[2] | b << s[3];
        return;
    }
    if (!a) return;                     /* Src_Over_Dest with a transparent source */
    const uint32 p = *d, ia = 255 - a;
    const uint32 dr = (p >> s[1]) & 255, dg = (p >> s[2]) & 255, db = (p >> s[3]) & 255, oa = (p >> s[0]) & 255;
    r = mul8(r, a) + mul8(dr, ia); g = mul8(g, a) + mul8(dg, ia); b = mul8(b, a) + mul8(db, ia);
    const uint32 na = (j->flags & COMPFLAG_IgnoreDestAlpha) ? oa : a + mul8(oa, ia);
    *d = na << s[0] | r << s[1] | g << s[2] | b << s[3];
}

static inline void sample(const struct Job *j, int sx, int sy, uint32 *a, uint32 *r, uint32 *g, uint32 *b)
{
    uint32 p;
    if (j->src) {
        if (sx < 0) sx = 0; else if ((uint32)sx >= j->src_w) sx = j->src_w - 1;
        if (sy < 0) sy = 0; else if ((uint32)sy >= j->src_h) sy = j->src_h - 1;
        p = *(const uint32 *)(j->src + (uint32)sy * j->src_bpr + (uint32)sx * 4);
        *a = (p >> j->ssh[0]) & 255; *r = (p >> j->ssh[1]) & 255; *g = (p >> j->ssh[2]) & 255; *b = (p >> j->ssh[3]) & 255;
    } else {
        p = j->solid;
        *a = p >> 24; *r = (p >> 16) & 255; *g = (p >> 8) & 255; *b = p & 255;
    }
    if (j->flags & COMPFLAG_SrcAlphaOverride) *a = j->src_alpha;
    else if (j->src_alpha != 255) *a = mul8(*a, j->src_alpha);
    if (j->flags & COMPFLAG_Color1Modulate) {
        *a = mul8(*a, j->mod_a); *r = mul8(*r, j->mod_r); *g = mul8(*g, j->mod_g); *b = mul8(*b, j->mod_b);
    }
}

/* ---------------------------------------------------------------- triangles */

struct V { float x, y, s, t; };

static inline int ceil_int(float f) { int i = (int)f; return (float)i < f ? i + 1 : i; }

/*
 * One triangle, filled by rows: pixel (x, y) is covered when its centre (x + 0.5, y + 0.5) is inside, with the usual
 * top-left rule from the ceil() of the edge crossings. Texture coordinates are affine, stepped in 16.16 fixed point.
 */
static void triangle(const struct Job *j, struct V a, struct V b, struct V c)
{
    struct V t;
    if (b.y < a.y) { t = a; a = b; b = t; }
    if (c.y < a.y) { t = a; a = c; c = t; }
    if (c.y < b.y) { t = b; b = c; c = t; }
    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (area == 0.0f) return;
    /* gradients of s and t over the destination */
    const float dsdx = ((b.s - a.s) * (c.y - a.y) - (c.s - a.s) * (b.y - a.y)) / area;
    const float dsdy = ((c.s - a.s) * (b.x - a.x) - (b.s - a.s) * (c.x - a.x)) / area;
    const float dtdx = ((b.t - a.t) * (c.y - a.y) - (c.t - a.t) * (b.y - a.y)) / area;
    const float dtdy = ((c.t - a.t) * (b.x - a.x) - (b.t - a.t) * (c.x - a.x)) / area;
    const int32 sstep = (int32)(dsdx * 65536.0f), tstep = (int32)(dtdx * 65536.0f);

    int y0 = ceil_int(a.y - 0.5f), y1 = ceil_int(c.y - 0.5f);
    if (y0 < j->clip_y0) y0 = j->clip_y0;
    if (y1 > j->clip_y1) y1 = j->clip_y1;
    for (int y = y0; y < y1; y++) {
        const float yc = (float)y + 0.5f;
        /* the long edge a-c, and a-b or b-c */
        float xl = a.x + (c.x - a.x) * (yc - a.y) / (c.y - a.y), xr;
        if (yc < b.y) xr = a.x + (b.x - a.x) * (yc - a.y) / (b.y - a.y);
        else xr = b.y != c.y ? b.x + (c.x - b.x) * (yc - b.y) / (c.y - b.y) : c.x;
        if (xr < xl) { const float f = xl; xl = xr; xr = f; }
        int x0 = ceil_int(xl - 0.5f), x1 = ceil_int(xr - 0.5f);
        if (x0 < j->clip_x0) x0 = j->clip_x0;
        if (x1 > j->clip_x1) x1 = j->clip_x1;
        if (x0 >= x1) continue;
        const float xc = (float)x0 + 0.5f;
        int32 s = (int32)((a.s + dsdx * (xc - a.x) + dsdy * (yc - a.y)) * 65536.0f);
        int32 tt = (int32)((a.t + dtdx * (xc - a.x) + dtdy * (yc - a.y)) * 65536.0f);
        uint32 *d = (uint32 *)(j->dst + (uint32)y * j->dst_bpr) + x0;
        for (int x = x0; x < x1; x++, d++, s += sstep, tt += tstep) {
            uint32 pa, pr, pg, pb;
            sample(j, s >> 16, tt >> 16, &pa, &pr, &pg, &pb);
            put(j, d, pa, pr, pg, pb);
        }
    }
}

/* ---------------------------------------------------------------- the call */
#ifndef SOFTCOMP_HOST

static const struct TagItem *next_tag(const struct TagItem **list)
{
    for (;;) {
        const struct TagItem *t = *list;
        if (!t) return 0;
        switch (t->ti_Tag) {
            case TAG_DONE: *list = 0; return 0;
            case TAG_IGNORE: *list = t + 1; break;
            case TAG_MORE: *list = (const struct TagItem *)t->ti_Data; break;
            case TAG_SKIP: *list = t + 1 + t->ti_Data; break;
            default: *list = t + 1; return t;
        }
    }
}

static inline uint32 fix8(uint32 f) { return f >= COMP_FIX_ONE ? 255 : (f * 255 + 32768) >> 16; }

static volatile uint32 why, why_tag; /* LOG: where compose() last said no, and the tag for reason 3 */

static uint32 bm_attr(const struct BitMap *bm, uint32 a) { return gfx->GetBitMapAttr(gfx, bm, a); }

/* The composition itself; COMPERR_Incompatible means "not for us", the caller passes the call on */
static uint32 compose(uint32 op, const struct BitMap *src, const struct BitMap *dst, const struct TagItem *tags)
{
    struct Job j = { op, 0, 255, 0, 0, 0, 0, 0, 0, {0}, {0}, 0xffffffff, 255, 255, 255, 255, 0, 0, 0, 0 };
    uint32 sx = 0, sy = 0, sw = ~0u, sh = ~0u, dx = 0, dy = 0, dw = ~0u, dh = ~0u, vf = 0, ntri = 0, c1 = 0xffffffff;
    int32 ox = 0, oy = 0;
    uint32 scale_x = COMP_FIX_ONE, scale_y = COMP_FIX_ONE;
    const float *va = 0;
    const uint16 *ia = 0;
    const struct TagItem *list = tags, *t;
    int cf[2][4] = { { -1, -1, -1, -1 }, { -1, -1, -1, -1 } };   /* fixpoint colour components (A, R, G, B), -1: none */

    if (op == COMPOSITE_Dest) return COMPERR_Success;
    if (op != COMPOSITE_Clear && op != COMPOSITE_Src && op != COMPOSITE_Src_Over_Dest) return why = 1, COMPERR_Incompatible;
    if (!dst || !src) return why = 2, COMPERR_Incompatible;
    while ((t = next_tag(&list))) {
        switch (t->ti_Tag) {
            case COMPTAG_SrcX: sx = t->ti_Data; break;
            case COMPTAG_SrcY: sy = t->ti_Data; break;
            case COMPTAG_SrcWidth: sw = t->ti_Data; break;
            case COMPTAG_SrcHeight: sh = t->ti_Data; break;
            case COMPTAG_DestX: dx = t->ti_Data; break;
            case COMPTAG_DestY: dy = t->ti_Data; break;
            case COMPTAG_DestWidth: dw = t->ti_Data; break;
            case COMPTAG_DestHeight: dh = t->ti_Data; break;
            case COMPTAG_SrcAlpha: j.src_alpha = fix8(t->ti_Data); break;
            case COMPTAG_ScaleX: scale_x = t->ti_Data; break;
            case COMPTAG_ScaleY: scale_y = t->ti_Data; break;
            case COMPTAG_Flags: j.flags = t->ti_Data; break;
            case COMPTAG_OffsetX: ox = (int32)t->ti_Data; break;
            case COMPTAG_OffsetY: oy = (int32)t->ti_Data; break;
            case COMPTAG_VertexArray: va = (const float *)t->ti_Data; break;
            case COMPTAG_IndexArray: ia = (const uint16 *)t->ti_Data; break;
            case COMPTAG_VertexFormat: vf = t->ti_Data; break;
            case COMPTAG_NumTriangles: ntri = t->ti_Data; break;
            case COMPTAG_Color0: j.solid = t->ti_Data; break;
            case COMPTAG_Color1: c1 = t->ti_Data; break;
            /* fixpoint components override the ARGB value of their colour */
            case COMPTAG_Color0_Alpha: cf[0][0] = fix8(t->ti_Data); break;
            case COMPTAG_Color0_Red: cf[0][1] = fix8(t->ti_Data); break;
            case COMPTAG_Color0_Green: cf[0][2] = fix8(t->ti_Data); break;
            case COMPTAG_Color0_Blue: cf[0][3] = fix8(t->ti_Data); break;
            case COMPTAG_Color1_Alpha: cf[1][0] = fix8(t->ti_Data); break;
            case COMPTAG_Color1_Red: cf[1][1] = fix8(t->ti_Data); break;
            case COMPTAG_Color1_Green: cf[1][2] = fix8(t->ti_Data); break;
            case COMPTAG_Color1_Blue: cf[1][3] = fix8(t->ti_Data); break;
            case COMPTAG_SrcYUVStandard: case COMPTAG_SrcYUVMatrix: break;   /* YUV sources are not taken anyway */
            case COMPTAG_DestAlpha:
                if (t->ti_Data == COMP_FIX_ONE) break;
                return why_tag = t->ti_Tag, why = 3, COMPERR_Incompatible;
            case COMPTAG_SrcAlphaMask: case COMPTAG_DestAlphaMask:
                if (!t->ti_Data) break;
                return why_tag = t->ti_Tag, why = 3, COMPERR_Incompatible;
        }
    }
    if (j.flags & COMPFLAG_ForceSoftware) return why = 4, COMPERR_Incompatible;   /* the caller wants graphics.library's own */
    if (va && (!ntri || !(vf & COMPVF_STW0_Present))) return why = 5, COMPERR_Incompatible;
    for (int c = 0; c < 2; c++) {
        uint32 *argb = c ? &c1 : &j.solid;
        for (int k = 0; k < 4; k++)
            if (cf[c][k] >= 0) *argb = (*argb & ~(0xffu << (24 - 8 * k))) | (uint32)cf[c][k] << (24 - 8 * k);
    }
    j.mod_a = c1 >> 24; j.mod_r = (c1 >> 16) & 255; j.mod_g = (c1 >> 8) & 255; j.mod_b = c1 & 255;

    const int solid = (uintptr_t)src == (uintptr_t)COMPSRC_SOLIDCOLOR;
    if (!layout(bm_attr(dst, BMA_PIXELFORMAT), j.dsh)) return why = 6, COMPERR_Incompatible;
    if (!solid && !layout(bm_attr(src, BMA_PIXELFORMAT), j.ssh)) return why = 7, COMPERR_Incompatible;

    const uint32 dst_w = bm_attr(dst, BMA_WIDTH), dst_h = bm_attr(dst, BMA_HEIGHT);
    if (dx >= dst_w || dy >= dst_h) return COMPERR_Success;
    if (dw > dst_w - dx) dw = dst_w - dx;
    if (dh > dst_h - dy) dh = dst_h - dy;
    j.clip_x0 = dx; j.clip_y0 = dy; j.clip_x1 = dx + dw; j.clip_y1 = dy + dh;

    APTR dlock, slock = 0;
    struct TagItem dt[] = { {LBM_BaseAddress, (uint32)&j.dst}, {LBM_BytesPerRow, (uint32)&j.dst_bpr}, {TAG_DONE, 0} };
    struct TagItem st[] = { {LBM_BaseAddress, (uint32)&j.src}, {LBM_BytesPerRow, (uint32)&j.src_bpr}, {TAG_DONE, 0} };
    if (!(dlock = gfx->LockBitMapTagList(gfx, (struct BitMap *)dst, dt))) return why = 8, COMPERR_Incompatible;
    if (!solid) {
        j.src_w = bm_attr(src, BMA_WIDTH); j.src_h = bm_attr(src, BMA_HEIGHT);
        if (src == dst) { j.src = j.dst; j.src_bpr = j.dst_bpr; }
        else if (!(slock = gfx->LockBitMapTagList(gfx, (struct BitMap *)src, st))) {
            gfx->UnlockBitMap(gfx, dlock);
            return why = 9, COMPERR_Incompatible;
        }
        if (!j.src || !j.src_w || !j.src_h) { if (slock) gfx->UnlockBitMap(gfx, slock); gfx->UnlockBitMap(gfx, dlock); return why = 10, COMPERR_Incompatible; }
    }
    if (!j.dst) { if (slock) gfx->UnlockBitMap(gfx, slock); gfx->UnlockBitMap(gfx, dlock); return why = 11, COMPERR_Incompatible; }

    if (va) {
        const uint32 stride = 2 + 3 * (((vf & COMPVF_STW0_Present) != 0) + ((vf & COMPVF_STW1_Present) != 0));
        for (uint32 n = 0; n < ntri; n++) {
            struct V v[3];
            for (int k = 0; k < 3; k++) {
                const float *p = va + (ia ? ia[n * 3 + k] : n * 3 + k) * stride;
                const float w = p[4] != 0.0f ? p[4] : 1.0f;
                v[k].x = p[0]; v[k].y = p[1]; v[k].s = p[2] / w; v[k].t = p[3] / w;
            }
            triangle(&j, v[0], v[1], v[2]);
        }
    } else {
        /* rectangle mode: the source rectangle, scaled, placed at the offset; two triangles */
        if (!solid) {
            if (sx >= j.src_w || sy >= j.src_h) sw = sh = 0;
            if (sw > j.src_w - sx) sw = j.src_w - sx;
            if (sh > j.src_h - sy) sh = j.src_h - sy;
        } else {
            if (sw == ~0u) sw = dw;
            if (sh == ~0u) sh = dh;
        }
        if (sw && sh && scale_x && scale_y) {
            const float w = (float)sw * (float)scale_x / 65536.0f, h = (float)sh * (float)scale_y / 65536.0f;
            const float x0 = (float)ox, y0 = (float)oy;
            const struct V p0 = { x0, y0, (float)sx, (float)sy }, p1 = { x0 + w, y0, (float)(sx + sw), (float)sy };
            const struct V p2 = { x0, y0 + h, (float)sx, (float)(sy + sh) }, p3 = { x0 + w, y0 + h, (float)(sx + sw), (float)(sy + sh) };
            triangle(&j, p0, p1, p2);
            triangle(&j, p1, p3, p2);
        }
    }
    if (slock) gfx->UnlockBitMap(gfx, slock);
    gfx->UnlockBitMap(gfx, dlock);
    return COMPERR_Success;
}

/* ---------------------------------------------------------------- log */

struct Kind { uint32 op, src_fmt, dst_fmt, flags, triangles, handled, count, why, tag; };
#define KINDS 48
static struct Kind kinds[KINDS];
static volatile uint32 kind_n, calls;
static int logging;

static uint32 fmt_of(const struct BitMap *bm)
{
    return !bm ? 0xff : (uintptr_t)bm == (uintptr_t)COMPSRC_SOLIDCOLOR ? 0xfe : bm_attr(bm, BMA_PIXELFORMAT);
}

static void note(uint32 op, const struct BitMap *src, const struct BitMap *dst, const struct TagItem *tags, int handled)
{
    struct Kind k = { op, fmt_of(src), fmt_of(dst), 0, 0, (uint32)handled, 1, handled ? 0 : why, handled ? 0 : why_tag - TAG_USER };
    const struct TagItem *list = tags, *t;
    while ((t = next_tag(&list))) {
        if (t->ti_Tag == COMPTAG_Flags) k.flags = t->ti_Data;
        if (t->ti_Tag == COMPTAG_NumTriangles) k.triangles = t->ti_Data != 0;
    }
    calls++;
    for (uint32 i = 0; i < kind_n; i++) {
        struct Kind *o = &kinds[i];
        if (o->op == k.op && o->src_fmt == k.src_fmt && o->dst_fmt == k.dst_fmt && o->flags == k.flags &&
            o->triangles == k.triangles && o->handled == k.handled && o->why == k.why) { o->count++; return; }
    }
    if (kind_n < KINDS) kinds[kind_n++] = k;
}

static uint32 hook(struct GraphicsIFace *self, CONST uint32 op, CONST struct BitMap *src, CONST struct BitMap *dst,
                   CONST struct TagItem *tags)
{
    uint32 r = compose(op, src, dst, tags);
    const int handled = r != COMPERR_Incompatible;
    if (!handled) r = previous(self, op, src, dst, tags);
    if (logging) note(op, src, dst, tags, handled);
    return r;
}

int _start(char *args, int len, struct ExecBase *sys)
{
    (void)len;
    struct ExecIFace *e = (void *)sys->MainInterface;
    while (*args == ' ') args++;
    logging = (args[0] | 32) == 'l';
    struct Library *dl = e->OpenLibrary(e, "dos.library", 52), *gl = e->OpenLibrary(e, "graphics.library", 54);
    struct DOSIFace *d = dl ? (void *)e->GetInterface(e, dl, "main", 1, 0) : 0;
    gfx = gl ? (void *)e->GetInterface(e, gl, "main", 1, 0) : 0;
    if (!d || !gfx) return 20;

    e->Forbid(e);
    if (e->FindSemaphore(e, ID)) {
        e->Permit(e);
        d->PutStr(d, "SoftComposite is already installed\n");
        return 5;
    }
    marker.ss_Link.ln_Name = (STRPTR)ID;
    marker.ss_Link.ln_Pri = 0;
    e->AddSemaphore(e, &marker);
    previous = (CompositeFn)e->SetMethod(e, (struct Interface *)gfx, offsetof(struct GraphicsIFace, CompositeTagList), (APTR)hook);
    e->Permit(e);
    if (!logging) {
        /* the code stays: graphics.library calls into it until reboot */
        for (;;) e->Wait(e, 0);
    }
    d->PutStr(d, "SoftComposite LOG (stays installed after Ctrl-C ends the printing)\n"
                 "op src dst flags tri handled count why\n");
    uint32 shown = 0;
    while (!(e->SetSignal(e, 0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)) {
        d->Delay(d, 100);
        if (calls == shown) continue;
        shown = calls;
        uint32 v[1] = { calls };
        d->VPrintf(d, "--- %lu calls\n", v);
        for (uint32 i = 0; i < kind_n; i++) {
            const struct Kind *k = &kinds[i];
            uint32 w[] = { k->op, k->src_fmt, k->dst_fmt, k->flags, k->triangles, k->handled, k->count, k->why, k->tag };
            d->VPrintf(d, "%2lu %3lu %3lu %08lx %lu %lu %6lu %lu %lu\n", w);
        }
        d->FFlush(d, d->Output(d));
    }
    logging = 0;
    for (;;) e->Wait(e, 0);
}
#endif
