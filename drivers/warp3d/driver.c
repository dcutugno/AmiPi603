/* SPDX-License-Identifier: MPL-2.0 */
/*
 * W3D_AmigaPPC.library: Warp3D hardware driver (AmigaOS 4.1, Warp3D.library
 * 53.x) for the software and GPU renderers of the AmigaPPC fork of Emu68
 * (RTG3D protocol in ../PROTOCOL.md). The card is the
 * Picasso96 board of ../../card.c; a draw region is a bitmap in its 16 MiB of
 * video memory and is given to the ARM side as an offset into it.
 *
 * This file is the OS side: library shell, the native interface callbacks, state, textures and the
 * conversion of vertices. Encoding and batching of commands: enc.c.
 *
 * Byte order: guest and protocol are both big-endian, nothing is swapped.
 *
 * the rasterizer has one context, one depth buffer and one texture
 * pool. Several Warp3D contexts work one after another (every submission
 * carries its own target and state, texture handles come from one table for
 * the whole library), but they share the depth buffer: switching the target
 * resets it. Per-context depth needs a protocol change.
 */
#include <dos/dos.h>
#include <exec/interfaces.h>
#include <exec/resident.h>
#include <exec/exectags.h>
#include <exec/memory.h>
#include <utility/tagitem.h>
#include <interfaces/exec.h>
#include <interfaces/warp3d.h>
#include <stdint.h>
#include "enc.h"
#include "primitive.h"
#include "profile.h"

#define NAME "W3D_AmigaPPC.library"
#define ID NAME " 53.5"
#ifndef W3D_LOG
#define W3D_LOG 0
#endif

/* SDK structure layout checks; incompatible packing must not build */
_Static_assert(sizeof(W3D_Context) == 712, "W3D_Context layout");
_Static_assert(sizeof(W3D_Texture) == 146, "W3D_Texture layout");
_Static_assert(sizeof(W3D_Vertex) == 64, "W3D_Vertex layout");
_Static_assert(__builtin_offsetof(W3D_Context, drawmem) == 168, "W3D_Context.drawmem");
_Static_assert(__builtin_offsetof(W3D_Context, VertexPointer) == 212, "W3D_Context.VertexPointer");
_Static_assert(__builtin_offsetof(W3D_Context, ColorPointer) == 612, "W3D_Context.ColorPointer");
_Static_assert(__builtin_offsetof(W3D_Texture, driver) == 142, "W3D_Texture.driver");

/* Registers of the card, offsets from 0x00f70000 (rtg.c of the fork); 0x100 is the id of ../../card.c */
#define CARD(offset) (*(volatile uint32_t *)(0x00f70000 + (offset)))
#define CARD_ID 0x41505247
#define FORMATS (W3D_FMT_R5G6B5PC | W3D_FMT_B8G8R8A8)   /* the two formats of the card and of the rasterizer */
/* 2048 is the protocol limit, but one 2048x2048 texture is twice the 8 MiB pool */
#define MAX_TEXTURE 1024

static struct ExecIFace *sys;
static struct base *driver_base;
static uint32_t backend_caps, backend_v71;

static void batchGuard(int enter)
{
    if (enter) { sys->Forbid(sys); }
    else { sys->Permit(sys); }
}
static struct enc_batch batches = { .guard = batchGuard };

/* Plain PowerPC gcc, no linear varargs: DebugPrintF("...") would read rubbish. Format here, print one string. */
#include <stdarg.h>
static void say(const char *f, ...)
{
    static char line[256];   /* one shared line, no lock; garbled output if two tasks log at once */
    uint32_t a[10]; va_list ap; va_start(ap, f);
    for (int i = 0; i < 10; i++) a[i] = va_arg(ap, uint32_t);
    va_end(ap);
    sys->RawDoFmt(sys, f, a, 0, line);
    for (char *c = line; *c; c++) if (*c == '%') *c = '#';
    sys->DebugPrintF(sys, line);
}
#define SAY(...) say("[W3D_AmigaPPC] " __VA_ARGS__)
#if W3D_LOG
#define LOG(...) SAY(__VA_ARGS__)
#else
#define LOG(...) ((void)0)
#endif
#define L(x) ((long)(x))

/* gcc may call these for structure copies and initialisers; there is no C library here */
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n)
{
    for (__SIZE_TYPE__ i = 0; i < n; i++) ((uint8_t *)d)[i] = ((const uint8_t *)s)[i];
    return d;
}
void *memset(void *d, int v, __SIZE_TYPE__ n)
{
    for (__SIZE_TYPE__ i = 0; i < n; i++) ((uint8_t *)d)[i] = v;
    return d;
}

#include "residency.h"

/* ctx->driver. The block starts with the page-aligned arena of the encoder, this follows it. */
struct dctx {
    unsigned fog_mode, fog_factor_array;
    struct enc e;
    const struct slot* keep_texture; /* protect TMU0 while uploading TMU1 */
    struct Library *w3dbase;
    struct Warp3DIFace *w3d;        /* only to lock for a caller that did not */
    uint32_t zfunc, afunc, aref, src, dst, mask, color;
    uint32_t combine[RTG3D_COMBINE_WORDS], stencil[8];
};

static uint32_t submit(uint32_t ea, uint32_t bytes)
{
    uint32_t status;
    /* Address and length are one transaction; the ARM side runs the buffer during the second
     * write, so interrupts are off for three accesses, not for the rendering. */
    sys->Disable(sys);
    unsigned measure = driver_base->measuring;
    uint32_t start = measure ? profileClock() : 0;
    __asm__ volatile("eieio");
    CARD(RTG3D_REG_ADDRESS) = ea;
    CARD(RTG3D_REG_SUBMIT) = bytes;
    status = CARD(RTG3D_REG_STATUS);
    if (measure) {
        driver_base->stats.submit_ticks += profileClock() - start;
        driver_base->stats.submits++;
    }
    sys->Enable(sys);
    return status;
}

static uint32_t channel(float f) { return f >= 1 ? 255 : f > 0 ? (uint32_t)(f * 255 + 0.5f) : 0; }
static uint32_t argb(float r, float g, float b, float a)
{
    return channel(a) << 24 | channel(r) << 16 | channel(g) << 8 | channel(b);
}

/* W3D_Z_ and W3D_A_ compare modes (1..8) and W3D blend factors (1..11) to the protocol */
static const uint8_t compare[9] = { RTG3D_ALWAYS, RTG3D_NEVER, RTG3D_LESS, RTG3D_GEQUAL, RTG3D_LEQUAL,
                                    RTG3D_GREATER, RTG3D_NOTEQUAL, RTG3D_EQUAL, RTG3D_ALWAYS };
static const uint8_t factor[12] = { RTG3D_ONE, RTG3D_ZERO, RTG3D_ONE, RTG3D_SRC_COLOR, RTG3D_DST_COLOR,
    RTG3D_INV_SRC_COLOR, RTG3D_INV_DST_COLOR, RTG3D_SRC_ALPHA, RTG3D_INV_SRC_ALPHA, RTG3D_DST_ALPHA,
    RTG3D_INV_DST_ALPHA, RTG3D_SRC_ALPHA_SATURATE };
static const uint8_t environment[5] = { RTG3D_MODULATE, RTG3D_REPLACE, RTG3D_DECAL, RTG3D_MODULATE, RTG3D_BLEND };
/* W3D texture formats: protocol format + 1 for those the rasterizer reads itself, 0x80 for those
 * converted here, 0 unsupported (the three compressed ones) */
static const uint8_t texture_format[15] = { 0, 0x80 /* CHUNKY */, RTG3D_ARGB1555_BE + 1, RTG3D_RGB565_BE + 1,
    0x80 /* R8G8B8 */, RTG3D_ARGB4444_BE + 1, RTG3D_ARGB8 + 1, RTG3D_A8 + 1, RTG3D_L8 + 1, RTG3D_LA8 + 1,
    0x80 /* I8 */, RTG3D_RGBA8 + 1, 0, 0, 0 };

/* ---- target ---- */

/* The bitmap Warp3D locked (ctx->drawmem) as an offset into the video memory of the card */
static uint32_t retarget(W3D_Context *c)
{
    struct dctx *d = c->driver;
    uint32_t format = c->format == W3D_FMT_B8G8R8A8 ? RTG3D_BGRA8 : RTG3D_RGB565_LE, size = format == RTG3D_BGRA8 ? 4 : 2;
    if (format == RTG3D_RGB565_LE && (backend_caps & RTG3D_CAP_CARD_RGB565_BE))
        format = RTG3D_TARGET_RGB565_BE;
    uint32_t offset = (uint32_t)c->drawmem - (uint32_t)c->vmembase + (uint32_t)c->yoffset * (uint32_t)c->bprow;
    uint32_t w = c->width, h = c->height, pitch = c->bprow;
    /* ScrollVPort double buffering without W3D_DOUBLEHEIGHT: the buffer ends where the bitmap does */
    if (!(c->state & W3D_DOUBLEHEIGHT) && (uint32_t)c->yoffset < h) h -= c->yoffset;
    /* the card shows 1200 rows, the rasterizer takes 1080: rows below are not drawn */
    if (h > RTG3D_MAX_HEIGHT) h = RTG3D_MAX_HEIGHT;
    /* one RTG board assumed; vmembase of another board would give an offset just the same */
    int ok = (c->format & FORMATS) && c->drawmem && c->vmembase && w && w <= RTG3D_MAX_WIDTH && h &&
             pitch >= w * size && !((offset | pitch) & (size - 1)) && offset < RTG3D_VIDEO_BYTES &&
             (uint64_t)offset + (uint64_t)(h - 1) * pitch + w * size <= RTG3D_VIDEO_BYTES;
    enc_target(&d->e, ok, offset, w, h, pitch, format);
    if (!ok) SAY("bitmap is not a draw region: memory %lx, base %lx, format %lx, %ldx%ld, row %ld\n",
                 L(c->drawmem), L(c->vmembase), L(c->format), L(w), L(h), L(pitch));
    return ok ? W3D_SUCCESS : W3D_ILLEGALBITMAP;
}

/*
 * The API wants the hardware locked around drawing and clearing; only then
 * does Warp3D know where the bitmap is. For a caller that did not lock, do it
 * through the public call (which comes back to LockHardware below).
 */
