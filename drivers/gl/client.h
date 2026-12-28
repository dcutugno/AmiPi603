/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#ifndef GW_CLIENT_H
#define GW_CLIENT_H

/*
    The writer's side of the ring: what the PPC library is made of. gw_<Name>() of calls_client.h writes one call.
    On a little-endian machine (the tests on Linux) every word is swapped, so the stream is the PPC's either way.

    Nothing in a record is an address: the server cannot follow the program's pointers (they are the Amiga's
    virtual addresses), so vertex arrays and pixels are copied into the records here, as the program left them
    (big-endian); the server converts them. The library therefore keeps what the program said about its arrays and
    its pixel rows (the second half of this file).

    Before including, gw_pause() may be defined to what the processor should do while it waits.
*/

#include "ring.h"
#include "calls_ops.h"

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define GW_W(x) ((uint32_t)(x))
#else
#define GW_W(x) __builtin_bswap32((uint32_t)(x))
#endif
#ifndef gw_pause
#define gw_pause() ((void)0)
#endif
#ifndef gw_gone         /* nonzero once the server is known to be gone: nothing waits for it any more */
#define gw_gone() 0
#endif

/* buffer: the buffer object that was bound when the program gave the pointer (then the pointer is a place in it), or 0 */
struct gw_array { const uint8_t *pointer; int32_t stride; uint16_t type; uint8_t size, on; uint16_t buffer; };
struct gw_store { int32_t alignment, row_length, skip_rows, skip_pixels; };
struct gw_buffer { uint8_t *data; uint32_t size; uint8_t used; };
enum { GW_BUFFERS = 256, GW_SAVES = 16 };

struct gw {
    struct gw_ring *ring;
    uint32_t *data;
    uint32_t size, write;       /* write: the library's own copy, in its own byte order */
    const uint8_t *answer;      /* where the server leaves pixels that were read back */
    uint32_t answer_size;
    uint32_t dropped;           /* calls not sent: data of a kind or size this file does not carry */
    struct gw_array array[GW_ARRAYS];
    struct gw_store unpack, pack;
    uint8_t unit;
    uint32_t *select;           /* the program's selection buffer and its size in words */
    uint32_t select_size;
    struct gw_buffer buffer[GW_BUFFERS];    /* buffer objects, named from 1 */
    uint16_t bound[2];                      /* the one bound for arrays, the one for indices */
    struct gw_saved { struct gw_array array[GW_ARRAYS]; struct gw_store unpack, pack; uint32_t mask; uint8_t unit; } saved[GW_SAVES];
    uint8_t saves;
};

/* memory: bytes of memory shared with the server, at least GW_DATA + 4096 + 65536. The records get the largest
   power of two that leaves 64 KiB for answers, the answers get the rest. */
static inline void gw_open(struct gw *g, void *memory, uint32_t bytes)
{
    *g = (struct gw){ .ring = memory, .data = (uint32_t *)((char *)memory + GW_DATA), .unpack = { 4 }, .pack = { 4 } };
    for (g->size = 4096; g->size * 2 + 65536 <= bytes - GW_DATA; g->size *= 2) ;
    g->answer = (const uint8_t *)memory + GW_DATA + g->size;
    g->answer_size = bytes - GW_DATA - g->size;
    g->ring->version = GW_W(GW_VERSION);
    g->ring->size = GW_W(g->size);
    g->ring->answer = GW_W(g->answer_size);
    g->ring->write = g->ring->read = g->ring->bad = 0;
    __atomic_store_n(&g->ring->magic, GW_W(GW_MAGIC), __ATOMIC_RELEASE);   /* last: the server waits for it */
}

static inline uint32_t gw_done(const struct gw *g) { return GW_W(__atomic_load_n(&g->ring->read, __ATOMIC_ACQUIRE)); }

/* Room for a record of that many words; the pointer is to its first word, already written */
static inline uint32_t *gw_begin(struct gw *g, unsigned op, unsigned words)
{
    unsigned at = g->write & (g->size - 1), bytes = words * 4;
    uint32_t *p;

    if (at + bytes > g->size) {     /* does not fit before the end: a filler takes the rest */
        while (g->size - (g->write - gw_done(g)) < g->size - at && !gw_gone()) gw_pause();
        g->data[at / 4] = GW_W((g->size - at) / 4);
        g->write += g->size - at;
        at = 0;
    }
    while (g->size - (g->write - gw_done(g)) < bytes && !gw_gone()) gw_pause();
    p = g->data + at / 4;
    p[0] = GW_W(op << 16 | words);
    g->write += bytes;
    return p;
}

/* The record is whole: let the server see it. The store is ordered after the record's own (eieio on the PPC). */
static inline void gw_end(struct gw *g) { __atomic_store_n(&g->ring->write, GW_W(g->write), __ATOMIC_RELEASE); }
static inline void gw_wait(const struct gw *g) { while (gw_done(g) != g->write && !gw_gone()) gw_pause(); }
static inline uint32_t gw_reply(const struct gw *g, unsigned i) { return GW_W(g->ring->reply[i]); }

static inline uint32_t gw_float(float f) { union { float f; uint32_t u; } v = { f }; return GW_W(v.u); }
static inline void gw_double(uint32_t *p, double d) { union { double d; uint64_t u; } v = { d }; p[0] = GW_W(v.u >> 32); p[1] = GW_W(v.u); }

#include "calls_client.h"

/* ---- pixels: the program's rows are copied tightly packed, so the server needs none of the pixel store settings ---- */

