/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
/* Synchronous RGB565PC composite. No GPU pointers are derived from guest data.
 * Mailbox: source, destination, mask, three pitches, width:height, alpha, flags.
 * Flags: 1 submit, 2 mask, 4 source in VRAM, 8 mask in VRAM. Destination is
 * always a VRAM offset. Bit 16 requests status 2 on a missing guest mapping. Effective-address inputs must remain locked until return. */
static unsigned comp_stats[12];
#if PI5_RTG_PROFILE
/* Last completed job, read by the test guest between submissions on the same core. */
static unsigned comp_phase[9];
#define COMP_MARK(name) uint64_t name = gpuTicks()
#else
#define COMP_MARK(name) ((void)0)
#endif
struct CompSurface {
    uint8_t *page[4096];
    unsigned offset, pitch;
};
static struct CompSurface comp_src, comp_dst, comp_mask;

static int compPin(struct CompSurface *s, unsigned base, unsigned pitch, unsigned bytes,
                   unsigned rows, Rtg3dMap map, uint8_t *const *vram, unsigned *miss)
{
    uint64_t length = (uint64_t)(rows - 1) * pitch + bytes;
    unsigned offset = base & 4095;
    if (pitch < bytes || pitch > 65535 || length + offset > RTG3D_VIDEO_BYTES ||
        length + base > (vram ? RTG3D_VIDEO_BYTES : UINT64_C(0x100000000))) return 0;
    for (unsigned i = 0; i * 4096 < length + offset; i++) {
        unsigned ea = (base & ~4095u) + i * 4096;
        s->page[i] = vram ? vram[ea >> 12] : map(ea, 0);
        if (!s->page[i]) {
            if (!vram) *miss = 1;
            return 0;
        }
    }
    s->offset = offset;
    s->pitch = pitch;
    return 1;
}

static void compRows(struct CompSurface *s, uint8_t *raster, unsigned pitch,
                     unsigned w, unsigned h, unsigned write)
{
    for (unsigned y = 0; y < h; y++) {
        unsigned at = s->offset + s->pitch * y;
        for (unsigned x = 0; x < w * 2;) {
            unsigned n = min(w * 2 - x, 4096 - ((at + x) & 4095));
            uint8_t *p = s->page[(at + x) >> 12] + ((at + x) & 4095);
            if (write) copyRow(p, raster + x, n, 0);
            else copyRow(raster + x, p, n, 0);
            x += n;
        }
        raster += pitch;
    }
}

#if PI5_UIF565
#include "rtg_uif565.h"

/* Complete a 1 KiB UIF block before moving to the next column. No speculative
 * reads across disjoint guest pages. Edge pixels use the original conversion. */
static void compUpload(uint8_t *out, unsigned w, unsigned h, unsigned alpha, unsigned mask)
{
    for (unsigned by = 0; by < h; by += 8) {
        for (unsigned bx = 0; bx < w; bx += 32) {
            uint8_t *tile = out + v3dUifOffset(h, bx, by);
            unsigned width = min(w - bx, 32);
            for (unsigned y = by; y < min(by + 8, h); ++y) {
                unsigned src = comp_src.offset + y * comp_src.pitch + bx * 2;
                unsigned ma = comp_mask.offset + y * comp_mask.pitch + bx;
                if (width == 32 && (src & 4095) <= 4096 - 64 &&
                    (!mask || (ma & 4095) <= 4096 - 32)) {
                    const uint8_t *p = comp_src.page[src >> 12] + (src & 4095);
                    const uint8_t *m = mask ? comp_mask.page[ma >> 12] + (ma & 4095) : 0;
                    pi5UifRow(tile + (y & 4) * 32 + (y & 3) * 16, p, m, alpha);
                    continue;
                }
                for (unsigned x = 0; x < width; ++x, src += 2, ++ma) {
                    const uint8_t *p = comp_src.page[src >> 12] + (src & 4095);
                    unsigned c = p[0] | (p[1] << 8);
                    unsigned r = c >> 11, g = (c >> 5) & 63, b = c & 31;
                    uint8_t *d = out + v3dUifOffset(h, bx + x, y);
                    d[0] = (r << 3) | (r >> 2);
                    d[1] = (g << 2) | (g >> 4);
                    d[2] = (b << 3) | (b >> 2);
                    d[3] = mask ? (comp_mask.page[ma >> 12][ma & 4095] * alpha + 127) / 255 : alpha;
                }
            }
        }
    }
}

#else
/* Convert to forced UIF RGBA8 in 4x4 utiles. No per-pixel MMU walk.
 * Expand exactly by bit replication so the full-alpha round trip is lossless. */