static uint32_t begin(W3D_Context *c, int *mine)
{
    struct dctx *d = c->driver;
    *mine = 0;
    if (!d) return W3D_ILLEGALINPUT;
    if (c->HWlocked) return W3D_SUCCESS;
    if (!d->w3d) {
        d->w3dbase = sys->OpenLibrary(sys, "Warp3D.library", 0);
        d->w3d = d->w3dbase ? (struct Warp3DIFace *)sys->GetInterface(sys, d->w3dbase, "main", 1, 0) : 0;
    }
    if (!d->w3d || d->w3d->W3D_LockHardware(d->w3d, c) != W3D_SUCCESS) return W3D_NOTVISIBLE;
    *mine = 1;
    return W3D_SUCCESS;
}
static void end(W3D_Context *c, int mine)
{
    if (mine) ((struct dctx *)c->driver)->w3d->W3D_UnLockHardware(((struct dctx *)c->driver)->w3d, c); /* flushes */
}

/* ---- textures ---- */

static uint32_t texture_error(struct dctx *d, const char *what, uint32_t status)
{
    (void)d;
    SAY("texture %s failed, status %lx\n", what, L(status));
    return RTG3D_STATUS_REASON(status) == RTG3D_NO_MEMORY ? W3D_NOGFXMEM : W3D_NOMEMORY;
}

/* Warp3D owns/generated the source mip images; mipmaps[0] is level 1 (public V4 API). */
static uint32_t uploadLevelLocked(W3D_Context *c, W3D_Texture *t, uint32_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    struct dctx *d = c->driver;
    struct slot *s = t->driver;
    uint32_t kind = (uint32_t)t->texfmtsrc < 15 ? texture_format[t->texfmtsrc] : 0, status;
    if (level >= RTG3D_LEVELS || (level && !t->mipmap)) return W3D_NOMIPMAPS;
    uint32_t tw = (unsigned)t->texwidth >> level, th = (unsigned)t->texheight >> level;
    if (!tw) tw = 1;
    if (!th) th = 1;
    const uint8_t *image = level ? t->mipmaps[level - 1] : t->texsource;
    if (!d || !kind || !image || !tw || !th || tw > MAX_TEXTURE || th > MAX_TEXTURE) return W3D_UNSUPPORTEDTEXFMT;
    if (t->texfmtsrc == W3D_CHUNKY && !t->palette) return W3D_NOPALETTE;
    if (!s) {
        static const struct TagItem tags[] = {{AVT_Type,MEMF_SHARED},{AVT_ClearWithValue,0},{TAG_END,0}};
        s = sys->AllocVecTagList(sys, sizeof(*s), tags);
        if (!s) { return W3D_NOMEMORY; }
        *s = (struct slot){ .used = 1, .filter = RTG3D_NEAREST, .wrap_u = RTG3D_REPEAT,
                           .wrap_v = RTG3D_REPEAT, .env = W3D_MODULATE };
        t->driver = s;
    }
    (void)textureResident(s);
    if (!(s->levels & (1u << level))) {
        /* Only one strip must be resident. Submit its actual format and pitch
           in CREATE and avoid a dummy L8 conversion followed by UPDATE. */
        const unsigned size = kind - 1 <= RTG3D_RGBA8 ? 4 :
            kind - 1 == RTG3D_L8 || kind - 1 == RTG3D_A8 ? 1 : 2;
        const unsigned pitch = !level && t->bytesperrow > 0 ? (uint32_t)t->bytesperrow : tw * size;
        unsigned native = backend_v71 && !(kind & 0x80) && pitch >= tw * size &&
                          pitch <= ENC_STRIP_BYTES / th;
        d->e.create_pitch = native ? pitch : 0;
        d->e.create_format = kind - 1;
        status = textureCreateLevel(&d->e, s, d->keep_texture, level, tw, th, (uint32_t)image);
        d->e.create_pitch = 0;
        if (status) { return texture_error(d, "create", status); }
        s->levels |= 1u << level;
        s->resident = 1; t->resident = W3D_TRUE;
        if (native) return W3D_SUCCESS;
        x = y = 0; w = tw; h = th;
    }
    if (x >= tw || y >= th) return W3D_SUCCESS;
    if (w > tw - x) w = tw - x;
    if (h > th - y) h = th - y;
    if (!(kind & 0x80)) {
        uint32_t size = kind - 1 <= RTG3D_RGBA8 ? 4 : kind - 1 == RTG3D_L8 || kind - 1 == RTG3D_A8 ? 1 : 2;
        uint32_t row = !level && t->bytesperrow > 0 ? (uint32_t)t->bytesperrow : tw * size;
        status = enc_tex_update_level(&d->e, s->handle, level, x, y, w, h, kind - 1, (uint32_t)image + y * row + x * size, row);
    } else {
        /* Palette, 24-bit and intensity images become A8R8G8B8 words (as this CPU stores them, which
         * is RTG3D_ARGB8) in the vertex area of the arena, free after the flush, a strip at a time */
        uint32_t size = t->texfmtsrc == W3D_R8G8B8 ? 3 : 1, row = !level && t->bytesperrow > 0 ? (uint32_t)t->bytesperrow : tw * size;
        uint32_t rows = ENC_VERTICES * 8 / w;
        enc_flush(&d->e);
        status = 0;
        for (uint32_t done = 0; done < h && !status; done += rows) {
            uint32_t n = h - done < rows ? h - done : rows;
            uint32_t *out = d->e.vtx;
            for (uint32_t j = 0; j < n; j++) {
                const uint8_t *in = image + (y + done + j) * row + x * size;
                for (uint32_t i = 0; i < w; i++, in += size)
                    *out++ = size == 3 ? 0xff000000u | in[0] << 16 | in[1] << 8 | in[2] :
                             t->texfmtsrc == W3D_CHUNKY ? t->palette[in[0]] : in[0] * 0x01010101u;
            }
            status = enc_tex_update_level(&d->e, s->handle, level, x, y + done, w, n, RTG3D_ARGB8, d->e.vtx_ea, w * 4);
        }
    }
    return status ? texture_error(d, "update", status) : W3D_SUCCESS;
}

/* The guest has one PPC execution core. Forbid protects cache transactions against
 * task preemption; interrupts remain enabled. Draw uses the same scheduling guard. */
static uint32_t uploadLevel(W3D_Context* c, W3D_Texture* t, uint32_t level,
                            uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    sys->Forbid(sys);
    uint32_t error = uploadLevelLocked(c,t,level,x,y,w,h);
    sys->Permit(sys);
    return error;
}

static uint32_t mipLast(W3D_Texture *t)
{
    unsigned n = 0, size = t->texwidth > t->texheight ? t->texwidth : t->texheight;
    if (t->mipmap) { while (size > 1 && n + 1 < RTG3D_LEVELS) { size >>= 1; n++; } }
    return n;
}
static uint32_t upload(W3D_Context *c, W3D_Texture *t, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    sys->Forbid(sys);
    unsigned last = (backend_caps & RTG3D_CAP_MIP) ? mipLast(t) : 0;
    for (unsigned l = 0; l <= last; l++) {
        unsigned error = uploadLevel(c, t, l, l ? 0 : x, l ? 0 : y, l ? MAX_TEXTURE : w, l ? MAX_TEXTURE : h);
        if (error) {
            if (t->driver) ((struct slot *)t->driver)->resident = 0;
            t->resident = W3D_FALSE;
            sys->Permit(sys);
            return error;
        }
    }
    ((struct slot *)t->driver)->resident = 1;
    t->resident = W3D_TRUE;
    sys->Permit(sys);
    return W3D_SUCCESS;
}

static void unload(W3D_Context *c, W3D_Texture *t)
{
    struct slot *s = t ? t->driver : 0;
    sys->Forbid(sys);
    if (s && c->driver && !textureRelease(&((struct dctx*)c->driver)->e, s)) {
        t->resident = W3D_FALSE;
    }
    sys->Permit(sys);
}

#include "combine.h"

/* ---- state ---- */