static inline void gw_PixelStorei(struct gw *g, uint32_t pname, int32_t param)
{
    struct gw_store *s = pname >= 0x0D00 ? &g->pack : &g->unpack;       /* GL_PACK_* are 0x0D00.., GL_UNPACK_* 0x0CF0.. */

    switch (pname) {
        case 0x0CF0: case 0x0D00: gw_SwapBytes(g, pname, param); break;
        case 0x0CF2: case 0x0D02: s->row_length = param; break;
        case 0x0CF3: case 0x0D03: s->skip_rows = param; break;
        case 0x0CF4: case 0x0D04: s->skip_pixels = param; break;
        case 0x0CF5: case 0x0D05: if (param == 1 || param == 2 || param == 4 || param == 8) s->alignment = param; break;
    }
}

/* How far apart the program's rows are, and (skip) where the first pixel is behind its pointer */
static inline uint32_t gw_rows(const struct gw_store *s, uint32_t width, uint32_t pixel, uint32_t *skip)
{
    const uint32_t across = s->row_length > 0 ? (uint32_t)s->row_length : width;
    const uint32_t row = (across * pixel + s->alignment - 1) & ~(uint32_t)(s->alignment - 1);

    *skip = s->skip_rows * row + s->skip_pixels * pixel;
    return row;
}

/* One record of OP_TexImage (from NULL: no pixels) or OP_TexSubImage: eight words of head, then rows of row bytes */
static inline void gw_strip(struct gw *g, unsigned op, const uint32_t head[8], const uint8_t *from, uint32_t stride, uint32_t row, uint32_t rows)
{
    const unsigned fixed = op == OP_TexImage ? 10 : 9, bytes = from ? row * rows : 0;
    uint32_t *p = gw_begin(g, op, fixed + (bytes + 3) / 4);

    for (unsigned i = 0; i < 8; i++) p[1 + i] = GW_W(head[i]);
    if (op == OP_TexImage) p[9] = GW_W(!from);
    if (bytes & 3) p[fixed + bytes / 4] = 0;
    for (uint32_t r = 0; r < rows && from; r++) __builtin_memcpy((uint8_t *)(p + fixed) + r * row, from + r * stride, row);
    gw_end(g);
}

static inline void gw_TexSubImage2D(struct gw *g, uint32_t target, uint32_t level, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                                    uint32_t format, uint32_t type, const void *pixels)
{
    const uint32_t pixel = gw_pixel_bytes(format, type), row = width * pixel;
    uint32_t skip, stride = gw_rows(&g->unpack, width, pixel, &skip);

    if (!pixels || !pixel || !width || !height || width > 16384 || height > 16384) { g->dropped++; return; }
    for (uint32_t done = 0, n; done < height; done += n) {      /* as many rows as fit in a record */
        const uint32_t head[8] = { target, level, x, y + done, width, n = height - done < GW_BLOB / row ? height - done : GW_BLOB / row, format, type };

        gw_strip(g, OP_TexSubImage, head, (const uint8_t *)pixels + skip + done * stride, stride, row, n);
    }
}

static inline void gw_TexImage2D(struct gw *g, uint32_t target, uint32_t level, uint32_t internalformat, uint32_t width, uint32_t height,
                                 uint32_t border, uint32_t format, uint32_t type, const void *pixels)
{
    const uint32_t head[8] = { target, level, internalformat, width, height, border, format, type };
    const uint32_t pixel = gw_pixel_bytes(format, type), row = width * pixel;
    uint32_t skip, stride = gw_rows(&g->unpack, width, pixel, &skip);

    if (pixels && (!pixel || !width || !height || width > 16384 || height > 16384)) { g->dropped++; return; }
    if (pixels && row * height <= GW_BLOB) { gw_strip(g, OP_TexImage, head, (const uint8_t *)pixels + skip, stride, row, height); return; }
    gw_strip(g, OP_TexImage, head, 0, 0, 0, 0);
    if (pixels) gw_TexSubImage2D(g, target, level, 0, 0, width, height, format, type, pixels);
}

static inline void gw_ReadPixels(struct gw *g, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint32_t format, uint32_t type, void *pixels)
{
    const uint32_t pixel = gw_pixel_bytes(format, type), row = width * pixel;
    uint32_t skip, stride = gw_rows(&g->pack, width, pixel, &skip);

    if (!pixel || !width || !height || width > 16384 || height > 16384 || row > g->answer_size) { g->dropped++; return; }
    for (uint32_t done = 0, n; done < height; done += n) {      /* as many rows as fit in the answer */
        n = height - done < g->answer_size / row ? height - done : g->answer_size / row;
        gw_Read(g, x, y + done, width, n, format, type);
        for (uint32_t r = 0; r < n; r++) __builtin_memcpy((uint8_t *)pixels + skip + (done + r) * stride, g->answer + r * row, row);
    }
}

static inline void gw_TexImage1D(struct gw *g, uint32_t target, uint32_t level, uint32_t internalformat, uint32_t width, uint32_t border,
                                 uint32_t format, uint32_t type, const void *pixels)
{
    gw_TexImage2D(g, target, level, internalformat, width, 1, border, format, type, pixels);    /* the server knows the target */
}

static inline void gw_TexSubImage1D(struct gw *g, uint32_t target, uint32_t level, uint32_t x, uint32_t width, uint32_t format, uint32_t type,
                                    const void *pixels)
{
    gw_TexSubImage2D(g, target, level, x, 0, width, 1, format, type, pixels);
}