static void compUpload(uint8_t *out, unsigned w, unsigned h, unsigned alpha, unsigned mask)
{
    for (unsigned y = 0; y < h; y++) {
        unsigned src = comp_src.offset + y * comp_src.pitch;
        unsigned ma = comp_mask.offset + y * comp_mask.pitch;
        for (unsigned x = 0; x < w; x += 4) {
            uint8_t *d = out + v3dUifOffset(h, x, y);
            for (unsigned i = 0; i < min(4, w - x); i++, d += 4, src += 2, ma++) {
                const uint8_t *p = comp_src.page[src >> 12] + (src & 4095);
                unsigned c = p[0] | (p[1] << 8);
                unsigned r = c >> 11, g = (c >> 5) & 63, b = c & 31;
                d[0] = (r << 3) | (r >> 2);
                d[1] = (g << 2) | (g >> 4);
                d[2] = (b << 3) | (b >> 2);
                d[3] = mask ? (comp_mask.page[ma >> 12][ma & 4095] * alpha + 127) / 255 : alpha;
            }
        }
    }
}

#endif

#if PI5_MASK565
#include "rtg_mask565.h"
static void compMask565(uint8_t *temp, unsigned pitch, unsigned w, unsigned h, unsigned alpha)
{
    compRows(&comp_dst, temp, pitch, w, h, 0);
    for (unsigned y = 0; y < h; ++y) {
        unsigned src = comp_src.offset + y * comp_src.pitch;
        unsigned ma = comp_mask.offset + y * comp_mask.pitch;
        for (unsigned x = 0; x < w;) {
            unsigned n = min(w-x, (4096 - (src & 4095)) / 2);
            n = min(n, 4096 - (ma & 4095));
            const uint8_t *s = comp_src.page[src >> 12] + (src & 4095);
            const uint8_t *m = comp_mask.page[ma >> 12] + (ma & 4095);
            uint8_t *dst = temp + y * pitch + x * 2;
            if (n >= 8) pi5MaskSpan(dst, s, m, alpha, n & ~7u);
            for (unsigned k = n & ~7u; k < n; ++k)
                mask565Pixel(dst + 2*k, s + 2*k, m[k], alpha);
            src += 2*n;
            ma += n;
            x += n;
        }
    }
    compRows(&comp_dst, temp, pitch, w, h, 1);
}
#endif

static void compQuad(uint8_t *arena, struct V3dJob *j)
{
    static const unsigned corner[] = {0, 1, 2, 2, 1, 3};
    uint32_t s[RTG3D_STATE_WORDS] = {0};
    s[0] = RTG3D_TEXTURE | RTG3D_BLEND_ENABLE;
    s[RTG3D_S_ENV] = RTG3D_REPLACE;
    s[RTG3D_S_SRC_FACTOR] = RTG3D_SRC_ALPHA;
    s[RTG3D_S_DST_FACTOR] = RTG3D_INV_SRC_ALPHA;
    s[RTG3D_S_COLOR_MASK] = 15;
    s[RTG3D_S_SCISSOR_W] = j->width;
    s[RTG3D_S_SCISSOR_H] = j->height;
    unsigned right = v3dFloatRatio(j->width, 1), bottom = v3dFloatRatio(j->height, 1);
    for (unsigned i = 0; i < 6; i++) {
        uint8_t *v = arena + G_VERTEX + i * 40;
        unsigned x = corner[i] & 1, y = corner[i] & 2;
        v3dStoreLe32(v, x ? right : 0);
        v3dStoreLe32(v + 4, y ? bottom : 0);
        v3dStoreLe32(v + 8, 0x3f000000);
        for (unsigned k = 12; k < 32; k += 4) v3dStoreLe32(v + k, 0x3f800000);
        v3dStoreLe32(v + 32, x ? 0x3f800000 : 0);
        v3dStoreLe32(v + 36, y ? 0x3f800000 : 0);
    }
    j->vertices = 6;
    struct V3dJobTexture tex = { G_COMPOSITE - G_TEXTURE, j->width, j->height, 0 };
    v3dJobDraw(arena, j, s, tex, 0, 6);
}