/* The whole state block of the rasterizer from the context, before every draw call; the encoder sends it only when it changed */
static uint32_t use_state(W3D_Context *c, W3D_Texture *t, unsigned arrays)
{
    struct dctx *d = c->driver;
    uint32_t s[RTG3D_STATE_WORDS], st = c->state, flags = RTG3D_GOURAUD; /* flat shading: all vertices get the current colour */
    if (st & W3D_FOGGING) {
        uint32_t f[5];
        for (unsigned i = 0; i < 5; i++) f[i] = d->e.fog[i];
        f[0] = arrays && (st & W3D_FOG_COORD) && d->fog_factor_array ? 4 : d->fog_mode ? d->fog_mode : 1;
        if (f[0] == 4 && (!arrays || !(st & W3D_FOG_COORD) || !c->FogCoordPointer)) return W3D_UNSUPPORTEDFOG;
        if (f[0] == 4 && !(backend_caps & RTG3D_CAP_FOG_FACTOR)) return W3D_UNSUPPORTEDFOG;
        if (f[0] != 4 && arrays && (st & W3D_FOG_COORD) && c->FogCoordPointer) return W3D_UNSUPPORTEDFOG;
        enc_fog(&d->e, f);
    }
    struct slot *x = (st & W3D_TEXMAPPING) && t ? t->driver : 0;
    if ((st & W3D_TEXMAPPING) && t && !textureResident(x)) {
        unsigned error = upload(c, t, 0, 0, t->texwidth, t->texheight);
        if (error) { return error; }
        x = t->driver;
    }
    s[RTG3D_S_SCISSOR_X] = s[RTG3D_S_SCISSOR_Y] = 0;
    if (x) {
        uint32_t env = st & W3D_GLOBALTEXENV ? c->globaltexenvmode : x->env;
        flags |= RTG3D_TEXTURE;
        s[RTG3D_S_TEXTURE] = x->handle;
        s[RTG3D_S_ENV] = environment[env <= W3D_BLEND ? env : 0];
        s[RTG3D_S_ENV_COLOR] = st & W3D_GLOBALTEXENV ? argb(c->globaltexenvcolor[0], c->globaltexenvcolor[1],
                                   c->globaltexenvcolor[2], c->globaltexenvcolor[3]) : x->envcolor;
        s[RTG3D_S_FILTER] = x->filter; s[RTG3D_S_WRAP_U] = x->wrap_u; s[RTG3D_S_WRAP_V] = x->wrap_v;
    } else {
        s[RTG3D_S_TEXTURE] = s[RTG3D_S_ENV] = s[RTG3D_S_ENV_COLOR] = 0;
        s[RTG3D_S_FILTER] = s[RTG3D_S_WRAP_U] = s[RTG3D_S_WRAP_V] = 0;
    }
    if (arrays && (st & (W3D_MULTITEXTURE | W3D_TEXMAPPING)) == (W3D_MULTITEXTURE | W3D_TEXMAPPING)) {
        if (!x || !c->TexCoordPointer[0]) return W3D_ILLEGALINPUT;
        flags |= RTG3D_COMBINE;
        uint32_t params[RTG3D_COMBINE_WORDS];
        for (unsigned i = 0; i < RTG3D_COMBINE_WORDS; i++) params[i] = d->combine[i];
        if (rtg3dCombineUses(params, 3)) {
            W3D_Texture* t1 = c->CurrentTex[1];
            if (!t1 || !c->TexCoordPointer[1]) return W3D_ILLEGALINPUT;
            if (!textureResident(t1->driver)) {
                d->keep_texture = x;
                unsigned error = upload(c, t1, 0, 0, t1->texwidth, t1->texheight);
                d->keep_texture = 0;
                if (error) return error;
            }
            struct slot* x1 = t1->driver;
            params[0] = x1->handle; params[1] = x1->filter; params[2] = x1->wrap_u; params[3] = x1->wrap_v;
            flags |= RTG3D_TEXTURE1;
        }
        enc_combine(&d->e, params);
    }
    if (st & W3D_PERSPECTIVE) flags |= RTG3D_PERSPECTIVE;
    if ((st & W3D_ZBUFFER) && c->zbufferalloc) flags |= RTG3D_DEPTH_TEST | (st & W3D_ZBUFFERUPDATE ? RTG3D_DEPTH_WRITE : 0);
    if (st & W3D_ALPHATEST) flags |= RTG3D_ALPHA_TEST;
    if (st & W3D_BLENDING) flags |= RTG3D_BLEND_ENABLE;
    if (st & W3D_FOGGING) flags |= RTG3D_FOG;
    s[RTG3D_S_FLAGS] = flags;
    s[RTG3D_S_DEPTH_FUNC] = d->zfunc; s[RTG3D_S_ALPHA_FUNC] = d->afunc; s[RTG3D_S_ALPHA_REF] = d->aref;
    s[RTG3D_S_SRC_FACTOR] = d->src; s[RTG3D_S_DST_FACTOR] = d->dst; s[RTG3D_S_COLOR_MASK] = d->mask;
    s[RTG3D_S_SCISSOR_W] = RTG3D_MAX_WIDTH; s[RTG3D_S_SCISSOR_H] = RTG3D_MAX_HEIGHT;
    if (st & W3D_SCISSOR) {
        int32_t x0 = c->scissor.left, y0 = c->scissor.top, x1 = x0 + c->scissor.width, y1 = y0 + c->scissor.height;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > (int32_t)RTG3D_MAX_WIDTH) x1 = RTG3D_MAX_WIDTH;
        if (y1 > (int32_t)RTG3D_MAX_HEIGHT) y1 = RTG3D_MAX_HEIGHT;
        s[RTG3D_S_SCISSOR_X] = x0 < x1 ? x0 : 0; s[RTG3D_S_SCISSOR_Y] = y0 < y1 ? y0 : 0;
        s[RTG3D_S_SCISSOR_W] = x0 < x1 ? x1 - x0 : 0; s[RTG3D_S_SCISSOR_H] = y0 < y1 ? y1 - y0 : 0;
    }
    d->stencil[0] = !!((st & W3D_STENCILBUFFER) && c->stbufferalloc);
    enc_stencil(&d->e, d->stencil);
    enc_state(&d->e, s);
    return W3D_SUCCESS;
}

/* ---- vertices ---- */

/* Where the vertices of a draw call come from */
struct source {
    W3D_Context *c;
    const W3D_Vertex *v;        /* an array of vertices, or */
    W3D_Vertex **pv;            /* an array of pointers to them, or neither: the array pointers of the context */
    const void *index;          /* DrawElements */
    uint32_t index_type, base;
    float su, sv;               /* texel coordinates to 0..1 */
    uint32_t flat;              /* nonzero use: W3D_GOURAUD is off, every vertex has the current colour */
    int gouraud;
    float primitive_width;
    unsigned dual;
};
struct __attribute__((packed)) uf { float f; };   /* array pointers of the application need not be aligned */
struct __attribute__((packed)) ud { double f; };
static float ldf(const void *p) { return ((const struct uf *)p)->f; }
static float ldd(const void *p) { return (float)((const struct ud *)p)->f; }

static void fetch(const struct source *s, uint32_t i, struct vx *o)
{
    W3D_Context *c = s->c;
    if (s->v || s->pv) {
        const W3D_Vertex *v = s->v ? &s->v[i] : s->pv[i];
        /* W3D_Vertex: u, v in texels, w is the reciprocal of the homogeneous w (as MiniGL fills it) */
        *o = (struct vx){ v->x, v->y, (float)v->z, v->w, v->u * s->su, v->v * s->sv,
                          s->gouraud ? argb(v->color.r, v->color.g, v->color.b, v->color.a) : s->flat, 0, 0, 1, 1 };
        return;
    }
    i = !s->index ? s->base + i : s->index_type == W3D_INDEX_UBYTE ? ((const uint8_t *)s->index)[i] :
        s->index_type == W3D_INDEX_UWORD ? ((const uint16_t *)s->index)[i] : ((const uint32_t *)s->index)[i];
    const uint8_t *p = (const uint8_t *)c->VertexPointer + (int32_t)i * c->VPStride;
    if (c->VPMode == W3D_VERTEX_D_D_D) { o->x = ldd(p); o->y = ldd(p + 8); o->z = ldd(p + 16); }
    else { o->x = ldf(p); o->y = ldf(p + 4); o->z = c->VPMode == W3D_VERTEX_F_F_D ? ldd(p + 8) : ldf(p + 8); }
    o->fog_factor = 1;
    if ((c->state & W3D_FOG_COORD) && c->FogCoordPointer) {
        const uint8_t* f = (const uint8_t*)c->FogCoordPointer + (int32_t)i * (int32_t)c->FCPStride;
        o->fog_factor = c->FCPMode == W3D_FOGCOORD_DOUBLE ? ldd(f) : ldf(f);
    }
    o->u = o->v = 0; o->q = 1;
    if ((p = c->TexCoordPointer[0])) {
        p += (int32_t)i * c->TPStride[0];
        o->u = ldf(p) * s->su; o->v = ldf(p + c->TPVOffs[0]) * s->sv; o->q = ldf(p + c->TPWOffs[0]);
    }
    o->u1 = o->v1 = 0; o->q1 = 1;
    if (s->dual) {
        W3D_Texture* t = c->CurrentTex[1];
        p = (const uint8_t*)c->TexCoordPointer[1] + (int32_t)i * c->TPStride[1];
        float scale_u = c->TPFlags[1] & W3D_TEXCOORD_NORMALIZED ? 1 : 1.0f / t->texwidth;
        float scale_v = c->TPFlags[1] & W3D_TEXCOORD_NORMALIZED ? 1 : 1.0f / t->texheight;
        o->u1 = ldf(p) * scale_u; o->v1 = ldf(p + c->TPVOffs[1]) * scale_v; o->q1 = ldf(p + c->TPWOffs[1]);
    }
    o->argb = s->flat;
    if (s->gouraud && (p = c->ColorPointer)) {
        if (c->CPMode == (W3D_COLOR_FLOAT | W3D_CMODE_RGBA)) {
            p += (int32_t)i * c->CPStride;
            o->argb = argb(ldf(p), ldf(p+4), ldf(p+8), ldf(p+12));
            return;
        }
        float f[4] = { 1, 1, 1, 1 };
        uint32_t m = c->CPMode, n = m & (W3D_CMODE_RGB | W3D_CMODE_BGR) ? 3 : 4;
        p += (int32_t)i * c->CPStride;
        for (uint32_t k = 0; k < n; k++) f[k] = m & W3D_COLOR_UBYTE ? p[k] * (1 / 255.0f) : ldf(p + 4 * k);
        o->argb = m & (W3D_CMODE_BGR | W3D_CMODE_BGRA) ? argb(f[2], f[1], f[0], f[3]) :
                  m & W3D_CMODE_ARGB ? argb(f[1], f[2], f[3], f[0]) : argb(f[0], f[1], f[2], f[3]);
    }
}

static inline void putVertex(uint32_t *p, const struct vx *v, unsigned dual)
{
    enc_vertex(p, v->x, v->y, v->z, v->q, v->u, v->v, v->argb);
    union { float f; uint32_t u; } factor = { v->fog_factor };
    p[7] = enc_be(factor.u);
    if (dual) enc_vertex_dual(p, v->u1, v->v1, v->q1);
}

/* Reserve whole triangles, filling any remaining space in the current arena.
 * The encoder can flush before returning the pointer. No reservation spans a flush. */
static void triangleList(struct enc *e, const struct source *s, uint32_t n)
{
    unsigned stride = s->dual ? 11 : 8;
    unsigned i = 0;
    n -= n % 3;
    while (i < n) {
        unsigned room = (ENC_VERTICES * 8 - e->vertex_words) / stride;
        if (room < 3) room = ENC_VERTICES * 8 / stride;
        unsigned take = n-i < room ? n-i : room - room%3;
        uint32_t *p = enc_vertices(e, RTG3D_TRIANGLES, take);
        if (!p) return;
        unsigned end = i + take;
        do {
            struct vx v;
            fetch(s, i++, &v);
            putVertex(p, &v, s->dual);
            p += stride;
        } while (i < end);
    }
}

static inline void repeatVertex(uint32_t *dst, const uint32_t *src, unsigned dual)
{
    __builtin_memcpy(dst, src, 8*sizeof(*dst));
    if (dual) __builtin_memcpy(dst+8, src+8, 3*sizeof(*dst));
}

/* Preserve the triangle-list wire format, so neighbouring fans with the
 * same state can still share a DRAW. Reuse only within a single reservation.
 * The caller falls back to triangle-by-triangle expansion across splits. */
static void connectedList(struct enc *e, const struct source *s, uint32_t n, unsigned strip)
{
    unsigned stride = s->dual ? 11 : 8;
    uint32_t *p = enc_vertices(e, RTG3D_TRIANGLES, 3*(n-2));
    if (!p) return;
    for (unsigned i=0; i<n; i++) {
        if (i>=3) {
            const uint32_t *prev = p-3*stride;
            // Even strip triangles and all fans retain the previous anchor.
            unsigned reverse = strip && (i&1);
            repeatVertex(p, prev+(reverse ? 2*stride : 0), s->dual);
            repeatVertex(p+stride, prev+(reverse ? stride : 2*stride), s->dual);
            p += 2*stride;
        }
        struct vx v;
        fetch(s, i, &v);
        putVertex(p, &v, s->dual);
        p += stride;
    }
}