static inline void gw_GetTexImage(struct gw *g, uint32_t target, uint32_t level, uint32_t format, uint32_t type, void *pixels)
{
    const uint32_t pixel = gw_pixel_bytes(format, type);
    uint32_t width, height, row, skip, stride;

    gw_TexRead(g, target, level, format, type, 0, 0);
    width = gw_reply(g, 0), height = gw_reply(g, 1), row = width * pixel;
    stride = gw_rows(&g->pack, width, pixel, &skip);
    if (!pixel || !width || !height || width > 16384 || height > 16384 || row > g->answer_size) { g->dropped++; return; }
    for (uint32_t done = 0, n; done < height; done += n) {
        n = height - done < g->answer_size / row ? height - done : g->answer_size / row;
        gw_TexRead(g, target, level, format, type, done, n);
        for (uint32_t r = 0; r < n; r++) __builtin_memcpy((uint8_t *)pixels + skip + (done + r) * stride, g->answer + r * row, row);
    }
}

/* The image goes in strips from its lowest row up; the server moves the raster position along and back. */
static inline void gw_DrawPixels(struct gw *g, uint32_t width, uint32_t height, uint32_t format, uint32_t type, const void *pixels)
{
    const uint32_t pixel = gw_pixel_bytes(format, type), row = width * pixel;
    uint32_t skip, stride = gw_rows(&g->unpack, width, pixel, &skip);

    if (!pixels || !pixel || !width || !height || width > 16384 || height > 16384) { g->dropped++; return; }
    for (uint32_t done = 0, n; done < height; done += n) {
        const uint32_t head[8] = { width, n = height - done < GW_BLOB / row ? height - done : GW_BLOB / row, format, type, done, height, 0, 0 };

        gw_strip(g, OP_Pixels, head, (const uint8_t *)pixels + skip + done * stride, stride, row, n);
    }
}

/* Limit: GL_UNPACK_SKIP_PIXELS and GL_UNPACK_LSB_FIRST are not looked at for a bitmap. */
static inline void gw_Bitmap(struct gw *g, uint32_t width, uint32_t height, float xorig, float yorig, float xmove, float ymove, const void *bits)
{
    const struct gw_store *s = &g->unpack;
    const uint32_t row = (width + 7) / 8, across = ((s->row_length > 0 ? (uint32_t)s->row_length : width) + 7) / 8;
    const uint32_t stride = (across + s->alignment - 1) & ~(uint32_t)(s->alignment - 1), bytes = bits ? row * height : 0;
    uint32_t *p;

    if (width > 4096 || height > 4096 || bytes > GW_BLOB) { g->dropped++; return; }
    p = gw_begin(g, OP_Bits, 7 + (bytes + 3) / 4);
    p[1] = GW_W(bits ? width : 0); p[2] = GW_W(bits ? height : 0);
    p[3] = gw_float(xorig); p[4] = gw_float(yorig); p[5] = gw_float(xmove); p[6] = gw_float(ymove);
    if (bytes & 3) p[7 + bytes / 4] = 0;
    for (uint32_t r = 0; r < height && bits; r++)
        __builtin_memcpy((uint8_t *)(p + 7) + r * row, (const uint8_t *)bits + (s->skip_rows + r) * stride, row);
    gw_end(g);
}

/* ---- display lists by name, evaluators, selection ---- */

static inline void gw_CallLists(struct gw *g, uint32_t n, uint32_t type, const void *lists)
{
    const uint8_t *b = lists;
    uint32_t name[64];

    for (uint32_t done = 0, k; done < n; done += k) {
        for (k = 0; k < 64 && done + k < n; k++) {
            const uint32_t i = done + k;

            switch (type) {
                case 0x1400: name[k] = (int8_t)b[i]; break;
                case 0x1401: name[k] = b[i]; break;
                case 0x1402: name[k] = (int16_t)(b[2 * i] << 8 | b[2 * i + 1]); break;
                case 0x1403: case 0x1407: name[k] = b[2 * i] << 8 | b[2 * i + 1]; break;
                case 0x1404: case 0x1405: case 0x1409: name[k] = (uint32_t)b[4 * i] << 24 | b[4 * i + 1] << 16 | b[4 * i + 2] << 8 | b[4 * i + 3]; break;
                case 0x1406: name[k] = (int32_t)((const float *)lists)[i]; break;
                case 0x1408: name[k] = b[3 * i] << 16 | b[3 * i + 1] << 8 | b[3 * i + 2]; break;
                default: g->dropped++; return;
            }
        }
        gw_Lists(g, k, name);
    }
}


static inline void gw_Map1f(struct gw *g, uint32_t target, float u1, float u2, int32_t stride, int32_t order, const void *points)
{
    const unsigned n = gw_n_map(target);
    float tight[4 * GW_ORDER];

    if (!n || order < 1 || order > GW_ORDER || stride < (int32_t)n) { g->dropped++; return; }
    for (int i = 0; i < order; i++)
        for (unsigned c = 0; c < n; c++) tight[i * n + c] = ((const float *)points)[i * stride + c];
    gw_Curve(g, target, u1, u2, order, tight);
}

static inline void gw_Map1d(struct gw *g, uint32_t target, float u1, float u2, int32_t stride, int32_t order, const void *points)
{
    const unsigned n = gw_n_map(target);
    float tight[4 * GW_ORDER];

    if (!n || order < 1 || order > GW_ORDER || stride < (int32_t)n) { g->dropped++; return; }
    for (int i = 0; i < order; i++)
        for (unsigned c = 0; c < n; c++) tight[i * n + c] = (float)((const double *)points)[i * stride + c];
    gw_Curve(g, target, u1, u2, order, tight);
}