static unsigned compRun(const unsigned *a, Rtg3dMap map, uint8_t *const *pages)
{
    COMP_MARK(begin);
    unsigned w = a[6] >> 16, h = a[6] & 65535, alpha = a[7], flags = a[8];
    unsigned miss = 0, retry = flags & 16;
    flags &= ~16u;
    unsigned mask = flags & 2, blend = mask || alpha != 255;
    if (!w || !h || w > 1920 || h > 1080 || alpha > 255 || !(flags & 1) || flags > 15 ||
        ((a[0] | a[1] | a[3] | a[4]) & 1) ||
        !compPin(&comp_dst, a[1], a[4], w * 2, h, map, pages, &miss) ||
        !compPin(&comp_src, a[0], a[3], w * 2, h, map, flags & 4 ? pages : 0, &miss) ||
        (mask && !compPin(&comp_mask, a[2], a[5], w, h, map, flags & 8 ? pages : 0, &miss))) {
        /* No writes or dispatch before this point. Only a locked guest
         * source/mask with a missing translation may be touched again. */
        if (retry && miss) { comp_stats[10]++; return 2; }
        comp_stats[3]++;
        return 0;
    }
    if (initialize() || (pending && flush(FENCE))) { comp_stats[4]++; return 0; }
    COMP_MARK(pinned);
    struct V3dGuestIo *io = &v3d_guest_io;
    uint8_t *arena = io->arena;
    unsigned pitch = ((w + 31) & ~31u) * 2;
#if PI5_ARM_COPY565
    /* Opaque source-over is exactly a byte copy. Pin everything and drain
     * pending 3D work first. Snapshot the entire rectangle for physical
     * aliases, including guest page mappings with different virtual bases.
     * G_COMPOSITE is the existing CPU-written staging area. */
    if (!blend) {
        compRows(&comp_src, arena + G_COMPOSITE, pitch, w, h, 0);
        compRows(&comp_dst, arena + G_COMPOSITE, pitch, w, h, 1);
        comp_stats[0]++;
        comp_stats[11]++;
        return 1;
    }
#endif
#if PI5_MASK565
    if (mask) {
        compMask565(arena + G_COLOR, pitch, w, h, alpha);
        comp_stats[2]++;
        comp_stats[9]++;
        return 1;
    }
#endif
    struct V3dJob j = { .width=w, .height=h, .pitch=pitch, .color_format=RTG3D_RGB565_LE,
                        .color_only=1, .programs_ready=job.programs_ready };
    v3dJobStart(arena, &j);
    if (blend) compRows(&comp_dst, arena + G_COLOR, pitch, w, h, 0);
    COMP_MARK(loaded);
    if (blend) {
        compUpload(arena + G_COMPOSITE, w, h, alpha, mask);
        compQuad(arena, &j);
    } else {
        /* Opaque source-over is a tile load/store. Stage before any destination write. */
        compRows(&comp_src, arena + G_COMPOSITE, pitch, w, h, 0);
        j.raster_source = V3D_GUEST_VA + G_COMPOSITE;
    }
    COMP_MARK(uploaded);
    v3dJobFinish(arena, &j);
    io->op = 2;
    io->code_dirty = j.code_dirty;
    io->direct_count = io->mt_used = io->fog_used = io->factor_used = 0;
    io->width = io->color_w = w;
    io->height = io->color_h = h;
    io->color_x = io->color_y = 0;
    io->color_pitch = pitch;
    io->color_bpp = 2;
    io->image_bytes = pitch * h;
    io->texture_dirty = 1;
    io->texture_start = G_COMPOSITE - G_TEXTURE;
    io->texture_bytes = blend ? pitch * 2 * ((h + 7) & ~7u) : pitch * h;
    io->draws = j.draws;
    io->vertices = j.vertices;
    io->bcl_bytes = j.draws ? j.bcl_bytes : 0;
    io->rcl_bytes = j.rcl_bytes;
    COMP_MARK(built);
    if (dispatch()) { comp_stats[5]++; return 0; }
    COMP_MARK(rendered);
    job.programs_ready = 1;
    compRows(&comp_dst, arena + G_COLOR, pitch, w, h, 1);
#if PI5_RTG_PROFILE
    comp_phase[0] = pinned - begin;
    comp_phase[1] = loaded - pinned;
    comp_phase[2] = uploaded - loaded;
    comp_phase[3] = built - uploaded;
    comp_phase[4] = rendered - built;
    comp_phase[5] = gpuTicks() - rendered;
    comp_phase[6] = io->bin_ticks;
    comp_phase[7] = io->render_ticks;
    comp_phase[8]++;
#endif
    comp_stats[mask ? 2 : blend ? 1 : 0]++;
    comp_stats[6] += io->bin_ticks;
    comp_stats[7] += io->render_ticks;
    return 1;
}

#undef COMP_MARK

#if PI5_WATCH_HOST
/* Approximate progress. Single producer, independent atomic fields. */
static unsigned comp_watch[7];
void pi5_watch_comp(uint32_t *out)
{
    for (unsigned i=0;i<7;++i) out[i]=__atomic_load_n(&comp_watch[i],__ATOMIC_RELAXED);
}
#endif
unsigned rtgComposite(const unsigned *args, Rtg3dMap map, uint8_t *const *pages)
{
    unsigned expected = 0;
    if (!__atomic_compare_exchange_n(&active, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 0;
#if PI5_WATCH_HOST
    __atomic_store_n(&comp_watch[5],args[6],__ATOMIC_RELAXED);
    __atomic_store_n(&comp_watch[6],args[8]&2 ? 2 : args[7]==255 ? 1 : 3,__ATOMIC_RELAXED);
    __atomic_fetch_add(&comp_watch[3],1,__ATOMIC_RELAXED);
#endif
    unsigned result = compRun(args, map, pages);
#if PI5_WATCH_HOST
    for (unsigned i=0;i<3;++i) __atomic_store_n(&comp_watch[i],comp_stats[i],__ATOMIC_RELAXED);
    __atomic_fetch_add(&comp_watch[4],1,__ATOMIC_RELAXED);
#endif
    __atomic_store_n(&active, 0, __ATOMIC_RELEASE);
    return result;
}