static void emit(struct enc *e, uint32_t type, const struct vx *const *v, uint32_t n)
{
    uint32_t *p = enc_vertices(e, type, n);
    unsigned dual = !!(e->state[0] & RTG3D_TEXTURE1);
    for (uint32_t i = 0; p && i < n; i++, p += dual ? 11 : 8) {
        putVertex(p, v[i], dual);
    }
}

static void triangle(W3D_Context *c, const struct vx *a, const struct vx *b, const struct vx *d)
{
    const struct vx *v[3] = { a, b, d };
    if (c->state & W3D_CULLFACE) {
        /* The rule of Warp3D.library for W3D_DrawTriangle (y grows downwards): positive is clockwise */
        float area = (b->x - a->x) * (d->y - a->y) - (b->y - a->y) * (d->x - a->x);
        if (c->FrontFaceOrder == W3D_CW ? area < 0 : area > 0) return;
    }
    emit(&((struct dctx *)c->driver)->e, RTG3D_TRIANGLES, v, 3);
}
static void expandedPrimitive(W3D_Context *c, const struct vx *a, const struct vx *b, float width)
{
    struct vx quad[6];
    if (!primitiveQuad(a, b, width, quad)) return;
    const struct vx *v[6] = { quad, quad+1, quad+2, quad+3, quad+4, quad+5 };
    emit(&((struct dctx *)c->driver)->e, RTG3D_TRIANGLES, v, 6); // Lines/points ignore face culling.
}

/*
 * All drawing ends here. Fans, strips, line strips and loops are taken apart
 * into lists: lists of one kind with one state merge into one DRAW command,
 * and culling is per triangle.
 * a fan sends each inner vertex three times and indices are resolved
 * here; the protocol has fans, strips and index arrays if the copying shows up
 * in a profile.
 */
static uint32_t draw(W3D_Context *c, W3D_Texture *t, uint32_t primitive, uint32_t n, struct source *s)
{
    struct dctx *d = c->driver;
    struct vx first, slots[3];
    int mine;
    uint32_t err = begin(c, &mine);
    if (err) return err;
    sys->Forbid(sys);
    struct w3d_profile *profile = driver_base->measuring ? &driver_base->stats : 0;
    uint32_t start = profile ? profileClock() : 0;
    uint32_t submitted = profile ? profile->submit_ticks : 0;
    err = use_state(c, t, !s->v && !s->pv);
    if (err) { sys->Permit(sys); end(c, mine); return err; }
    s->dual = !!(d->e.state[0] & RTG3D_TEXTURE1);
    if (!d->e.target_ok) { sys->Permit(sys); end(c, mine); return W3D_NOTVISIBLE; }
    s->c = c;
    s->gouraud = !!(c->state & W3D_GOURAUD);
    s->flat = d->color;
    if (!(c->state & W3D_TEXMAPPING)) t = 0;
    if (!s->v && !s->pv && (c->TPFlags[0] & W3D_TEXCOORD_NORMALIZED)) t = 0;
    s->su = t && t->texwidth ? 1.0f / t->texwidth : 1;
    s->sv = t && t->texheight ? 1.0f / t->texheight : 1;
    unsigned direct = backend_v71 && !(c->state & W3D_CULLFACE);
    unsigned fast = direct && primitive == W3D_PRIMITIVE_TRIANGLES;
    if (fast) {
        triangleList(&d->e, s, n);
    } else if (direct && n>=3 &&
               (primitive==W3D_PRIMITIVE_TRIFAN || primitive==W3D_PRIMITIVE_TRISTRIP) &&
               n-2 <= (ENC_VERTICES*8-d->e.vertex_words)/(s->dual ? 33 : 24)) {
        connectedList(&d->e, s, n, primitive==W3D_PRIMITIVE_TRISTRIP);
        fast=1;
    } else for (uint32_t i = 0; i < n; i++) {
        struct vx *v = slots + i%3;
        const struct vx *a = slots + (i%3+1)%3, *b = slots + (i%3+2)%3;
        fetch(s, i, v);
        switch (primitive) {
        case W3D_PRIMITIVE_TRIANGLES:
            if (i % 3 == 2) triangle(c, a, b, v);
            break;
        case W3D_PRIMITIVE_TRIFAN:
            if (i >= 2) triangle(c, &first, b, v);
            break;
        case W3D_PRIMITIVE_TRISTRIP: /* every second one is turned over: keep the winding for the culling */
            if (i >= 2) { if (i & 1) triangle(c, b, a, v); else triangle(c, a, b, v); }
            break;
        case W3D_PRIMITIVE_POINTS: {
            expandedPrimitive(c, v, 0, s->primitive_width ? s->primitive_width : 1);
            break;
        }
        case W3D_PRIMITIVE_LINES:
            if (i & 1) expandedPrimitive(c, b, v, s->primitive_width ? s->primitive_width : 1);
            break;
        default: /* line strip, line loop */
            if (i) expandedPrimitive(c, b, v, s->primitive_width ? s->primitive_width : 1);
            if (primitive == W3D_PRIMITIVE_LINELOOP && i && i == n - 1) expandedPrimitive(c, v, &first, s->primitive_width ? s->primitive_width : 1);
        }
        if (!i && (primitive == W3D_PRIMITIVE_TRIFAN || primitive == W3D_PRIMITIVE_LINELOOP))
            first = *v;
    }
    if (profile) {
        profile->draw_ticks += profileClock() - start;
        profile->nested_ticks += profile->submit_ticks - submitted;
        profile->calls++; profile->vertices += n; profile->small += n <= 6;
        profile->arrays += !s->v && !s->pv; profile->indexed += !!s->index;
        profile->lists += primitive == W3D_PRIMITIVE_TRIANGLES;
        profile->fast += fast; profile->dual += s->dual;
    }
    // Keep copied vertices pending. The encoder fences this arena before another
    // context queues work or mutates a texture, including LRU release/re-upload.
    sys->Permit(sys);
    end(c, mine);
    return err ? W3D_ILLEGALINPUT : W3D_SUCCESS;
}

/* ---- the vectors ---- */

#define IN(c, ...) do { LOG(__VA_ARGS__); if (!(c) || !(c)->driver) return W3D_ILLEGALINPUT; } while (0)

static uint32_t W3DHW_Version(struct Interface *self) { (void)self; LOG("Version\n"); return 5; }
static uint32_t W3DHW_GetDriverInfo(struct Interface *self, struct Library *gfx, uint32_t gfxversion)
{
    /* Warp3D matches drivers to boards by chip; a board it does not know is W3D_CHIP_UNKNOWN, so are we.
     * Without the card (or with another protocol) answer a chip nobody has: never selected. */
    uint32_t version;
    (void)self; (void)gfx;
    sys->Disable(sys);
    CARD(RTG3D_REG_QUERY) = RTG3D_QUERY_VERSION;
    version = CARD(RTG3D_REG_QUERY);
    CARD(RTG3D_REG_QUERY) = RTG3D_QUERY_CAPS;
    backend_caps = CARD(RTG3D_REG_QUERY);
    CARD(RTG3D_REG_QUERY) = 0x7100;
    backend_v71 = (backend_caps & RTG3D_CAP_GPU) && CARD(RTG3D_REG_QUERY) == 0x56334437;
    batches.skip_empty = backend_v71;
    CARD(RTG3D_REG_QUERY) = RTG3D_QUERY_CAPS;
    sys->Enable(sys);
    SAY("card id %lx, protocol %ld, GFX driver version %ld\n", L(CARD(0x100)), L(version), L(gfxversion));
    return CARD(0x100) == CARD_ID && version == RTG3D_VERSION ? W3D_CHIP_UNKNOWN : 0;
}
static uint32_t W3DHW_GetDestFmt(struct Interface *self) { (void)self; LOG("GetDestFmt\n"); return FORMATS; }
static const char *W3DHW_GetName(struct Interface *self) { (void)self; LOG("GetName\n"); return backend_v71 ? "AmiPi603 V3D 7.1" : "AmigaPPC RTG3D"; }
static uint32_t W3DHW_InitDriver(struct Interface *self) { (void)self; LOG("InitDriver\n"); return 0; }