static inline void gw_surface(struct gw *g, uint32_t target, float u1, float u2, int32_t ustride, int32_t uorder, float v1, float v2,
                              int32_t vstride, int32_t vorder, const void *points, int doubles)
{
    static float tight[4 * GW_ORDER * GW_ORDER];        /* one context: not on the caller's stack */
    const unsigned n = gw_n_map(target);

    if (!n || uorder < 1 || uorder > GW_ORDER || vorder < 1 || vorder > GW_ORDER || vstride < (int32_t)n || ustride < vstride) { g->dropped++; return; }
    for (int i = 0; i < uorder; i++)
        for (int j = 0; j < vorder; j++)
            for (unsigned c = 0; c < n; c++)
                tight[(i * vorder + j) * n + c] = doubles ? (float)((const double *)points)[i * ustride + j * vstride + c]
                                                          : ((const float *)points)[i * ustride + j * vstride + c];
    gw_Surface(g, target, u1, u2, uorder, v1, v2, vorder, tight);
}

static inline void gw_Map2f(struct gw *g, uint32_t target, float u1, float u2, int32_t ustride, int32_t uorder, float v1, float v2,
                            int32_t vstride, int32_t vorder, const void *points)
{
    gw_surface(g, target, u1, u2, ustride, uorder, v1, v2, vstride, vorder, points, 0);
}

static inline void gw_Map2d(struct gw *g, uint32_t target, double u1, double u2, int32_t ustride, int32_t uorder, double v1, double v2,
                            int32_t vstride, int32_t vorder, const void *points)
{
    gw_surface(g, target, (float)u1, (float)u2, ustride, uorder, (float)v1, (float)v2, vstride, vorder, points, 1);
}

static inline void gw_SelectBuffer(struct gw *g, uint32_t size, void *buffer)
{
    g->select = buffer, g->select_size = buffer ? size : 0;
    gw_Select(g, g->select_size);
}

static inline uint32_t gw_RenderMode(struct gw *g, uint32_t mode)
{
    const uint32_t hits = gw_Mode(g, mode), words = gw_reply(g, 1);

    for (uint32_t i = 0; i < words && i < g->select_size && 4 * i < g->answer_size; i++)
        g->select[i] = GW_W(((const uint32_t *)g->answer)[i]);
    return hits;
}

static inline void gw_Rotatefv(struct gw *g, const void *v) { const float *f = v; gw_Rotatef(g, f[0], f[1], f[2], f[3]); }
static inline void gw_Scalefv(struct gw *g, const void *v) { const float *f = v; gw_Scalef(g, f[0], f[1], f[2]); }
static inline void gw_Translatefv(struct gw *g, const void *v) { const float *f = v; gw_Translatef(g, f[0], f[1], f[2]); }

/* ---- values and names ---- */


/* what: 0 words as they are (integers, floats), 1 doubles, 2 floats given as integers, 3 floats given as doubles */
static inline void gw_query(struct gw *g, uint32_t which, uint32_t a, uint32_t b, uint32_t c, void *out, int what)
{
    const uint32_t *w = (const uint32_t *)g->answer;
    uint32_t n;

    gw_Query(g, which, a, b, c);
    n = gw_reply(g, 0);
    for (uint32_t i = 0; i < n && 8 * i + 8 <= g->answer_size; i++) {
        union { uint32_t u; float f; } v = { GW_W(w[i]) };

        if (what == 0) ((uint32_t *)out)[i] = v.u;
        else if (what == 1) { union { uint64_t u; double d; } d = { (uint64_t)GW_W(w[2 * i]) << 32 | GW_W(w[2 * i + 1]) }; ((double *)out)[i] = d.d; }
        else if (what == 2) ((int32_t *)out)[i] = (int32_t)v.f;
        else ((double *)out)[i] = v.f;
    }
}

static inline void gw_GetTexEnviv(struct gw *g, uint32_t target, uint32_t pname, void *out) { gw_query(g, GW_Q_TEXENV_I, target, pname, 0, out, 0); }
static inline void gw_GetLightfv(struct gw *g, uint32_t light, uint32_t pname, void *out) { gw_query(g, GW_Q_LIGHT_F, light, pname, 0, out, 0); }
static inline void gw_GetLightiv(struct gw *g, uint32_t light, uint32_t pname, void *out) { gw_query(g, GW_Q_LIGHT_I, light, pname, 0, out, 0); }
static inline void gw_GetTexLevelParameterfv(struct gw *g, uint32_t target, uint32_t level, uint32_t pname, void *out) { gw_query(g, GW_Q_LEVEL_F, target, level, pname, out, 0); }
static inline void gw_GetTexLevelParameteriv(struct gw *g, uint32_t target, uint32_t level, uint32_t pname, void *out) { gw_query(g, GW_Q_LEVEL_I, target, level, pname, out, 0); }
static inline void gw_GetMaterialfv(struct gw *g, uint32_t face, uint32_t pname, void *out) { gw_query(g, GW_Q_MATERIAL_F, face, pname, 0, out, 0); }
static inline void gw_GetMaterialiv(struct gw *g, uint32_t face, uint32_t pname, void *out) { gw_query(g, GW_Q_MATERIAL_I, face, pname, 0, out, 0); }
static inline void gw_GetTexParameterfv(struct gw *g, uint32_t target, uint32_t pname, void *out) { gw_query(g, GW_Q_TEXTURE_F, target, pname, 0, out, 0); }
static inline void gw_GetTexParameteriv(struct gw *g, uint32_t target, uint32_t pname, void *out) { gw_query(g, GW_Q_TEXTURE_I, target, pname, 0, out, 0); }
static inline void gw_GetClipPlane(struct gw *g, uint32_t plane, void *out) { gw_query(g, GW_Q_PLANE, plane, 0, 0, out, 1); }
static inline void gw_GetMapfv(struct gw *g, uint32_t map, uint32_t value, void *out) { gw_query(g, GW_Q_MAP_F, map, value, 0, out, 0); }
static inline void gw_GetMapiv(struct gw *g, uint32_t map, uint32_t value, void *out) { gw_query(g, GW_Q_MAP_F, map, value, 0, out, 2); }
static inline void gw_GetMapdv(struct gw *g, uint32_t map, uint32_t value, void *out) { gw_query(g, GW_Q_MAP_F, map, value, 0, out, 3); }

