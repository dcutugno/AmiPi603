/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#pragma once
#include "ppc_screen.h"

/* Guest VRAM consists of non-contiguous 4 KiB pages. The firmware's
 * framebuffer has a fixed mode and pitch for the lifetime of the kernel.
 * Only core 0 renders, while the 68k is held. */
struct Pi5View {
    uint32_t width, height, depth, pitch, offset;
    const uint16_t *palette;    /* 8-bit screens: the guest palette as RGB565 (set through RTG 0x80/0x84) */
};

struct Pi5Scanout {
    uint32_t width, height, cols, rows, left, top;
    uint16_t source_x[1920];
    uint32_t low[256], high[256];
#if PI5_RTG_PROFILE
    unsigned reference;
#endif
    uint8_t line[1920 * 4];
    /* A rectangle of the guest's picture that another painter on this core owns (hole_w 0: none): never written here */
    uint32_t hole_x, hole_y, hole_w, hole_h;
    /* whole: that painter has the whole surface, the guest's picture is not painted at all. hole_offset: where the
       guest's picture was in its memory when the place was given; a guest that shows another screen gets it back. */
    uint32_t whole, hole_offset, offset;
#if PI5_SCAN_DELTA
    /* Only the HDMI owner on core 0 touches these cached bytes. */
    uint8_t previous[1080][3840] __attribute__((aligned(64)));
    unsigned cached_rows, overlay_rows, cooldown, written;
#if PI5_SCAN_AB
    unsigned baseline;
#endif
#endif
};

static inline int pi5_view_valid(const struct Pi5View *v)
{
    if (v->width < 320 || v->width > 1920 || v->height < 200 || v->height > 1200 ||
        (v->depth != 16 && v->depth != 32 && (v->depth != 8 || !v->palette))) return 0;
    uint32_t bytes = v->width * (v->depth / 8);
    return v->pitch >= bytes &&
           (uint64_t)v->offset + (uint64_t)(v->height - 1) * v->pitch + bytes <= 4096u * 4096u;
}

static inline void pi5_fit(struct Pi5Scanout *a, const struct Pi5Screen *s,
                           const struct Pi5View *v)
{
    /* The green channel is split between bytes. Bit replication lets us
     * expand each byte independently and OR the two words at scanout. */
    for (unsigned i = 0; i < 256; ++i) {
        unsigned b = i & 31, r = i >> 3;
        uint32_t lo = 0xff000000u | ((i >> 5) << 10) | (b << 3) | (b >> 2);
        uint32_t hi = ((r << 3) | (r >> 2)) << 16 | ((i & 7) << 13) | ((i & 6) << 7);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
        lo = __builtin_bswap32(lo);
        hi = __builtin_bswap32(hi);
#endif
        a->low[i] = lo;
        a->high[i] = hi;
    }
    a->width = a->cols = v->width;
    a->hole_w = a->whole = 0;
#if PI5_SCAN_DELTA
    a->cached_rows = a->cooldown = 0;
#endif
    a->height = a->rows = v->height;
    if (a->cols > s->width || a->rows > s->height) {
        if (s->width * v->height <= s->height * v->width) {
            a->cols = s->width;
            a->rows = s->width * v->height / v->width;
        } else {
            a->rows = s->height;
            a->cols = s->height * v->width / v->height;
        }
    }
    a->left = (s->width - a->cols) / 2;
    a->top = (s->height - a->rows) / 2;
    for (unsigned x = 0; x < a->cols; ++x)
        a->source_x[x] = (uint16_t)((x * v->width + v->width / 2) / a->cols);
    for (unsigned y = 0; y < s->height; ++y) {
        volatile uint32_t *p = (volatile uint32_t *)(s->base + y * s->pitch);
        for (unsigned x = 0; x < s->pitch / 4; ++x) p[x] = 0;
    }
}

/* The hole in row y of the guest's picture: its width in pixels (0: none) and where it starts */
static inline unsigned pi5_hole(const struct Pi5Scanout *a, unsigned y, unsigned *x)
{
    if (!a->hole_w || y - a->hole_y >= a->hole_h) return 0;
    *x = a->hole_x;
    return a->hole_w;
}

static inline void pi5_vram_row(uint8_t *dst, uint8_t *const *pages, uint32_t at, uint32_t n)
{
    while (n) {
        uint32_t part = 4096 - (at & 4095);
        if (part > n) part = n;
        const uint8_t *page = pages[at >> 12];
        if (page) __builtin_memcpy(dst, page + (at & 4095), part);
        else __builtin_memset(dst, 0, part);
        at += part;
        dst += part;
        n -= part;
    }
}

/* Aligned 32-bit pixels never straddle guest pages. Stream directly into
 * the framebuffer without staging a second 8 MiB copy for each HD frame. */
static inline void pi5_present32(volatile uint32_t *dst, uint8_t *const *pages,
                                 uint32_t at, unsigned pixels)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    const uint32_t alpha = 0xffu;