static uint32_t W3DHW_Query(struct Interface *self, W3D_Context *c, uint32_t query, uint32_t destfmt)
{
    uint32_t r = W3D_NOT_SUPPORTED;
    if ((backend_caps & RTG3D_CAP_GPU) && !(backend_caps & RTG3D_CAP_ALPHA) &&
        (query == W3D_Q_ALPHATEST || query == W3D_Q_ALPHATESTMODES)) return W3D_NOT_SUPPORTED;
    if ((backend_caps & RTG3D_CAP_GPU) && !(backend_caps & RTG3D_CAP_ENV) &&
        (query == W3D_Q_ENV_DECAL || query == W3D_Q_ENV_BLEND)) return W3D_NOT_SUPPORTED;
    (void)self; (void)c; /* NULL from W3D_QueryDriver, and called before CreateContext */

    switch (query) {
    case W3D_Q_INTERPOLATED:
        r = (backend_caps & RTG3D_CAP_FOG_FACTOR) ? W3D_FULLY_SUPPORTED : W3D_NOT_SUPPORTED; break;
    case W3D_Q_FOGGING: case W3D_Q_LINEAR: case W3D_Q_EXPONENTIAL: case W3D_Q_S_EXPONENTIAL:
        r = (backend_caps & RTG3D_CAP_FOG) ? W3D_FULLY_SUPPORTED : W3D_NOT_SUPPORTED; break;
    case W3D_Q_MIPMAPPING: case W3D_Q_MMFILTER:
        r = (backend_caps & RTG3D_CAP_MIP) ? W3D_FULLY_SUPPORTED : W3D_NOT_SUPPORTED; break;
    case W3D_Q_MAXTEXWIDTH: case W3D_Q_MAXTEXHEIGHT: case W3D_Q_MAXTEXWIDTH_P: case W3D_Q_MAXTEXHEIGHT_P:
        r = MAX_TEXTURE; break;
    case W3D_Q_NUM_TMU: case W3D_Q_NUM_BLEND: r = backend_caps & RTG3D_CAP_MULTITEXTURE ? 2 : 1; break;
    case W3D_Q_ENV_COMBINE:
        r = backend_caps & RTG3D_CAP_MULTITEXTURE ? W3D_PARTIALLY_SUPPORTED : W3D_NOT_SUPPORTED; break;
    case W3D_Q_ENV_CROSSBAR:
        r = backend_caps & RTG3D_CAP_MULTITEXTURE ? W3D_FULLY_SUPPORTED : W3D_NOT_SUPPORTED; break;
    case W3D_Q_STENCILBUFFER: case W3D_Q_STENCIL_MASK: case W3D_Q_STENCIL_FUNC:
    case W3D_Q_STENCIL_SFAIL: case W3D_Q_STENCIL_DPFAIL: case W3D_Q_STENCIL_DPPASS: case W3D_Q_STENCIL_WRMASK:
        r = backend_caps & RTG3D_CAP_STENCIL ? W3D_FULLY_SUPPORTED : W3D_NOT_SUPPORTED; break;
    case W3D_Q_MAXANISOTROPY: r = 1; break;
    case W3D_Q_DEPTH_FORMATS: r = W3D_ZFLOAT32_SNONE_BIT; break;
    case W3D_Q_DEPTH_FORMAT: r = W3D_ZFLOAT32_SNONE; break;
    case W3D_Q_DRAW_POINT: case W3D_Q_DRAW_LINE: case W3D_Q_DRAW_TRIANGLE:
    case W3D_Q_TEXMAPPING: case W3D_Q_BILINEARFILTER: case W3D_Q_LINEAR_REPEAT: case W3D_Q_LINEAR_CLAMP_LAST:
    case W3D_Q_PERSPECTIVE: case W3D_Q_PERSP_REPEAT: case W3D_Q_PERSP_CLAMP_LAST:
    case W3D_Q_ENV_REPLACE: case W3D_Q_ENV_DECAL: case W3D_Q_ENV_MODULATE: case W3D_Q_ENV_BLEND:
    case W3D_Q_WRAP_ASYM: case W3D_Q_FLATSHADING: case W3D_Q_GOURAUDSHADING:
    case W3D_Q_ZBUFFER: case W3D_Q_ZBUFFERUPDATE: case W3D_Q_ZCOMPAREMODES:
    case W3D_Q_ALPHATEST: case W3D_Q_ALPHATESTMODES: case W3D_Q_BLENDING: case W3D_Q_ONE_ONE:
    case W3D_Q_SCISSOR: case W3D_Q_RECTTEXTURES: case W3D_Q_MASKING:
    case W3D_Q_DRAW_POINT_FX: case W3D_Q_DRAW_LINE_FX: case W3D_Q_DRAW_POINT_TEX: case W3D_Q_DRAW_LINE_TEX:
    case W3D_Q_DRAW_POINT_X: case W3D_Q_DRAW_LINE_X:
    case W3D_Q_CULLFACE:
        r = W3D_FULLY_SUPPORTED; break;
    case W3D_Q_SRCFACTORS: case W3D_Q_DESTFACTORS: /* not the four constant-colour factors */
        r = W3D_PARTIALLY_SUPPORTED; break;
    }
    LOG("Query %ld fmt %lx -> %ld\n", L(query), L(destfmt), L(r));
    return r;
}
static uint32_t W3DHW_GetTexFmtInfo(struct Interface *self, W3D_Context *c, uint32_t texfmt, uint32_t destfmt)
{
    uint32_t kind = texfmt < 15 ? texture_format[texfmt] : 0;
    (void)self; (void)c;
    LOG("GetTexFmtInfo %ld fmt %lx\n", L(texfmt), L(destfmt));
    return !kind ? W3D_TEXFMT_UNSUPPORTED : kind & 0x80 ? W3D_TEXFMT_SUPPORTED : W3D_TEXFMT_SUPPORTED | W3D_TEXFMT_FAST;
}

static uint32_t W3DHW_CreateContext(struct Interface *self, W3D_Context *c)
{
    /* Locked like the video memory of the card: the ARM side reads these pages */
    static const struct TagItem locked[] = {
        {AVT_Type,MEMF_SHARED},{AVT_ClearWithValue,0},{AVT_Alignment,4096},{AVT_Lock,1},{TAG_END,0}};
    (void)self;
    uint8_t *block = sys->AllocVecTagList(sys, ENC_ARENA_BYTES + sizeof(struct dctx), locked);
    LOG("CreateContext ctx %lx bitmap %lx %ldx%ld format %lx row %ld yoffset %ld drivertype %ld\n", L(c),
        L(c->drawregion), L(c->width), L(c->height), L(c->format), L(c->bprow), L(c->yoffset), L(c->drivertype));
    if (!block) return W3D_NOMEMORY;
    struct dctx *d = (struct dctx *)(block + ENC_ARENA_BYTES);
    enc_init(&d->e, block, (uint32_t)block, submit);
    d->e.batch = &batches;
    d->zfunc = RTG3D_LESS; d->afunc = RTG3D_ALWAYS; d->src = RTG3D_ONE; d->dst = RTG3D_ZERO;
    rtg3dCombineDefault(d->combine);
    d->stencil[1]=RTG3D_ALWAYS;d->stencil[3]=d->stencil[4]=255;
    d->stencil[5]=d->stencil[6]=d->stencil[7]=1;
    d->mask = 15; d->color = 0xffffffff;
    c->driver = d;
    c->supportedfmt = FORMATS;      /* Warp3D refuses other bitmaps with W3D_UNSUPPORTEDFMT */
    c->zbufferalloc = c->stbufferalloc = W3D_FALSE;
    /* We register as chip "unknown", which Warp3D files under CPU drivers; its GFX driver sets
     * HWlocked only for hardware contexts (the stock drivers set this field too). */
    c->drivertype = W3D_DRIVER_3DHW;
    return W3D_SUCCESS;
}
static uint32_t W3DHW_DestroyContext(struct Interface *self, W3D_Context *c)
{
    (void)self;
    IN(c, "DestroyContext ctx %lx\n", L(c));
    struct dctx *d = c->driver;
    enc_finish(&d->e);
    if (d->e.errors || W3D_LOG)
        SAY("context %lx: %ld submissions, %ld failed commands, first status %lx (command %ld)\n", L(c),
            L(d->e.submits), L(d->e.errors), L(d->e.first_error), L(d->e.first_error_op));
    if (d->w3d) sys->DropInterface(sys, (struct Interface *)d->w3d);
    if (d->w3dbase) sys->CloseLibrary(sys, d->w3dbase);
    c->driver = 0;
    sys->FreeVec(sys, (uint8_t *)d - ENC_ARENA_BYTES);
    return W3D_SUCCESS;
}

/* FLUSH waits for GPU completion and copyback before Warp3D releases/readbacks the bitmap. */
static uint32_t flush(W3D_Context *c)
{
    return enc_finish(&((struct dctx *)c->driver)->e) ? W3D_ILLEGALINPUT : W3D_SUCCESS;
}
static uint32_t W3DHW_WaitIdle(struct Interface *self, W3D_Context *c) { (void)self; IN(c, "WaitIdle\n"); return flush(c); }
static uint32_t W3DHW_CheckIdle(struct Interface *self, W3D_Context *c) { (void)self; IN(c, "CheckIdle\n"); return flush(c); }
static uint32_t W3DHW_FlushFrame(struct Interface *self, W3D_Context *c) { (void)self; IN(c, "FlushFrame\n"); return flush(c); }
static uint32_t W3DHW_LockHardware(struct Interface *self, W3D_Context *c)
{
    (void)self;
    IN(c, "LockHardware memory %lx base %lx\n", L(c->drawmem), L(c->vmembase));
    uint32_t error = flush(c);
    if (error) return error;
    return retarget(c); /* an error makes Warp3D unlock the bitmap again and return it */
}
static uint32_t W3DHW_UnLockHardware(struct Interface *self, W3D_Context *c) { (void)self; IN(c, "UnLockHardware\n"); return flush(c); }
static uint32_t W3DHW_SetDrawRegion(struct Interface *self, W3D_Context *c)
{
    (void)self;
    IN(c, "SetDrawRegion bitmap %lx %ldx%ld format %lx yoffset %ld\n", L(c->drawregion), L(c->width), L(c->height), L(c->format), L(c->yoffset));
    uint32_t error = flush(c);
    if (error) return error;
    /* Unlocked, the address comes with the next lock. Locked, only yoffset can have changed. */
    if (c->HWlocked) retarget(c);
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetScissor(struct Interface *self, W3D_Context *c, W3D_Scissor *s)
{
    (void)self; (void)s; /* already in ctx->scissor, read at the next draw */
    IN(c, "SetScissor %ld,%ld %ldx%ld\n", L(c->scissor.left), L(c->scissor.top), L(c->scissor.width), L(c->scissor.height));
    return W3D_SUCCESS;
}
static uint32_t W3DHW_Hint(struct Interface *self, W3D_Context *c, uint32_t mode, uint32_t quality)
{
    (void)self; (void)c; LOG("Hint %ld %ld\n", L(mode), L(quality)); return W3D_SUCCESS;
}

/* Depth lives on the ARM side, one float per pixel of the target, 1.0 after a change of target */
static uint32_t W3DHW_AllocZBuffer(struct Interface *self, W3D_Context *c)
{
    (void)self; IN(c, "AllocZBuffer\n"); c->zbufferalloc = W3D_TRUE; return W3D_SUCCESS;
}
static uint32_t W3DHW_FreeZBuffer(struct Interface *self, W3D_Context *c)
{
    (void)self; IN(c, "FreeZBuffer\n"); c->zbufferalloc = W3D_FALSE; return W3D_SUCCESS;
}
/* Clears take the rectangle Warp3D keeps in ctx->scissor (the whole region unless the application set one) */
static uint32_t clear(W3D_Context *c, uint32_t flags, uint32_t colour, float depth)
{
    struct dctx *d = c->driver;
    int mine;
    int32_t x = c->scissor.left, y = c->scissor.top, w = c->scissor.width, h = c->scissor.height;
    uint32_t err = begin(c, &mine);
    if (err) return err;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w > (int32_t)RTG3D_MAX_WIDTH) w = RTG3D_MAX_WIDTH;
    if (h > (int32_t)RTG3D_MAX_HEIGHT) h = RTG3D_MAX_HEIGHT;
    if (flags && w > 0 && h > 0 && x <= (int32_t)RTG3D_MAX_WIDTH && y <= (int32_t)RTG3D_MAX_HEIGHT)
        enc_clear(&d->e, flags, x, y, w, h, colour, depth);
    err = d->e.target_ok ? W3D_SUCCESS : W3D_NOTVISIBLE;
    end(c, mine);
    return err;
}
static uint32_t W3DHW_ClearZBuffer(struct Interface *self, W3D_Context *c, W3D_Double *z)
{
    (void)self; IN(c, "ClearZBuffer\n");
    return clear(c, RTG3D_CLEAR_DEPTH, 0, z ? (float)*z : 0);
}
static uint32_t W3DHW_ClearDrawRegion(struct Interface *self, W3D_Context *c, uint32_t colour)
{
    (void)self; IN(c, "ClearDrawRegion %lx\n", L(colour));
    return clear(c, RTG3D_CLEAR_COLOR, colour, 0);
}
#include "stencil.h"