/* every texture is one the GPU has */
static inline uint32_t gw_AreTexturesResident(struct gw *g, uint32_t n, const void *textures, void *residences)
{
    (void)g; (void)textures;
    for (uint32_t i = 0; i < n; i++) ((uint8_t *)residences)[i] = 1;
    return 1;
}

static inline void gw_GetIntegerv(struct gw *g, uint32_t pname, void *out) { gw_Get(g, pname, 0); for (unsigned i = 0; i < gw_n_get(pname); i++) ((int32_t *)out)[i] = gw_reply(g, i); }
static inline void gw_GetBooleanv(struct gw *g, uint32_t pname, void *out) { gw_Get(g, pname, 2); for (unsigned i = 0; i < gw_n_get(pname); i++) ((uint8_t *)out)[i] = gw_reply(g, i); }

static inline void gw_GetFloatv(struct gw *g, uint32_t pname, void *out)
{
    gw_Get(g, pname, 1);
    for (unsigned i = 0; i < gw_n_get(pname); i++) { union { uint32_t u; float f; } v = { gw_reply(g, i) }; ((float *)out)[i] = v.f; }
}

static inline void gw_GetDoublev(struct gw *g, uint32_t pname, void *out)
{
    gw_Get(g, pname, 3);
    for (unsigned i = 0; i < gw_n_get(pname); i++) {
        union { uint64_t u; double d; } v = { (uint64_t)gw_reply(g, 2 * i) << 32 | gw_reply(g, 2 * i + 1) };
        ((double *)out)[i] = v.d;
    }
}

static inline void gw_GenTextures(struct gw *g, uint32_t n, void *out) { for (uint32_t i = 0; i < n; i++) ((uint32_t *)out)[i] = gw_GenTexture(g); }

/* ---- vertex arrays: what the program pointed at is copied when it draws (or locks) ---- */

static inline struct gw_array *gw_array_of(struct gw *g, uint32_t cap)
{
    switch (cap) {
        case 0x8074: return &g->array[GW_VERTEX];
        case 0x8075: return &g->array[GW_NORMAL];
        case 0x8076: return &g->array[GW_COLOR];
        case 0x8078: return &g->array[GW_TEXCOORD + g->unit];
    }
    return 0;
}

static inline void gw_EnableClientState(struct gw *g, uint32_t cap) { struct gw_array *a = gw_array_of(g, cap); if (a) a->on = 1; }
static inline void gw_DisableClientState(struct gw *g, uint32_t cap) { struct gw_array *a = gw_array_of(g, cap); if (a) a->on = 0; }
static inline void gw_ClientActiveTexture(struct gw *g, uint32_t texture) { if (texture - 0x84C0 < GW_UNITS) g->unit = texture - 0x84C0; }

static inline void gw_pointer(struct gw *g, unsigned which, uint32_t size, uint32_t type, int32_t stride, const void *pointer)
{
    struct gw_array *a = &g->array[which];

    a->size = size, a->type = type, a->stride = stride, a->pointer = pointer, a->buffer = g->bound[0];
}
static inline void gw_VertexPointer(struct gw *g, uint32_t size, uint32_t type, int32_t stride, const void *p) { gw_pointer(g, GW_VERTEX, size, type, stride, p); }
static inline void gw_NormalPointer(struct gw *g, uint32_t type, int32_t stride, const void *p) { gw_pointer(g, GW_NORMAL, 3, type, stride, p); }
static inline void gw_ColorPointer(struct gw *g, uint32_t size, uint32_t type, int32_t stride, const void *p) { gw_pointer(g, GW_COLOR, size, type, stride, p); }
static inline void gw_TexCoordPointer(struct gw *g, uint32_t size, uint32_t type, int32_t stride, const void *p) { gw_pointer(g, GW_TEXCOORD + g->unit, size, type, stride, p); }

/* Where an array's values are: need bytes from its first one on. 0 if there are none (no pointer, or a buffer
   object that is smaller than that). */
static inline const uint8_t *gw_values(const struct gw *g, const struct gw_array *a, uint64_t need)
{
    const struct gw_buffer *b = &g->buffer[a->buffer - 1];
    const uintptr_t place = (uintptr_t)a->pointer;

    if (!a->buffer) return a->pointer;
    return b->data && place <= b->size && need <= b->size - place ? b->data + place : 0;
}

/* OP_Arrays: vertices number first to first + count - 1 of every array that is on. Words: first, count, how many
   arrays, one word for each (which << 24 | size << 16 | type), then their values. 0 if it cannot be sent.
   Limit: all of it has to fit in one record (GW_BLOB bytes). */