#else
    const uint32_t alpha = 0xff000000u;
#endif
    while (pixels) {
        unsigned off = at & 4095;
        unsigned n = (4096 - off) / 4;
        if (n > pixels) n = pixels;
        const uint8_t *page = pages[at >> 12];
        if (page) {
            for (unsigned x = 0; x < n; ++x) {
                uint32_t pixel;
                __builtin_memcpy(&pixel, page + off + 4*x, 4);
                dst[x] = pixel | alpha;
            }
        } else {
            for (unsigned x = 0; x < n; ++x) dst[x] = alpha;
        }
        dst += n;
        at += n * 4;
        pixels -= n;
    }
}

/* Only use for even offsets. A pixel can never straddle pages here. */
static inline void pi5_present565(const struct Pi5Scanout *a, volatile uint32_t *dst,
                                  uint8_t *const *pages, uint32_t at, unsigned pixels)
{
    while (pixels) {
        unsigned off = at & 4095, n = (4096 - off) / 2;
        if (n > pixels) n = pixels;
        const uint8_t *page = pages[at >> 12];
        if (page) {
            const uint8_t *p = page + off;
            for (unsigned x = 0; x < n; ++x, p += 2)
                dst[x] = a->low[p[0]] | a->high[p[1]];
        } else {
            for (unsigned x = 0; x < n; ++x) dst[x] = a->low[0];
        }
        dst += n;
        at += n * 2;
        pixels -= n;
    }
}

#if PI5_SCAN_DELTA
/* Compare exact bytes, without reading the uncached HDMI surface. Only
 * compare within a mapped guest page. Source alignment is not guaranteed. */
static inline int pi5_same_span(const uint8_t *old, const uint8_t *src, unsigned n)
{
    while (n >= 64) {
        uint64_t diff = 0;
        for (unsigned i = 0; i < 64; i += 8) {
            uint64_t a, b;
            __builtin_memcpy(&a, old + i, 8);
            __builtin_memcpy(&b, src + i, 8);
            diff |= a ^ b;
        }
        if (diff) return 0;
        old += 64;
        src += 64;
        n -= 64;
    }
    for (unsigned i = 0; i < n; ++i)
        if (old[i] != src[i]) return 0;
    return 1;
}

static inline void pi5_delta_row(struct Pi5Scanout *a, volatile uint32_t *dst,
                                 uint8_t *const *pages, uint32_t at, unsigned y)
{
    unsigned hole_x = 0;
    const unsigned hole = 2 * pi5_hole(a, y, &hole_x), hole_at = 2 * hole_x;   /* in bytes of the row */
    for (unsigned x = 0; x < 3840;) {
        unsigned off = at & 4095, n = 4096 - off;
        if (n > 256) n = 256;
        if (n > 3840 - x) n = 3840 - x;
        const uint8_t *page = pages[at >> 12];
        uint8_t *saved = a->previous[y] + x;
        if (hole && x < hole_at + hole && x + n > hole_at) {
            /* The span touches the hole: its pixels outside are painted every time, those inside never.
             * What is remembered of the inside goes stale; the rows are painted anew when the hole ends. */
            for (unsigned i = 0; i < n; i += 2) {
                if (x + i - hole_at < hole) continue;
                uint8_t lo = page ? page[off + i] : 0;
                uint8_t hi = page ? page[off + i + 1] : 0;
                saved[i] = lo;
                saved[i+1] = hi;
                dst[(x + i) / 2] = a->low[lo] | a->high[hi];
            }
            x += n;
            at += n;
            continue;
        }
        if (y >= a->cached_rows || y < a->overlay_rows || !page || !pi5_same_span(saved, page + off, n)) {
            /* Render the same snapshot we remember, even if PPC is writing. */
            unsigned i = 0;
            if (page) {
                /* Expand the bytes just loaded, avoiding a reload from
                 * the snapshot and a memcpy call per changed block. */
                for (; i + 8 <= n; i += 8) {
                    uint8_t bytes[8];
                    __builtin_memcpy(bytes, page + off + i, 8);
                    __builtin_memcpy(saved + i, bytes, 8);
                    for (unsigned k = 0; k < 8; k += 2)
                        dst[(x + i + k) / 2] = a->low[bytes[k]] | a->high[bytes[k+1]];
                }
            }
            for (; i < n; i += 2) {
                uint8_t lo = page ? page[off + i] : 0;
                uint8_t hi = page ? page[off + i + 1] : 0;
                saved[i] = lo;
                saved[i+1] = hi;
                dst[(x + i) / 2] = a->low[lo] | a->high[hi];
            }
            a->written += n / 2;
        }
        x += n;
        at += n;
    }
}
#endif

/* R5G6B5PC and B8G8R8A8 in guest memory, little-endian RGB565 or XRGB8888
 * in the firmware buffer. Do not copy the undefined guest alpha byte. */