static uint32_t W3DHW_ClearBuffers(struct Interface *self, W3D_Context *c, W3D_Color *colour, W3D_Double *z, uint32_t *stencil)
{
    if (stencil && c->stbufferalloc) {
        unsigned error = W3DHW_ClearStencilBuffer(self, c, stencil);
        if (error) return error;
    }
    IN(c, "ClearBuffers colour %lx depth %lx stencil %lx\n", L(colour), L(z), L(stencil));
    return clear(c, (colour ? RTG3D_CLEAR_COLOR : 0) | (z && c->zbufferalloc ? RTG3D_CLEAR_DEPTH : 0),
                 colour ? argb(colour->r, colour->g, colour->b, colour->a) : 0, z ? (float)*z : 0);
}

static uint32_t W3DHW_SetState(struct Interface *self, W3D_Context *c, uint32_t state, uint32_t action)
{
    /* Warp3D keeps ctx->state and sets the bit when this returns 0; it is read at the next draw */
    const uint32_t have = W3D_GLOBALTEXENV | W3D_AUTOCLIP | W3D_TEXMAPPING | W3D_PERSPECTIVE | W3D_GOURAUD | W3D_ZBUFFER |
        W3D_ZBUFFERUPDATE | W3D_BLENDING | W3D_ALPHATEST | W3D_SCISSOR | W3D_CULLFACE | W3D_FOG_COORD | W3D_FOGGING | W3D_MULTITEXTURE | W3D_STENCILBUFFER;
    (void)self;
    IN(c, "SetState %lx %s\n", L(state), action == W3D_ENABLE ? "on" : "off");
    if (action == W3D_ENABLE && (state & W3D_STENCILBUFFER) && !(backend_caps & RTG3D_CAP_STENCIL)) return W3D_UNSUPPORTEDSTATE;
    if (action == W3D_ENABLE && (state & W3D_MULTITEXTURE) && !(backend_caps & RTG3D_CAP_MULTITEXTURE)) return W3D_UNSUPPORTEDSTATE;
    if (action == W3D_ENABLE && (state & W3D_FOGGING) && !(backend_caps & RTG3D_CAP_FOG)) return W3D_UNSUPPORTEDSTATE;
    return action == W3D_ENABLE && (state & ~have) ? W3D_UNSUPPORTEDSTATE : W3D_SUCCESS;
}
static uint32_t W3DHW_SetAlphaMode(struct Interface *self, W3D_Context *c, uint32_t mode, W3D_Float *ref)
{
    (void)self; IN(c, "SetAlphaMode %ld\n", L(mode));
    if (mode < 1 || mode > 8) return W3D_UNSUPPORTEDATEST;
    if ((backend_caps & RTG3D_CAP_GPU) && !(backend_caps & RTG3D_CAP_ALPHA) && compare[mode] != RTG3D_ALWAYS) return W3D_UNSUPPORTEDATEST;
    struct dctx *d = c->driver;
    d->afunc = compare[mode]; d->aref = ref ? channel(*ref) : 0;
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetBlendMode(struct Interface *self, W3D_Context *c, uint32_t src, uint32_t dst)
{
    (void)self; IN(c, "SetBlendMode %ld %ld\n", L(src), L(dst));
    if (src < 1 || src > 11 || dst < 1 || dst > 11) return W3D_UNSUPPORTEDBLEND; /* 12..15: constant colour */
    struct dctx *d = c->driver;
    d->src = factor[src]; d->dst = factor[dst];
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetZCompareMode(struct Interface *self, W3D_Context *c, uint32_t mode)
{
    (void)self; IN(c, "SetZCompareMode %ld\n", L(mode));
    if (mode < 1 || mode > 8) return W3D_UNSUPPORTEDZCMP;
    ((struct dctx *)c->driver)->zfunc = compare[mode];
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetColorMask(struct Interface *self, W3D_Context *c, int r, int g, int b, int a)
{
    (void)self; IN(c, "SetColorMask %ld %ld %ld %ld\n", L(r), L(g), L(b), L(a));
    ((struct dctx *)c->driver)->mask = (r ? RTG3D_MASK_R : 0) | (g ? RTG3D_MASK_G : 0) | (b ? RTG3D_MASK_B : 0) | (a ? RTG3D_MASK_A : 0);
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetCurrentColor(struct Interface *self, W3D_Context *c, W3D_Color *colour)
{
    (void)self; IN(c, "SetCurrentColor\n");
    if (colour) ((struct dctx *)c->driver)->color = argb(colour->r, colour->g, colour->b, colour->a);
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetCurrentPen(struct Interface *self, W3D_Context *c, uint32_t pen)
{
    (void)self; (void)c; LOG("SetCurrentPen %ld\n", L(pen)); return W3D_SUCCESS; /* palette screens only; CreateContext calls it */
}

static uint32_t updateTexImageLocked(struct Interface *self, W3D_Context *c, W3D_Texture *t, int first, int last)
{
    (void)self;
    IN(c, "UpdateTexImage tex %lx format %ld %ldx%ld levels %ld..%ld\n", L(t), L(t ? t->texfmtsrc : 0),
       L(t ? t->texwidth : 0), L(t ? t->texheight : 0), L(first), L(last));
    if (!t) return W3D_ILLEGALINPUT;
    /* Warp3D passes the last level of the size even when the texture has no mipmaps (seen on hardware: 2x1 texture,
     * AllocTexObj failed with ILLEGALINPUT when this was rejected): clamp, do not refuse */
    if (first < 0 || (unsigned)first > mipLast(t)) return W3D_ILLEGALINPUT;
    if (last < first || (unsigned)last > mipLast(t)) last = mipLast(t);
    if (!(backend_caps & RTG3D_CAP_MIP)) return first > 0 ? W3D_NOMIPMAPS : upload(c,t,0,0,t->texwidth,t->texheight);
    if (!textureResident(t->driver)) return upload(c,t,0,0,t->texwidth,t->texheight);
    for (int l = first; l <= last; l++) {
        uint32_t error = uploadLevel(c,t,l,0,0,MAX_TEXTURE,MAX_TEXTURE);
        if (error) return error;
    }
    return W3D_SUCCESS;
}
static uint32_t W3DHW_UpdateTexImage(struct Interface* self, W3D_Context* c, W3D_Texture* t, int first, int last)
{
    sys->Forbid(sys);
    uint32_t error = updateTexImageLocked(self,c,t,first,last);
    sys->Permit(sys);
    return error;
}
static uint32_t W3DHW_UpdateTexSubImage(struct Interface *self, W3D_Context *c, W3D_Texture *t, int first, int last,
                                        W3D_Scissor *rect)
{
    /* Not the public prototype: Warp3D has copied the pixels into its image and passes the damaged rectangle (r8) */
    (void)self; (void)last;
    IN(c, "UpdateTexSubImage tex %lx level %ld rect %lx\n", L(t), L(first), L(rect));
    if (!t) return W3D_ILLEGALINPUT;
    /* Warp3D passes the last level of the size even when the texture has no mipmaps (seen on hardware: 2x1 texture,
     * AllocTexObj failed with ILLEGALINPUT when this was rejected): clamp, do not refuse */
    if (first < 0 || (unsigned)first > mipLast(t)) return W3D_ILLEGALINPUT;
    if (last < first || (unsigned)last > mipLast(t)) last = mipLast(t);
    if (first || last) return W3DHW_UpdateTexImage(self,c,t,first,last);
    if (!rect || rect->left < 0 || rect->top < 0 || rect->width <= 0 || rect->height <= 0)
        return upload(c, t, 0, 0, t->texwidth, t->texheight);
    return upload(c, t, rect->left, rect->top, rect->width, rect->height);
}
static uint32_t W3DHW_UploadTexture(struct Interface *self, W3D_Context *c, W3D_Texture *t)
{
    (void)self; IN(c, "UploadTexture tex %lx\n", L(t));
    if (!t) return W3D_ILLEGALINPUT;
    return textureResident(t->driver) ? W3D_SUCCESS : upload(c, t, 0, 0, t->texwidth, t->texheight);
}
static uint32_t W3DHW_ReleaseTexture(struct Interface *self, W3D_Context *c, W3D_Texture *t)
{
    (void)self; IN(c, "ReleaseTexture tex %lx\n", L(t));
    unload(c, t); /* comes back with the next draw or UploadTexture */
    return W3D_SUCCESS;
}
static uint32_t W3DHW_FreeTexObj(struct Interface *self, W3D_Context *c, W3D_Texture *t)
{
    /* Only what is ours: Warp3D unlinks and frees the object itself */
    (void)self; IN(c, "FreeTexObj tex %lx\n", L(t));
    unload(c, t);
    if (t && t->driver) {
        struct slot* s = t->driver;
        sys->Forbid(sys);
        /* A failed fence must retain its descriptor, never leave a dangling cache key. */
        if (!textureRelease(&((struct dctx*)c->driver)->e, s)) { sys->FreeVec(sys,s); t->driver = 0; }
        sys->Permit(sys);
    }
    return W3D_SUCCESS;
}
static uint32_t W3DHW_BindTexture(struct Interface *self, W3D_Context *c, uint32_t unit, W3D_Texture *t)
{
    (void)self; (void)c; LOG("BindTexture unit %ld tex %lx\n", L(unit), L(t)); /* ctx->CurrentTex[], read by DrawArray */
    return unit >= W3D_MAX_TMU || (t && unit >= (backend_caps & RTG3D_CAP_MULTITEXTURE ? 2u : 1u)) ? W3D_ILLEGALINPUT : W3D_SUCCESS;
}
static uint32_t W3DHW_SetFilter(struct Interface *self, W3D_Context *c, W3D_Texture *t, uint32_t min, uint32_t mag)
{
    (void)self; IN(c, "SetFilter tex %lx min %ld mag %ld\n", L(t), L(min), L(mag));
    if (!t || !t->driver) return W3D_ILLEGALINPUT;
    if (min < W3D_NEAREST || min > W3D_LINEAR_MIP_LINEAR || mag < W3D_NEAREST || mag > W3D_LINEAR) return W3D_ILLEGALINPUT;
    if (!(backend_caps & RTG3D_CAP_MIP)) {
        if (min > W3D_LINEAR) return W3D_UNSUPPORTEDFILTER;
        ((struct slot *)t->driver)->filter = mag == W3D_LINEAR;
        return W3D_SUCCESS;
    }
    unsigned mip = min > W3D_LINEAR ? ((min == W3D_NEAREST_MIP_LINEAR || min == W3D_LINEAR_MIP_LINEAR) ? 2 : 1) : 0;
    unsigned linear = min == W3D_LINEAR || min == W3D_LINEAR_MIP_NEAREST || min == W3D_LINEAR_MIP_LINEAR;
    ((struct slot *)t->driver)->filter = 16 | (mag == W3D_LINEAR) | (linear << 1) | ((t->mipmap ? mip : 0) << 2);
    return mip && !t->mipmap ? W3D_WARNING : W3D_SUCCESS;
}
static uint32_t W3DHW_SetTexEnv(struct Interface *self, W3D_Context *c, W3D_Texture *t, uint32_t env, W3D_Color *colour)
{
    (void)self; IN(c, "SetTexEnv tex %lx env %ld\n", L(t), L(env));
    if (env < W3D_REPLACE || env > W3D_BLEND) return W3D_UNSUPPORTEDTEXENV;
    if ((backend_caps & RTG3D_CAP_GPU) && !(backend_caps & RTG3D_CAP_ENV) && environment[env] > RTG3D_MODULATE) return W3D_UNSUPPORTEDTEXENV;
    if (c->state & W3D_GLOBALTEXENV) return W3D_SUCCESS; /* Warp3D stored it in the context */
    if (!t || !t->driver) return W3D_ILLEGALINPUT;
    struct slot *s = t->driver;
    s->env = env;
    if (colour) s->envcolor = argb(colour->r, colour->g, colour->b, colour->a);
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetWrapMode(struct Interface *self, W3D_Context *c, W3D_Texture *t, uint32_t u, uint32_t v, W3D_Color *border)
{
    (void)self; (void)border; IN(c, "SetWrapMode tex %lx %ld %ld\n", L(t), L(u), L(v));
    if (!t || !t->driver) return W3D_ILLEGALINPUT;
    if (u < W3D_REPEAT || u > W3D_CLAMP_LAST || v < W3D_REPEAT || v > W3D_CLAMP_LAST) return W3D_UNSUPPORTEDWRAPMODE;
    struct slot *s = t->driver;
    s->wrap_u = u == W3D_REPEAT ? RTG3D_REPEAT : RTG3D_CLAMP;
    s->wrap_v = v == W3D_REPEAT ? RTG3D_REPEAT : RTG3D_CLAMP;
    return W3D_SUCCESS;
}

static uint32_t W3DHW_DrawTriangle(struct Interface *self, W3D_Context *c, W3D_Triangle *p)
{
    (void)self; IN(c, "DrawTriangle tex %lx\n", L(p ? p->tex : 0));
    return draw(c, p->tex, W3D_PRIMITIVE_TRIANGLES, 3, &(struct source){ .v = &p->v1 });
}
static uint32_t W3DHW_DrawTriangleV(struct Interface *self, W3D_Context *c, W3D_TriangleV *p)
{
    (void)self; IN(c, "DrawTriangleV tex %lx\n", L(p ? p->tex : 0));
    return draw(c, p->tex, W3D_PRIMITIVE_TRIANGLES, 3, &(struct source){ .pv = &p->v1 });
}
static uint32_t W3DHW_DrawTriFan(struct Interface *self, W3D_Context *c, W3D_Triangles *p)
{
    (void)self; IN(c, "DrawTriFan %ld tex %lx\n", L(p->vertexcount), L(p->tex));
    return draw(c, p->tex, W3D_PRIMITIVE_TRIFAN, p->vertexcount, &(struct source){ .v = p->v });
}
static uint32_t W3DHW_DrawTriStrip(struct Interface *self, W3D_Context *c, W3D_Triangles *p)
{
    (void)self; IN(c, "DrawTriStrip %ld tex %lx\n", L(p->vertexcount), L(p->tex));
    return draw(c, p->tex, W3D_PRIMITIVE_TRISTRIP, p->vertexcount, &(struct source){ .v = p->v });
}
static uint32_t W3DHW_DrawTriFanV(struct Interface *self, W3D_Context *c, W3D_TrianglesV *p)
{
    (void)self; IN(c, "DrawTriFanV %ld tex %lx\n", L(p->vertexcount), L(p->tex));
    return draw(c, p->tex, W3D_PRIMITIVE_TRIFAN, p->vertexcount, &(struct source){ .pv = p->v });
}
static uint32_t W3DHW_DrawTriStripV(struct Interface *self, W3D_Context *c, W3D_TrianglesV *p)
{
    (void)self; IN(c, "DrawTriStripV %ld tex %lx\n", L(p->vertexcount), L(p->tex));
    return draw(c, p->tex, W3D_PRIMITIVE_TRISTRIP, p->vertexcount, &(struct source){ .pv = p->v });
}
static uint32_t W3DHW_DrawLine(struct Interface *self, W3D_Context *c, W3D_Line *p)
{
    (void)self; IN(c, "DrawLine tex %lx\n", L(p->tex));
    if (p->st_enable) return W3D_UNSUPPORTEDSTATE;
    if (!(p->linewidth > 0 && p->linewidth <= 64)) return W3D_ILLEGALINPUT;
    return draw(c, p->tex, W3D_PRIMITIVE_LINES, 2, &(struct source){ .v = &p->v1, .primitive_width = p->linewidth });
}
static uint32_t W3DHW_DrawPoint(struct Interface *self, W3D_Context *c, W3D_Point *p)
{
    (void)self; IN(c, "DrawPoint tex %lx\n", L(p->tex));
    if (!(p->pointsize > 0 && p->pointsize <= 64)) return W3D_ILLEGALINPUT;
    return draw(c, p->tex, W3D_PRIMITIVE_POINTS, 1, &(struct source){ .v = &p->v1, .primitive_width = p->pointsize });
}
static uint32_t W3DHW_DrawLineStrip(struct Interface *self, W3D_Context *c, W3D_Lines *p)
{
    (void)self; IN(c, "DrawLineStrip %ld tex %lx\n", L(p->vertexcount), L(p->tex));
    if (p->st_enable) return W3D_UNSUPPORTEDSTATE;
    if (!(p->linewidth > 0 && p->linewidth <= 64)) return W3D_ILLEGALINPUT;
    return draw(c, p->tex, W3D_PRIMITIVE_LINESTRIP, p->vertexcount, &(struct source){ .v = p->v, .primitive_width = p->linewidth });
}
static uint32_t W3DHW_DrawLineLoop(struct Interface *self, W3D_Context *c, W3D_Lines *p)
{
    (void)self; IN(c, "DrawLineLoop %ld tex %lx\n", L(p->vertexcount), L(p->tex));
    if (p->st_enable) return W3D_UNSUPPORTEDSTATE;
    if (!(p->linewidth > 0 && p->linewidth <= 64)) return W3D_ILLEGALINPUT;
    return draw(c, p->tex, W3D_PRIMITIVE_LINELOOP, p->vertexcount, &(struct source){ .v = p->v, .primitive_width = p->linewidth });
}

/* Array pointers: Warp3D has stored them in the context before the call; the argument registers of
 * TexCoordPointer and of the flags of ColorPointer are not the public ones and are not used. */
static uint32_t W3DHW_VertexPointer(struct Interface *self, W3D_Context *c)
{
    (void)self; IN(c, "VertexPointer %lx stride %ld mode %ld\n", L(c->VertexPointer), L(c->VPStride), L(c->VPMode));
    return !c->VertexPointer || c->VPMode <= W3D_VERTEX_D_D_D ? W3D_SUCCESS : W3D_ILLEGALINPUT;
}
static uint32_t W3DHW_TexCoordPointer(struct Interface *self, W3D_Context *c, uint32_t unused)
{
    // The library has stored all pointer metadata. r5 is not a reliable public unit argument.
    // Describing unused sets never enables them; DrawArray reads only active units 0/1.
    (void)self; (void)unused; IN(c, "TexCoordPointer %lx stride %ld v %ld w %ld flags %lx\n",
        L(c->TexCoordPointer[0]), L(c->TPStride[0]), L(c->TPVOffs[0]), L(c->TPWOffs[0]), L(c->TPFlags[0]));
    return W3D_SUCCESS;
}
static uint32_t W3DHW_ColorPointer(struct Interface *self, W3D_Context *c)
{
    (void)self; IN(c, "ColorPointer %lx stride %ld mode %lx\n", L(c->ColorPointer), L(c->CPStride), L(c->CPMode));
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SecondaryColorPointer(struct Interface *self, W3D_Context *c)
{
    (void)self; (void)c; LOG("SecondaryColorPointer (specular is not drawn)\n"); return W3D_SUCCESS;
}
static uint32_t W3DHW_FogCoordPointer(struct Interface *self, W3D_Context *c)
{
    (void)self;
    if (!c || !c->driver) return W3D_ILLEGALINPUT;
    if (c->FogCoordPointer && (c->FCPMode > W3D_FOGCOORD_DOUBLE || c->FCPFlags)) return W3D_ILLEGALINPUT;
    ((struct dctx*)c->driver)->fog_factor_array = 0;
    return W3D_SUCCESS;
}
static uint32_t W3DHW_InterleavedArray(struct Interface *self, W3D_Context *c, uint8_t *p, int stride, uint32_t format, uint32_t flags)
{
    /* x, y, z floats, then in this order: fog, colour, secondary colour, texture coordinate sets (u, v, w) */
    uint32_t at = 12;
    (void)self; IN(c, "InterleavedArray %lx stride %ld format %lx flags %lx\n", L(p), L(stride), L(format), L(flags));
    c->VertexPointer = p; c->VPStride = stride; c->VPMode = W3D_VERTEX_F_F_F; c->VPFlags = 0;
    c->FogCoordPointer = 0;
    ((struct dctx*)c->driver)->fog_factor_array = !!(format & W3D_VFORMAT_FOG_FACTOR);
    c->ColorPointer = 0; c->TexCoordPointer[0] = c->TexCoordPointer[1] = 0;
    if (!p) return W3D_SUCCESS;
    if (format & (W3D_VFORMAT_FOG | W3D_VFORMAT_FOG_FACTOR)) {
        c->FogCoordPointer = p + at; c->FCPStride = stride; c->FCPMode = W3D_FOGCOORD_FLOAT; c->FCPFlags = 0; at += 4;
    }
    if (format & (W3D_VFORMAT_COLOR | W3D_VFORMAT_PACK_COLOR)) {
        c->ColorPointer = p + at; c->CPStride = stride; c->CPFlags = 0;
        /* packed is 0xrrggbbaa: bytes r, g, b, a on this CPU */
        c->CPMode = (format & W3D_VFORMAT_COLOR ? W3D_COLOR_FLOAT : W3D_COLOR_UBYTE) | W3D_CMODE_RGBA;
        at += format & W3D_VFORMAT_COLOR ? 16 : 4;
    }
    if (format & (W3D_VFORMAT_SCOLOR | W3D_VFORMAT_PACK_SCOLOR)) at += format & W3D_VFORMAT_SCOLOR ? 16 : 4;
    /* Sets for units 2..15 come after ours and are not read: MiniGL always describes its whole
       vertex (GLQuake: format 0xEB, three sets), also when it draws with one or two textures. */
    for (unsigned unit = 0; unit < 2; unit++) {
        if (format & (W3D_VFORMAT_TCOORD_0 << unit)) {
            c->TexCoordPointer[unit] = p + at; c->TPStride[unit] = stride;
            c->TPVOffs[unit] = 4; c->TPWOffs[unit] = 8; c->TPFlags[unit] = flags; at += 12;
        }
    }
    return W3D_SUCCESS;
}
static uint32_t W3DHW_DrawArray(struct Interface *self, W3D_Context *c, uint32_t primitive, uint32_t base, uint32_t count)
{
    (void)self; IN(c, "DrawArray primitive %ld base %ld count %ld tex %lx\n", L(primitive), L(base), L(count), L(c->CurrentTex[0]));
    if (!c->VertexPointer || primitive > W3D_PRIMITIVE_LINESTRIP) return W3D_ILLEGALINPUT;
    return draw(c, c->CurrentTex[0], primitive, count, &(struct source){ .base = base });
}
static uint32_t W3DHW_DrawElements(struct Interface *self, W3D_Context *c, uint32_t primitive, uint32_t type, uint32_t count, void *indices)
{
    (void)self; IN(c, "DrawElements primitive %ld type %ld count %ld tex %lx\n", L(primitive), L(type), L(count), L(c->CurrentTex[0]));
    if (!c->VertexPointer || !indices || primitive > W3D_PRIMITIVE_LINESTRIP || type > W3D_INDEX_ULONG) return W3D_ILLEGALINPUT;
    return draw(c, c->CurrentTex[0], primitive, count, &(struct source){ .index = indices, .index_type = type });
}

/* What the rasterizer does not have. Never silent: each says so once, with or without W3D_LOG. */
#define NOT(name, result) static uint32_t W3DHW_##name(struct Interface *self) \
    { static uint8_t said; (void)self; if (!said || W3D_LOG) { said = 1; SAY(#name ": not implemented, returns %ld\n", L(result)); } return result; }
NOT(ReadZPixel, W3D_NOTVISIBLE)        /* the protocol has no depth readback */
NOT(ReadZSpan, W3D_NOTVISIBLE)
NOT(WriteZPixel, W3D_NOTVISIBLE)
NOT(WriteZSpan, W3D_NOTVISIBLE)
static uint32_t W3DHW_SetFogParams(struct Interface *self, W3D_Context *c, W3D_Fog *f, uint32_t mode)
{
    (void)self;
    if (!(backend_caps & RTG3D_CAP_FOG) || mode < W3D_FOG_LINEAR || mode > W3D_FOG_INTERPOLATED ||
        (mode == W3D_FOG_INTERPOLATED && !(backend_caps & RTG3D_CAP_FOG_FACTOR))) return W3D_UNSUPPORTEDFOG;
    if (!f || !c || !c->driver) return W3D_ILLEGALINPUT;
    // Public V4 autodoc: linear endpoints are reciprocal-W.
    // EXP uses OpenGL eye distance 1/W; V4 does not spell out this conversion.
    if (!(f->fog_color.r >= 0 && f->fog_color.r <= 1 && f->fog_color.g >= 0 && f->fog_color.g <= 1 &&
          f->fog_color.b >= 0 && f->fog_color.b <= 1)) return W3D_ILLEGALINPUT;
    float scale = 0, bias = 0;
    if (mode == W3D_FOG_LINEAR) {
        if (!(f->fog_start >= -1000000 && f->fog_start <= 1000000 &&
              f->fog_end >= -1000000 && f->fog_end <= 1000000)) return W3D_ILLEGALINPUT;
        float delta = f->fog_start - f->fog_end;
        if (!(delta > 0 || delta < 0)) return W3D_ILLEGALINPUT;
        scale = 1 / delta; bias = -f->fog_end / delta;
    }
    union { float f; uint32_t u; } a = { scale }, b = { bias }, density = { mode == W3D_FOG_EXP || mode == W3D_FOG_EXP_2 ? f->fog_density : 0 };
    uint32_t wire[5] = { mode, a.u, b.u, density.u, argb(f->fog_color.r,f->fog_color.g,f->fog_color.b,1) };
    if (!rtg3dFogValid(wire)) return W3D_ILLEGALINPUT;
    ((struct dctx*)c->driver)->fog_mode = mode;
    enc_fog(&((struct dctx *)c->driver)->e, wire);
    return W3D_SUCCESS;
}
NOT(SetLogicOp, W3D_UNSUPPORTEDLOGICOP)
NOT(SetPenMask, W3D_MASKNOTSUPPORTED)
NOT(SetChromaTestBounds, W3D_UNSUPPORTED)
static uint32_t W3DHW_SetTextureBlend(struct Interface *self, W3D_Context *c, const struct TagItem* tags)
{
    (void)self; IN(c, "SetTextureBlend tags %lx\n", L(tags));
    if (!(backend_caps & RTG3D_CAP_MULTITEXTURE)) return W3D_UNSUPPORTED;
    return setCombine(((struct dctx*)c->driver)->combine, tags);
}
NOT(SetParameter, W3D_UNSUPPORTED)
NOT(SetMaxAnisotropy, W3D_UNSUPPORTED)
NOT(GetTexEnv, W3D_UNSUPPORTED)

/* ---- library ---- */

static struct base *init(struct base *base, BPTR seg, struct ExecIFace *exec)
{
    (void)seg;
    sys = exec;
    driver_base = base;
    base->id = W3D_PROFILE_ID;
    base->measuring = 0;
    base->library.lib_Node.ln_Type = NT_LIBRARY;
    base->library.lib_Node.ln_Name = (STRPTR)NAME;
    base->library.lib_Flags = LIBF_CHANGED | LIBF_SUMUSED;
    base->library.lib_Version = 53; base->library.lib_Revision = 5; base->library.lib_IdString = (STRPTR)ID;
    return base;
}
static uint32 obtain(struct Interface *s) { return __sync_fetch_and_add(&s->Data.RefCount, 1); }
static uint32 release(struct Interface *s) { return __sync_fetch_and_sub(&s->Data.RefCount, 1); }
static struct Library *open_lib(struct Interface *s, ULONG version)
{
    (void)version;
    ++s->Data.LibBase->lib_OpenCnt;
    return s->Data.LibBase;
}
static APTR close_lib(struct Interface *s) { --s->Data.LibBase->lib_OpenCnt; return 0; }
static APTR expunge(struct Interface *s) { (void)s; return 0; } /* stays loaded; Warp3D keeps it open until reboot anyway */
static const APTR manager_vectors[] = {(APTR)obtain,(APTR)release,0,0,(APTR)open_lib,(APTR)close_lib,(APTR)expunge,0,(APTR)-1};

/* Native hardware-driver interface callbacks. */
#define V(name) (APTR)W3DHW_##name
const APTR main_vectors[] = { (APTR)obtain, (APTR)release, 0, 0,
    V(Version), V(WaitIdle), V(ReleaseTexture), V(AllocStencilBuffer), V(AllocZBuffer), V(CheckIdle),
    V(ClearStencilBuffer), V(ClearZBuffer), V(CreateContext), V(DestroyContext), V(UploadTexture),
    V(DrawLine), V(DrawPoint), V(DrawTriangle), V(FillStencilBuffer), V(FreeStencilBuffer),
    V(FreeTexObj), V(FreeZBuffer), V(GetDriverInfo), V(Query), V(ReadStencilPixel),
    V(ReadStencilSpan), V(ReadZPixel), V(ReadZSpan), V(SetAlphaMode), V(SetBlendMode),
    V(SetFilter), V(SetFogParams), V(SetLogicOp), V(SetColorMask), V(SetStencilFunc),
    V(SetTexEnv), V(SetWrapMode), V(SetZCompareMode), V(UpdateTexImage), V(GetTexFmtInfo),
    V(DrawTriStrip), V(DrawTriFan), V(InitDriver), V(Hint), V(LockHardware),
    V(UnLockHardware), V(SetPenMask), V(SetStencilOp), V(SetWriteMask), V(WriteZPixel),
    V(WriteZSpan), V(WriteStencilPixel), V(WriteStencilSpan), V(SetCurrentColor), V(SetCurrentPen),
    V(UpdateTexSubImage), V(GetTexEnv), V(GetDestFmt), V(SetDrawRegion), V(DrawLineStrip),
    V(DrawLineLoop), V(GetName), V(FlushFrame), V(SetScissor), V(SetChromaTestBounds),
    V(ClearDrawRegion), V(DrawTriangleV), V(DrawTriStripV), V(DrawTriFanV), V(VertexPointer),
    V(TexCoordPointer), V(ColorPointer), V(DrawArray), V(DrawElements), V(SetState),
    V(BindTexture), V(SetTextureBlend), V(SecondaryColorPointer), V(FogCoordPointer), V(InterleavedArray),
    V(ClearBuffers), V(SetParameter), V(SetMaxAnisotropy),
    (APTR)-1 };
_Static_assert(sizeof(main_vectors) / sizeof(main_vectors[0]) == 83 + 1, "interface main has 83 vectors");

#define IF_TAGS(name, table) {{MIT_Name,(ULONG)(name)},{MIT_VectorTable,(ULONG)(table)},{MIT_Version,1},{TAG_END,0}}
static const struct TagItem manager[] = IF_TAGS("__library", manager_vectors);
static const struct TagItem main_if[] = IF_TAGS("main", main_vectors);
static const struct TagItem *const interfaces[] = {manager, main_if, 0};
static const struct TagItem tags[] = {{CLT_DataSize,sizeof(struct base)},{CLT_Interfaces,(ULONG)interfaces},
    {CLT_InitFunc,(ULONG)init},{TAG_END,0}};
const struct Resident resident __attribute__((used,section(".resident"))) = {RTC_MATCHWORD,(struct Resident *)&resident,
    (APTR)(&resident+1),RTF_NATIVE|RTF_AUTOINIT,53,NT_LIBRARY,0,(STRPTR)NAME,(STRPTR)ID,(APTR)tags};
int _start(void) { return 20; }