static inline int gw_arrays(struct gw *g, uint32_t first, uint32_t count)
{
    unsigned n = 0, words = 4, k, d = 4;
    uint32_t *p;

    for (unsigned i = 0; i < GW_ARRAYS; i++) {
        const struct gw_array *a = &g->array[i];

        if (!a->on) continue;
        if (!gw_type_bytes(a->type) || a->size < 1 || a->size > 4 || count > GW_BLOB) return 0;
        if (!gw_values(g, a, (uint64_t)(first + count - 1) * (a->stride ? (uint32_t)a->stride : a->size * gw_type_bytes(a->type)) + a->size * gw_type_bytes(a->type))) return 0;
        n++;
        words += 1 + (count * a->size * gw_type_bytes(a->type) + 3) / 4;
    }
    if (!n || !count || words > GW_BLOB / 4) return 0;
    p = gw_begin(g, OP_Arrays, words);
    p[1] = GW_W(first); p[2] = GW_W(count); p[3] = GW_W(n);
    k = 4 + n;
    for (unsigned i = 0; i < GW_ARRAYS; i++) {
        const struct gw_array *a = &g->array[i];
        const uint32_t element = a->size * gw_type_bytes(a->type), stride = a->stride ? (uint32_t)a->stride : element, bytes = count * element;
        const uint8_t *from;
        uint8_t *to = (uint8_t *)(p + k);

        if (!a->on) continue;
        from = gw_values(g, a, 0) + first * stride;
        p[d++] = GW_W(i << 24 | a->size << 16 | a->type);
        if (bytes & 3) p[k + bytes / 4] = 0;
        if (stride == element) __builtin_memcpy(to, from, bytes);
        else for (uint32_t v = 0; v < count; v++) __builtin_memcpy(to + v * element, from + v * stride, element);
        k += (bytes + 3) / 4;
    }
    gw_end(g);
    return 1;
}

/* A lock sends nothing: every draw sends the values its vertices have at that moment. Programs change what
   their arrays hold while the vertices are locked: Quake III locks, then works out the colours and texture
   coordinates of each pass in place, and for a single pass does not even point at them again. */
static inline void gw_LockArraysEXT(struct gw *g, uint32_t first, uint32_t count) { (void)g; (void)first; (void)count; }
static inline void gw_UnlockArraysEXT(struct gw *g) { (void)g; }

/* OP_Draw: mode, count, type of the indices (0: none, vertices first to first + count - 1), first, then the indices */
static inline void gw_draw(struct gw *g, uint32_t mode, uint32_t count, uint32_t type, uint32_t first, const void *indices, uint32_t bytes)
{
    uint32_t *p = gw_begin(g, OP_Draw, 5 + (bytes + 3) / 4);

    p[1] = GW_W(mode); p[2] = GW_W(count); p[3] = GW_W(type); p[4] = GW_W(first);
    if (bytes & 3) p[5 + bytes / 4] = 0;
    __builtin_memcpy(p + 5, indices, bytes);
    gw_end(g);
}

static inline void gw_DrawArrays(struct gw *g, uint32_t mode, uint32_t first, uint32_t count)
{
    if (gw_arrays(g, first, count)) gw_draw(g, mode, count, 0, first, 0, 0);
    else g->dropped++;
}

/* The indices as they are in the program's memory (the Amiga's order) */
static inline uint32_t gw_index(const uint8_t *b, unsigned bytes, uint32_t i)
{
    return bytes == 1 ? b[i] : bytes == 2 ? (uint32_t)(b[2 * i] << 8 | b[2 * i + 1])
                             : (uint32_t)b[4 * i] << 24 | b[4 * i + 1] << 16 | b[4 * i + 2] << 8 | b[4 * i + 3];
}

/* base is added to every index (0: glDrawElements). With a buffer bound for indices the pointer is a place in it. */
static inline void gw_DrawElementsBaseVertex(struct gw *g, uint32_t mode, uint32_t count, uint32_t type, const void *indices, int32_t base)
{
    const unsigned bytes = type == 0x1401 ? 1 : type == 0x1403 ? 2 : type == 0x1405 ? 4 : 0;
    const uint8_t *b = indices;
    uint32_t low = ~0u, high = 0, *p;

    if (g->bound[1]) {
        const struct gw_buffer *e = &g->buffer[g->bound[1] - 1];
        const uintptr_t place = (uintptr_t)indices;

        b = e->data && place <= e->size && (uint64_t)count * bytes <= e->size - place ? e->data + place : 0;
    }
    if (!bytes || !count || count > GW_BLOB / 4 || !b) { g->dropped++; return; }
    for (uint32_t i = 0; i < count; i++) {   /* which vertices the draw uses */
        const uint32_t v = gw_index(b, bytes, i);

        if (v < low) low = v;
        if (v > high) high = v;
    }
    if (!gw_arrays(g, low + base, high - low + 1)) { g->dropped++; return; }
    if (!base) { gw_draw(g, mode, count, type, 0, b, count * bytes); return; }
    p = gw_begin(g, OP_Draw, 5 + count);
    p[1] = GW_W(mode); p[2] = GW_W(count); p[3] = GW_W(0x1405); p[4] = 0;
    for (uint32_t i = 0; i < count; i++) p[5 + i] = GW_W(gw_index(b, bytes, i) + base);
    gw_end(g);
}
static inline void gw_DrawElements(struct gw *g, uint32_t mode, uint32_t count, uint32_t type, const void *indices) { gw_DrawElementsBaseVertex(g, mode, count, type, indices, 0); }
static inline void gw_DrawRangeElementsBaseVertex(struct gw *g, uint32_t mode, uint32_t start, uint32_t end, uint32_t count, uint32_t type, const void *indices, int32_t base)
{
    (void)start; (void)end;
    gw_DrawElementsBaseVertex(g, mode, count, type, indices, base);
}