static inline void pi5_present(struct Pi5Scanout *a, const struct Pi5Screen *s,
                               const struct Pi5View *v, uint8_t *const *pages)
{
    if (!s->base || !pi5_view_valid(v)) return;
    if (a->width != v->width || a->height != v->height) pi5_fit(a, s, v);
    a->offset = v->offset;
    if (a->hole_w && a->hole_offset != v->offset) {     /* the guest shows another screen of the same size */
        if (a->whole) pi5_fit(a, s, v);
        a->hole_w = 0;
#if PI5_SCAN_DELTA
        a->cached_rows = 0;
#endif
    }
    if (a->whole) return;
    const unsigned bytes = v->depth / 8;
#if PI5_SCAN_DELTA
    if (v->depth == 16 && v->width == 1920 && v->height == 1080 &&
        s->width == 1920 && s->height == 1080 && s->bytes == 4 &&
        v->pitch == 3840 && !(v->offset & 1) && !a->cooldown
#if PI5_SCAN_AB
        && !a->baseline
#endif
    ) {
        /* Populate an eighth of the shadow per refresh. The rest of the
         * frame is still displayed immediately via the original path. */
        unsigned end = a->cached_rows + 135;
        if (end > 1080) end = 1080;
        a->written = 0;
        unsigned y = 0;
        for (; y < end; ++y) {
            pi5_delta_row(a, (volatile uint32_t *)(s->base + y*s->pitch),
                          pages, v->offset + y*3840, y);
            /* Only count changes in rows that already had a snapshot. */
            if (y < a->cached_rows && a->written > 1920*1080/4) {
                a->cooldown = 30;
                ++y;
                break;
            }
        }
        a->cached_rows = a->cooldown ? 0 : y;
        for (; y < 1080; ++y) {
            volatile uint32_t *row = (volatile uint32_t *)(s->base + y*s->pitch);
            unsigned hx = 0, hw = pi5_hole(a, y, &hx);
            pi5_present565(a, row, pages, v->offset + y*3840, hw ? hx : 1920);
            if (hw && hx + hw < 1920)
                pi5_present565(a, row + hx + hw, pages, v->offset + y*3840 + 2*(hx + hw), 1920 - hx - hw);
            a->written += 1920;
        }
        a->overlay_rows = 0;
        return;
    }
    if (a->cooldown) --a->cooldown;
    a->cached_rows = a->overlay_rows = 0;
    a->written = a->rows * a->cols;
#endif
    for (unsigned y = 0; y < a->rows; ++y) {
        unsigned sy = (y * v->height + v->height / 2) / a->rows;
        const uint32_t at = v->offset + sy * v->pitch;
        volatile uint8_t *dst = s->base + (a->top + y) * s->pitch + a->left * s->bytes;
        /* A hole is only given while the picture is shown one to one, so row y of the surface is row y of the guest */
        unsigned hx = 0, hw = pi5_hole(a, y, &hx);
        if (bytes == 2 && s->bytes == 4 && a->cols == v->width && !(at & 1)
#if PI5_RTG_PROFILE
            && !a->reference
#endif
        ) {
            pi5_present565(a, (volatile uint32_t *)dst, pages, at, hw ? hx : a->cols);
            if (hw && hx + hw < a->cols)
                pi5_present565(a, (volatile uint32_t *)dst + hx + hw, pages, at + 2*(hx + hw), a->cols - hx - hw);
            continue;
        }
        if (bytes == 4 && s->bytes == 4 && a->cols == v->width && !(at & 3)) {
            pi5_present32((volatile uint32_t *)dst, pages, at, hw ? hx : a->cols);
            if (hw && hx + hw < a->cols)
                pi5_present32((volatile uint32_t *)dst + hx + hw, pages, at + 4*(hx + hw), a->cols - hx - hw);
            continue;
        }
        pi5_vram_row(a->line, pages, at, v->width * bytes);
        for (unsigned x = 0; x < a->cols; ++x) {
            if (x - hx < hw) continue;
            const uint8_t *p = a->line + bytes * a->source_x[x];
            unsigned b, g, r;
            if (bytes == 4) {
                b = p[0]; g = p[1]; r = p[2];
            } else {
                /* 8 bits go through the palette to RGB565, like the Pi 4 RTGFrame */
                unsigned c = bytes == 1 ? v->palette[p[0]] : (unsigned)(p[0] | p[1] << 8);
                b = (c & 31) << 3; b |= b >> 5;
                g = ((c >> 5) & 63) << 2; g |= g >> 6;
                r = (c >> 11) << 3; r |= r >> 5;
            }
            if (s->bytes == 2) {
                uint16_t pixel = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
                pixel = __builtin_bswap16(pixel);
#endif
                ((volatile uint16_t *)dst)[x] = pixel;
            } else {
                uint32_t pixel = 0xff000000u | r << 16 | g << 8 | b;
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
                pixel = __builtin_bswap32(pixel);
#endif
                ((volatile uint32_t *)dst)[x] = pixel;
            }
        }
    }
}