/* ---- one vertex of the arrays between glBegin and glEnd ---- */

/* normal: whole numbers stand for -1..1 or 0..1, as OpenGL has it for colours and normals */
static inline float gw_value(const uint8_t *p, uint32_t type, int normal)
{
    switch (type) {
        case 0x1400: return normal ? (2.0f * (int8_t)*p + 1) / 255.0f : (int8_t)*p;
        case 0x1401: return normal ? *p / 255.0f : *p;
        case 0x1402: { int16_t v; __builtin_memcpy(&v, p, 2); return normal ? (2.0f * v + 1) / 65535.0f : v; }
        case 0x1403: { uint16_t v; __builtin_memcpy(&v, p, 2); return normal ? v / 65535.0f : v; }
        case 0x1404: { int32_t v; __builtin_memcpy(&v, p, 4); return normal ? (float)((2.0 * v + 1) / 4294967295.0) : v; }
        case 0x1405: { uint32_t v; __builtin_memcpy(&v, p, 4); return normal ? (float)(v / 4294967295.0) : v; }
        case 0x1406: { float v; __builtin_memcpy(&v, p, 4); return v; }
        case 0x140A: { double v; __builtin_memcpy(&v, p, 8); return (float)v; }
    }
    return 0;
}

static inline void gw_ArrayElement(struct gw *g, int32_t i)
{
    for (unsigned which = GW_ARRAYS; which-- > 0; ) {      /* the vertex's place last: that ends the vertex */
        const struct gw_array *a = &g->array[which];
        const uint32_t bytes = gw_type_bytes(a->type), element = a->size * bytes, stride = a->stride ? (uint32_t)a->stride : element;
        const uint8_t *from = a->on && bytes && a->size >= 1 && a->size <= 4 && i >= 0 ? gw_values(g, a, (uint64_t)i * stride + element) : 0;
        float v[4] = { 0, 0, 0, 1 };

        if (!from) continue;
        for (unsigned k = 0; k < a->size; k++)
            v[k] = gw_value(from + (uint32_t)i * stride + k * bytes, a->type, which == GW_COLOR || which == GW_NORMAL);
        if (which == GW_VERTEX) gw_Vertex4f(g, v[0], v[1], v[2], v[3]);
        else if (which == GW_NORMAL) gw_Normal3f(g, v[0], v[1], v[2]);
        else if (which == GW_COLOR) gw_Color4f(g, v[0], v[1], v[2], v[3]);
        else gw_MultiTexCoord4f(g, 0x84C0 + which - GW_TEXCOORD, v[0], v[1], v[2], v[3]);
    }
}

/* GL_V2F (0x2A20) to GL_T4F_C4F_N3F_V4F: values of the texture's place, of the colour (in bytes or not), a normal
   or none, values of the vertex's place; in that order in memory */
static inline void gw_InterleavedArrays(struct gw *g, uint32_t format, int32_t stride, const void *pointer)
{
    static const uint8_t kinds[14][5] = { { 0, 0, 0, 0, 2 }, { 0, 0, 0, 0, 3 }, { 0, 4, 1, 0, 2 }, { 0, 4, 1, 0, 3 }, { 0, 3, 0, 0, 3 },
        { 0, 0, 0, 1, 3 }, { 0, 4, 0, 1, 3 }, { 2, 0, 0, 0, 3 }, { 4, 0, 0, 0, 4 }, { 2, 4, 1, 0, 3 }, { 2, 3, 0, 0, 3 },
        { 2, 0, 0, 1, 3 }, { 2, 4, 0, 1, 3 }, { 4, 4, 0, 1, 4 } };
    const uint8_t *k = kinds[format - 0x2A20], *at = pointer;
    uint32_t colour, normal, vertex, whole;

    if (format - 0x2A20 >= 14 || stride < 0) { g->dropped++; return; }
    colour = k[0] * 4, normal = colour + (k[1] ? k[2] ? 4 : k[1] * 4 : 0), vertex = normal + k[3] * 12, whole = vertex + k[4] * 4;
    if (!stride) stride = whole;
    for (unsigned i = 0; i < GW_ARRAYS; i++) g->array[i].on = 0;
    if (k[0]) gw_pointer(g, GW_TEXCOORD + g->unit, k[0], 0x1406, stride, at), g->array[GW_TEXCOORD + g->unit].on = 1;
    if (k[1]) gw_pointer(g, GW_COLOR, k[1], k[2] ? 0x1401 : 0x1406, stride, at + colour), g->array[GW_COLOR].on = 1;
    if (k[3]) gw_pointer(g, GW_NORMAL, 3, 0x1406, stride, at + normal), g->array[GW_NORMAL].on = 1;
    gw_pointer(g, GW_VERTEX, k[4], 0x1406, stride, at + vertex), g->array[GW_VERTEX].on = 1;
}

/* What the program said about its arrays (bit 2) and its pixel rows (bit 1), put aside and brought back.
   Limit: the order of bytes in pixels (GL_UNPACK_SWAP_BYTES) is the server's and is not put aside. */
static inline void gw_PushClientAttrib(struct gw *g, uint32_t mask)
{
    struct gw_saved *s = &g->saved[g->saves];

    if (g->saves == GW_SAVES) { g->dropped++; return; }
    s->mask = mask, s->unit = g->unit, s->unpack = g->unpack, s->pack = g->pack;
    for (unsigned i = 0; i < GW_ARRAYS; i++) s->array[i] = g->array[i];
    g->saves++;
}
static inline void gw_PopClientAttrib(struct gw *g)
{
    const struct gw_saved *s = &g->saved[g->saves - 1];

    if (!g->saves) { g->dropped++; return; }
    g->saves--;
    if (s->mask & 1) g->unpack = s->unpack, g->pack = s->pack;
    if (s->mask & 2) {
        g->unit = s->unit;
        for (unsigned i = 0; i < GW_ARRAYS; i++) g->array[i] = s->array[i];
    }
}

static inline void gw_GetPointerv(struct gw *g, uint32_t pname, void *out)
{
    *(const void **)out = pname == 0x808E ? g->array[GW_VERTEX].pointer : pname == 0x808F ? g->array[GW_NORMAL].pointer :
                          pname == 0x8090 ? g->array[GW_COLOR].pointer : pname == 0x8092 ? g->array[GW_TEXCOORD + g->unit].pointer :
                          pname == 0x0DF3 ? (const void *)g->select : 0;
}

/* ---- buffer objects: their bytes stay on the program's side, as its arrays do; what a draw uses is copied then.
   Only where the library can ask for memory: gw_alloc(bytes) and gw_free(pointer) defined before this file.
   Limit: GW_BUFFERS of them; mapping gives the memory itself, whatever access is asked. ---- */

#ifdef gw_alloc
static inline struct gw_buffer *gw_bound(struct gw *g, uint32_t target)
{
    const uint32_t name = target == 0x8892 ? g->bound[0] : target == 0x8893 ? g->bound[1] : 0;

    return name ? &g->buffer[name - 1] : 0;
}

static inline void gw_GenBuffers(struct gw *g, uint32_t n, void *out)
{
    for (uint32_t i = 0, k = 0; i < n; i++) {
        while (k < GW_BUFFERS && g->buffer[k].used) k++;
        ((uint32_t *)out)[i] = k < GW_BUFFERS ? (g->buffer[k].used = 1, k + 1) : 0;
    }
}

static inline void gw_DeleteBuffers(struct gw *g, uint32_t n, const void *names)
{
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t name = ((const uint32_t *)names)[i];

        if (name - 1 >= GW_BUFFERS) continue;
        if (g->buffer[name - 1].data) gw_free(g->buffer[name - 1].data);
        g->buffer[name - 1] = (struct gw_buffer){ 0 };
        for (unsigned k = 0; k < 2; k++) if (g->bound[k] == name) g->bound[k] = 0;
        for (unsigned k = 0; k < GW_ARRAYS; k++)        /* an array that was in it has nothing to draw from */
            if (g->array[k].buffer == name) g->array[k].buffer = 0, g->array[k].pointer = 0;
    }
}

static inline void gw_BindBuffer(struct gw *g, uint32_t target, uint32_t name)
{
    if (name > GW_BUFFERS || (target != 0x8892 && target != 0x8893)) { g->dropped++; return; }
    if (name) g->buffer[name - 1].used = 1;
    g->bound[target == 0x8893] = name;
}

static inline void gw_BufferData(struct gw *g, uint32_t target, uint32_t size, const void *data, uint32_t usage)
{
    struct gw_buffer *b = gw_bound(g, target);

    (void)usage;
    if (!b) { g->dropped++; return; }
    if (b->data) gw_free(b->data);
    b->data = size ? gw_alloc(size) : 0;
    b->size = b->data ? size : 0;
    if (b->data && data) __builtin_memcpy(b->data, data, size);
}

static inline void gw_BufferSubData(struct gw *g, uint32_t target, uint32_t offset, uint32_t size, const void *data)
{
    struct gw_buffer *b = gw_bound(g, target);

    if (!b || !b->data || offset > b->size || size > b->size - offset) { g->dropped++; return; }
    __builtin_memcpy(b->data + offset, data, size);
}

static inline void gw_GetBufferSubData(struct gw *g, uint32_t target, uint32_t offset, uint32_t size, void *data)
{
    struct gw_buffer *b = gw_bound(g, target);

    if (!b || !b->data || offset > b->size || size > b->size - offset) { g->dropped++; return; }
    __builtin_memcpy(data, b->data + offset, size);
}

static inline void *gw_MapBufferRange(struct gw *g, uint32_t target, uint32_t offset, uint32_t length, uint32_t access)
{
    struct gw_buffer *b = gw_bound(g, target);

    (void)access;
    return b && b->data && offset <= b->size && length <= b->size - offset ? b->data + offset : 0;
}
static inline void *gw_MapBuffer(struct gw *g, uint32_t target, uint32_t access) { return gw_MapBufferRange(g, target, 0, 0, access); }
static inline uint32_t gw_UnmapBuffer(struct gw *g, uint32_t target) { return gw_bound(g, target) != 0; }

static inline void gw_GetBufferParameteriv(struct gw *g, uint32_t target, uint32_t value, void *out)
{
    const struct gw_buffer *b = gw_bound(g, target);

    /* its size; else how it is used (GL_STATIC_DRAW) or reached (GL_READ_WRITE); mapped: no */
    if (b) *(int32_t *)out = value == 0x8764 ? (int32_t)b->size : value == 0x8765 ? 0x88E4 : value == 0x88BB ? 0x88BA : 0;
}
#endif

#endif
