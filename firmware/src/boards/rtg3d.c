/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#ifndef RTG3D_HOST
#include "config.h"
#endif

#if defined(RTG3D_HOST) || PPC_BOARD
#include "rtg3d.h"
#include "rtg3d_combine.h"
#include "rtg3d_stencil.h"

_Static_assert(sizeof(float) == 4, "RTG3D requires IEEE binary32 floats");

/* None of this storage is guest video memory.
 * one context, contiguous first-fit texture allocations; fragmentation
 * can fail an upload before the pool is full. Release unused textures to retry. */
#define TEX_BLOCKS (RTG3D_TEXTURE_BYTES / 4096)
#define TEXELS_PER_BLOCK 1024u
#define UPLOAD_PAGES (RTG3D_MAX_TEXTURE * RTG3D_MAX_TEXTURE * 4 / 4096 + 1)

static uint32_t stencil_state[8];
static uint32_t fog[5], combine_state[RTG3D_COMBINE_WORDS];
enum Attribute { Z, Q, U, V, R, G, B, A, U1, V1, Q1, FOG_FACTOR, ATTRIBUTES };
struct Vertex { int32_t x, y; double a[ATTRIBUTES]; };
struct Level { uint32_t width, height, block, blocks; };
struct Texture { struct Level level[RTG3D_LEVELS]; };
struct Target { uint32_t offset, width, height, pitch, format; };
struct Box { int x0, y0, x1, y1; };

#ifdef RTG3D_HOST
static float depth[RTG3D_MAX_WIDTH * RTG3D_MAX_HEIGHT];
static uint32_t texels[RTG3D_TEXTURE_BYTES / 4];
#else
/* 16 MB of .bss does not fit under the image (it is linked 8 MB below the top of the address space: the board did
   not start). The two pools come from the heap on the first command buffer and are kept. */
#include "tlsf.h"
extern void *tlsf;
static float *depth;
static uint32_t *texels;
#endif
static struct Target target;
static uint32_t state[RTG3D_STATE_WORDS];
/* The working arrays in one block. In the firmware it comes from the heap as well: the image has about 12 MB of
   mapped room, and half a megabyte of .bss more put the last arrays outside it (the board died on the first draw). */
struct Pools {
    uint8_t stencil[RTG3D_MAX_WIDTH * RTG3D_MAX_HEIGHT];
    uint8_t used[TEX_BLOCKS];
    struct Texture textures[RTG3D_HANDLES];
    uint8_t commands[RTG3D_MAX_COMMAND_BYTES];
    uint8_t vertex_bytes[RTG3D_MAX_VERTICES * RTG3D_DUAL_VERTEX_WORDS * 4];
    uint8_t index_bytes[RTG3D_MAX_INDICES * 2];
    struct Vertex vertices[RTG3D_MAX_VERTICES];
    uint16_t indices[RTG3D_MAX_INDICES];
    const uint8_t* upload_pages[UPLOAD_PAGES];
};
#ifdef RTG3D_HOST
static struct Pools pools_storage, *pools = &pools_storage;
#else
static struct Pools *pools;
#endif
#define used (pools->used)
#define textures (pools->textures)
#define commands (pools->commands)
#define vertex_bytes (pools->vertex_bytes)
#define index_bytes (pools->index_bytes)
#define vertices (pools->vertices)
#define indices (pools->indices)
#define upload_pages (pools->upload_pages)
static uint8_t* const* video;
static Rtg3dMap guest_map;
static uint32_t work_left;
static int initialized;

static uint32_t word(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static float real(uint32_t bits)
{
    union { uint32_t u; float f; } value = { .u = bits };
    return value.f;
}

static int bounded(uint32_t bits, float low, float high)
{
    return (bits & 0x7f800000u) != 0x7f800000u && real(bits) >= low && real(bits) <= high;
}

static uint32_t smaller(uint32_t a, uint32_t b) { return a < b ? a : b; }
static int floorInt(double a) { int i = (int)a; return i - (a < i); }
static double clamp(double a, double low, double high) { return a < low ? low : (a > high ? high : a); }
static uint32_t channel(double a) { return (uint32_t)(clamp(a, 0, 255) + 0.5); }

static void unpack(uint32_t argb, double* c)
{
    c[0] = (argb >> 16) & 255;
    c[1] = (argb >> 8) & 255;
    c[2] = argb & 255;
    c[3] = argb >> 24;
}

static uint32_t pack(const double* c)
{
    return channel(c[3]) << 24 | channel(c[0]) << 16 | channel(c[1]) << 8 | channel(c[2]);
}

static int spend(uint32_t count)
{
    if (count > work_left) {
        return 0;
    }
    work_left -= count;
    return 1;
}

static int guestRead(uint32_t ea, uint32_t bytes, uint8_t* dst)
{
    if ((uint64_t)ea + bytes > 0x100000000ULL) {
        return RTG3D_BAD_VALUE;
    }
    while (bytes) {
        const uint8_t* src = guest_map(ea, 0);
        uint32_t n = smaller(bytes, 4096 - (ea & 4095));
        if (!src) {
            return RTG3D_UNMAPPED;
        }
        for (uint32_t i = 0; i < n; i++) {
            *dst++ = src[i];
        }
        ea += n;
        bytes -= n;
    }
    return RTG3D_OK;
}

static int targetMapped(const struct Target* t)
{
    uint32_t end = t->offset + (t->height - 1) * t->pitch + t->width * (t->format ? 4 : 2);
    for (uint32_t p = t->offset >> 12; p <= (end - 1) >> 12; p++) {
        if (!video[p]) {
            return RTG3D_UNMAPPED;
        }
    }
    return RTG3D_OK;
}

static struct Box clipBox(uint32_t x, uint32_t y, uint32_t w, uint32_t h, int scissor)
{
    struct Box b = { (int)x, (int)y, (int)(x + w), (int)(y + h) };
    if (scissor) {
        int sx = (int)state[RTG3D_S_SCISSOR_X], sy = (int)state[RTG3D_S_SCISSOR_Y];
        int ex = sx + (int)state[RTG3D_S_SCISSOR_W], ey = sy + (int)state[RTG3D_S_SCISSOR_H];
        if (b.x0 < sx) { b.x0 = sx; }
        if (b.y0 < sy) { b.y0 = sy; }
        if (b.x1 > ex) { b.x1 = ex; }
        if (b.y1 > ey) { b.y1 = ey; }
    }
    if (b.x1 > (int)target.width) { b.x1 = (int)target.width; }
    if (b.y1 > (int)target.height) { b.y1 = (int)target.height; }
    if (b.x1 < b.x0) { b.x1 = b.x0; }
    if (b.y1 < b.y0) { b.y1 = b.y0; }
    return b;
}

static uint32_t boxArea(struct Box b) { return (uint32_t)(b.x1 - b.x0) * (uint32_t)(b.y1 - b.y0); }

static uint8_t* pixel(int x, int y)
{
    uint32_t at = target.offset + (uint32_t)y * target.pitch + (uint32_t)x * (target.format ? 4 : 2);
    return video[at >> 12] + (at & 4095);
}

static void readPixel(const uint8_t* p, double* c)
{
    if (target.format == RTG3D_BGRA8) {
        c[0] = p[2]; c[1] = p[1]; c[2] = p[0]; c[3] = p[3];
    } else {
        uint32_t v = p[0] | (uint32_t)p[1] << 8;
        c[0] = ((v >> 11) * 255 + 15) / 31;
        c[1] = (((v >> 5) & 63) * 255 + 31) / 63;
        c[2] = ((v & 31) * 255 + 15) / 31;
        c[3] = 255;
    }
}

static void writePixel(uint8_t* p, const double* c, uint32_t mask)
{
    if (target.format == RTG3D_BGRA8) {
        if (mask & RTG3D_MASK_R) { p[2] = (uint8_t)channel(c[0]); }
        if (mask & RTG3D_MASK_G) { p[1] = (uint8_t)channel(c[1]); }
        if (mask & RTG3D_MASK_B) { p[0] = (uint8_t)channel(c[2]); }
        if (mask & RTG3D_MASK_A) { p[3] = (uint8_t)channel(c[3]); }
    } else {
        uint32_t v = p[0] | (uint32_t)p[1] << 8;
        if (mask & RTG3D_MASK_R) { v = (v & ~0xf800u) | ((channel(c[0]) * 31 + 127) / 255) << 11; }
        if (mask & RTG3D_MASK_G) { v = (v & ~0x07e0u) | ((channel(c[1]) * 63 + 127) / 255) << 5; }
        if (mask & RTG3D_MASK_B) { v = (v & ~0x001fu) | ((channel(c[2]) * 31 + 127) / 255); }
        p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    }
}

static int compare(uint32_t func, double src, double dst)
{
    switch (func) {
        case RTG3D_NEVER: return 0;
        case RTG3D_LESS: return src < dst;
        case RTG3D_EQUAL: return src == dst;
        case RTG3D_LEQUAL: return src <= dst;
        case RTG3D_GREATER: return src > dst;
        case RTG3D_NOTEQUAL: return src != dst;
        case RTG3D_GEQUAL: return src >= dst;
        default: return 1;
    }
}

static double factor(uint32_t f, int c, const double* src, const double* dst)
{
    switch (f) {
        case RTG3D_ZERO: return 0;
        case RTG3D_ONE: return 1;
        case RTG3D_SRC_COLOR: return src[c] / 255;
        case RTG3D_INV_SRC_COLOR: return 1 - src[c] / 255;
        case RTG3D_DST_COLOR: return dst[c] / 255;
        case RTG3D_INV_DST_COLOR: return 1 - dst[c] / 255;
        case RTG3D_SRC_ALPHA: return src[3] / 255;
        case RTG3D_INV_SRC_ALPHA: return 1 - src[3] / 255;
        case RTG3D_DST_ALPHA: return dst[3] / 255;
        case RTG3D_INV_DST_ALPHA: return 1 - dst[3] / 255;
        default: return c == 3 ? 1 : (src[3] < 255 - dst[3] ? src[3] : 255 - dst[3]) / 255;
    }
}

static int texCoord(int n, int size, uint32_t wrap)
{
    if (wrap == RTG3D_REPEAT) {
        return n < 0 ? n + size : (n >= size ? n - size : n);
    }
    return n < 0 ? 0 : (n >= size ? size - 1 : n);
}

static void texel(const struct Level* l, int x, int y, const uint32_t* sampler, double* c)
{
    x = texCoord(x, (int)l->width, sampler[1]);
    y = texCoord(y, (int)l->height, sampler[2]);
    unpack(texels[l->block * TEXELS_PER_BLOCK + (uint32_t)y * l->width + (uint32_t)x], c);
}

static void sampleLevel(const struct Level* l, double u, double v, unsigned linear, const uint32_t* sampler, double* c)
{
    u = clamp(u, -16384, 16384);
    v = clamp(v, -16384, 16384);
    u = sampler[1] == RTG3D_REPEAT ? u - floorInt(u) : clamp(u, 0, 1);
    v = sampler[2] == RTG3D_REPEAT ? v - floorInt(v) : clamp(v, 0, 1);
    u *= l->width;
    v *= l->height;
    if (!linear) {
        texel(l, floorInt(u), floorInt(v), sampler, c);
    } else {
        double t[4][4];
        int x = floorInt(u - 0.5), y = floorInt(v - 0.5);
        double fx = u - 0.5 - x, fy = v - 0.5 - y;
        texel(l, x, y, sampler, t[0]); texel(l, x + 1, y, sampler, t[1]);
        texel(l, x, y + 1, sampler, t[2]); texel(l, x + 1, y + 1, sampler, t[3]);
        for (int k = 0; k < 4; k++) {
            c[k] = (t[0][k] * (1 - fx) + t[1][k] * fx) * (1 - fy) +
                   (t[2][k] * (1 - fx) + t[3][k] * fx) * fy;
        }
    }
}

static double textureLog2(double v)
{
    // Bounded log2 for software LOD: range reduction then atanh series, no libc dependency.
    int exponent = 0;
    while (v >= 2 && exponent < 64) { v *= .5; exponent++; }
    while (v < 1 && exponent > -64) { v *= 2; exponent--; }
    double x = (v - 1) / (v + 1), term = x, sum = 0;
    for (unsigned n = 1; n <= 17; n += 2) { sum += term / n; term *= x * x; }
    return exponent + sum * 2.8853900817779268;
}
static void sample(double u, double v, double rho2, unsigned handle, const uint32_t* sampler, double* c)
{
    const struct Level* levels = textures[handle - 1].level;
    unsigned filter = sampler[0], mip = rtg3dMipFilter(filter), last = 0;
    while (last + 1 < RTG3D_LEVELS && levels[last + 1].blocks) { last++; }
    unsigned linear = rho2 > 1 ? rtg3dMinLinear(filter) : rtg3dMagLinear(filter);
    double lod = mip && rho2 > 1 ? clamp(textureLog2(rho2) * .5, 0, last) : 0;
    unsigned level = (unsigned)(lod + (mip == 1 ? .5 : 0));
    sampleLevel(levels + level, u, v, linear, sampler, c);
    if (mip == 2 && level < last) {
        double next[4], f = lod - level;
        sampleLevel(levels + level + 1, u, v, linear, sampler, next);
        for (unsigned k = 0; k < 4; k++) { c[k] += (next[k] - c[k]) * f; }
    }
}

static double fogExp(double x)
{
    if (x >= 88) { return 0; }
    unsigned n = (unsigned)(x * 1.4426950408889634);
    double r = x - n * .6931471805599453, sum = 1, term = 1;
    for (unsigned i = 1; i <= 12; i++) { term *= -r / i; sum += term; }
    for (unsigned i = 0; i < n; i++) { sum *= .5; }
    return sum;
}
static void sampleUnit(const double* a, const double* dx, const double* dy, int perspective,
                       unsigned u, unsigned v, unsigned q, unsigned handle, const uint32_t* sampler, double* t)
{
    double reciprocal = perspective ? 1 / a[q] : 1, rho2 = 0;
    if (dx && dy && sampler[0] >= 16) {
        const struct Level* base = textures[handle - 1].level;
        const double* derivatives[2] = { dx, dy };
        for (unsigned i = 0; i < 2; i++) {
            const double* d = derivatives[i];
            double du = perspective ? (d[u] - a[u] * reciprocal * d[q]) * reciprocal : d[u];
            double dv = perspective ? (d[v] - a[v] * reciprocal * d[q]) * reciprocal : d[v];
            du *= base->width; dv *= base->height;
            double length = du * du + dv * dv;
            if (length > rho2) { rho2 = length; }
        }
    }
    sample(a[u] * reciprocal, a[v] * reciprocal, rho2, handle, sampler, t);
}
static double combineArgument(unsigned argument, unsigned channel, const double source[5][4])
{
    double v = source[argument & 7][argument & 8 ? 3 : channel];
    return argument & 16 ? 1 - v : v;
}
static void combineColors(double* color, const double* t0, const double* t1)
{
    double source[5][4];
    for (unsigned k = 0; k < 4; k++) {
        source[0][k] = source[1][k] = color[k] / 255;
        source[2][k] = t0[k] / 255; source[3][k] = t1[k] / 255;
    }
    unsigned alive[2] = { 1, 1 };
    for (unsigned stage = 0; stage < 2; stage++) {
        const uint32_t* s = combine_state + 4 + stage * 11;
        for (unsigned k = 0; k < 4; k++) { source[4][k] = ((s[10] >> (k == 3 ? 24 : 16 - 8*k)) & 255) / 255.0; }
        double out[4];
        for (unsigned k = 0; k < 4; k++) { out[k] = source[0][k]; }
        for (unsigned part = 0; part < 2; part++) {
            unsigned op = s[part]; alive[part] &= !!op;
            if (!alive[part] || (part && s[0] == 11 && alive[0])) { continue; }
            for (unsigned k = part ? 3 : 0; k < (part || op == 11 ? 4u : 3u); k++) {
                double a = combineArgument(s[2+3*part], k, source);
                double b = combineArgument(s[3+3*part], k, source);
                double c = combineArgument(s[4+3*part], k, source), v = 0;
                switch (op) {
                    case 1: v = a; break; case 2: v = b; break; case 3: v = c; break;
                    case 4: v = a*b; break; case 5: v = a+b; break; case 6: v = a-b; break;
                    case 7: v = a+b-.5; break; case 8: v = c*a+(1-c)*b; break; case 9: v = a*b+c; break;
                    default:
                        for (unsigned j = 0; j < 3; j++) {
                            v += combineArgument(s[2], j, source) * combineArgument(s[3], j, source);
                        }
                }
                out[k] = clamp(v * s[8+part], 0, 1);
            }
        }
        for (unsigned k = 0; k < 4; k++) { source[0][k] = out[k]; }
    }
    for (unsigned k = 0; k < 4; k++) { color[k] = source[0][k] * 255; }
}

static void fragment(int x, int y, const double* a, int perspective, const double* dx, const double* dy)
{
    uint32_t flags = state[RTG3D_S_FLAGS];
    uint32_t di = (uint32_t)y * target.width + (uint32_t)x;
    float z = (float)clamp(a[Z], 0, 1);
    double src[4], dst[4], out[4];
    unsigned zpass = !(flags & RTG3D_DEPTH_TEST) || compare(state[RTG3D_S_DEPTH_FUNC], z, depth[di]);
    if (!stencil_state[0] && !zpass) { return; }
    for (int k = 0; k < 4; k++) { src[k] = clamp(a[R + k], 0, 255); }
    if (flags & RTG3D_TEXTURE) {
        double t[4], env[4];
        /* very thin, distant triangles can lose precision in incremental q. */
        if (perspective && !(a[Q] > 0)) { return; }
        /* Exact perspective needs one reciprocal per covered sample; affine and
         * constant-q primitives take the divide-free path. Attributes increment
         * across spans. No per-pixel guest mapping or function-pointer calls. */
        sampleUnit(a, dx, dy, perspective, U, V, Q, state[1], state + 4, t);
        if (flags & RTG3D_COMBINE) {
            double other[4] = { 255, 255, 255, 255 };
            if (flags & RTG3D_TEXTURE1) {
                if (!(a[Q1] > 0)) { return; }
                sampleUnit(a, dx, dy, !!(flags & RTG3D_PERSPECTIVE), U1, V1, Q1,
                           combine_state[0], combine_state + 1, other);
            }
            combineColors(src, t, other);
        } else {
        unpack(state[RTG3D_S_ENV_COLOR], env);
        for (int k = 0; k < 4; k++) {
            switch (state[RTG3D_S_ENV]) {
                case RTG3D_REPLACE: src[k] = t[k]; break;
                case RTG3D_MODULATE: src[k] *= t[k] / 255; break;
                case RTG3D_DECAL:
                    if (k < 3) { src[k] = src[k] * (1 - t[3] / 255) + t[k] * t[3] / 255; }
                    break;
                case RTG3D_BLEND:
                    src[k] = k == 3 ? src[k] * t[k] / 255 :
                        src[k] * (1 - t[k] / 255) + env[k] * t[k] / 255;
                    break;
            }
        }
    }
    }
    if (flags & RTG3D_FOG) {
        double factor;
        if (fog[0] == 4) { factor = clamp(a[FOG_FACTOR], 0, 1); }
        else if (fog[0] == 1) { factor = clamp(a[Q] * real(fog[1]) + real(fog[2]), 0, 1); }
        else {
            double distance = real(fog[3]) / a[Q];
            factor = fogExp(fog[0] == 3 ? distance * distance : distance);
        }
        for (unsigned k = 0; k < 3; k++) { src[k] = src[k] * factor + ((fog[4] >> (16-8*k)) & 255) * (1-factor); }
    }
    for (int k = 0; k < 4; k++) { src[k] = channel(src[k]); }
    if ((flags & RTG3D_ALPHA_TEST) && !compare(state[RTG3D_S_ALPHA_FUNC], src[3], state[RTG3D_S_ALPHA_REF])) {
        return;
    }
    if (stencil_state[0]) {
        uint8_t* st = pools->stencil + di;
        unsigned pass = compare(stencil_state[1], stencil_state[2] & stencil_state[3], *st & stencil_state[3]);
        *st = rtg3dStencilOp(*st, stencil_state[pass ? (zpass ? 7 : 6) : 5], stencil_state[2], stencil_state[4]);
        if (!pass) { return; }
    }
    if (!zpass) { return; }
    uint8_t* p = pixel(x, y);
    if (flags & RTG3D_BLEND_ENABLE) {
        readPixel(p, dst);
        for (int k = 0; k < 4; k++) {
            out[k] = src[k] * factor(state[RTG3D_S_SRC_FACTOR], k, src, dst) +
                     dst[k] * factor(state[RTG3D_S_DST_FACTOR], k, src, dst);
        }
    } else {
        for (int k = 0; k < 4; k++) { out[k] = src[k]; }
    }
    writePixel(p, out, state[RTG3D_S_COLOR_MASK]);
    if (flags & RTG3D_DEPTH_WRITE) { depth[di] = z; }
}

static int64_t edge(const struct Vertex* a, const struct Vertex* b, int32_t x, int32_t y)
{
    return (int64_t)(b->x - a->x) * (y - a->y) - (int64_t)(b->y - a->y) * (x - a->x);
}

static int topLeft(const struct Vertex* a, const struct Vertex* b)
{
    return b->y < a->y || (b->y == a->y && b->x > a->x);
}

static struct Box primitiveBox(const struct Vertex* a, const struct Vertex* b, const struct Vertex* c)
{
    struct Box clip = clipBox(0, 0, target.width, target.height, 1);
    int32_t min_x = a->x, max_x = a->x, min_y = a->y, max_y = a->y;
    const struct Vertex* v[2] = { b, c };
    for (int i = 0; i < 2; i++) {
        if (v[i]->x < min_x) { min_x = v[i]->x; }
        if (v[i]->x > max_x) { max_x = v[i]->x; }
        if (v[i]->y < min_y) { min_y = v[i]->y; }
        if (v[i]->y > max_y) { max_y = v[i]->y; }
    }
    int x0 = floorInt(min_x / 256.0), x1 = floorInt(max_x / 256.0) + 1;
    int y0 = floorInt(min_y / 256.0), y1 = floorInt(max_y / 256.0) + 1;
    if (clip.x0 < x0) { clip.x0 = x0; }
    if (clip.y0 < y0) { clip.y0 = y0; }
    if (clip.x1 > x1) { clip.x1 = x1; }
    if (clip.y1 > y1) { clip.y1 = y1; }
    if (clip.x1 < clip.x0) { clip.x1 = clip.x0; }
    if (clip.y1 < clip.y0) { clip.y1 = clip.y0; }
    return clip;
}

static int prepare(struct Vertex* v, int count)
{
    int perspective = (state[RTG3D_S_FLAGS] & (RTG3D_TEXTURE | RTG3D_PERSPECTIVE)) ==
                      (RTG3D_TEXTURE | RTG3D_PERSPECTIVE);
    int varying = 0;
    for (int i = 1; i < count; i++) { varying |= v[i].a[Q] != v[0].a[Q]; }
    perspective &= varying;
    for (int i = 0; i < count; i++) {
        if ((state[0] & (RTG3D_TEXTURE1 | RTG3D_PERSPECTIVE)) == (RTG3D_TEXTURE1 | RTG3D_PERSPECTIVE)) {
            v[i].a[U1] *= v[i].a[Q1]; v[i].a[V1] *= v[i].a[Q1];
        }
        if (perspective) { v[i].a[U] *= v[i].a[Q]; v[i].a[V] *= v[i].a[Q]; }
        if (!(state[RTG3D_S_FLAGS] & RTG3D_GOURAUD)) {
            for (int k = R; k <= A; k++) { v[i].a[k] = v[0].a[k]; }
        }
    }
    return perspective;
}

static void triangle(struct Vertex a, struct Vertex b, struct Vertex c)
{
    struct Vertex v[3] = { a, b, c };
    int perspective = prepare(v, 3);
    int64_t area = edge(&v[0], &v[1], v[2].x, v[2].y);
    if (!area) { return; }
    if (area < 0) {
        struct Vertex tmp = v[1]; v[1] = v[2]; v[2] = tmp; area = -area;
    }
    struct Box box = primitiveBox(&v[0], &v[1], &v[2]);
    if (!boxArea(box)) { return; }
    int64_t row[3], dx[3], dy[3];
    int inclusive[3];
    double start[ATTRIBUTES], step_x[ATTRIBUTES], step_y[ATTRIBUTES];
    double inv_area = 1.0 / (double)area;
    for (int i = 0; i < 3; i++) {
        const struct Vertex* p = &v[(i + 1) % 3];
        const struct Vertex* q = &v[(i + 2) % 3];
        row[i] = edge(p, q, box.x0 * 256 + 128, box.y0 * 256 + 128);
        dx[i] = (int64_t)(p->y - q->y) * 256;
        dy[i] = (int64_t)(q->x - p->x) * 256;
        inclusive[i] = topLeft(p, q);
    }
    for (int k = 0; k < ATTRIBUTES; k++) {
        start[k] = step_x[k] = step_y[k] = 0;
        for (int i = 0; i < 3; i++) {
            start[k] += row[i] * inv_area * v[i].a[k];
            step_x[k] += dx[i] * inv_area * v[i].a[k];
            step_y[k] += dy[i] * inv_area * v[i].a[k];
        }
    }
    for (int y = box.y0; y < box.y1; y++) {
        int64_t e[3] = { row[0], row[1], row[2] };
        double attr[ATTRIBUTES];
        for (int k = 0; k < ATTRIBUTES; k++) { attr[k] = start[k]; }
        for (int x = box.x0; x < box.x1; x++) {
            if ((e[0] > 0 || (!e[0] && inclusive[0])) && (e[1] > 0 || (!e[1] && inclusive[1])) &&
                (e[2] > 0 || (!e[2] && inclusive[2]))) {
                fragment(x, y, attr, perspective, step_x, step_y);
            }
            for (int i = 0; i < 3; i++) { e[i] += dx[i]; }
            for (int k = 0; k < ATTRIBUTES; k++) { attr[k] += step_x[k]; }
        }
        for (int i = 0; i < 3; i++) { row[i] += dy[i]; }
        for (int k = 0; k < ATTRIBUTES; k++) { start[k] += step_y[k]; }
    }
}

static void line(struct Vertex a, struct Vertex b)
{
    struct Vertex v[2] = { a, b };
    int perspective = prepare(v, 2);
    struct Box clip = clipBox(0, 0, target.width, target.height, 1);
    double x0 = a.x / 256.0, y0 = a.y / 256.0;
    double dx = (b.x - a.x) / 256.0, dy = (b.y - a.y) / 256.0;
    double length = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (ay > length) { length = ay; }
    int steps = (int)length + (length > (int)length);
    if (!steps) { steps = 1; }
    /* one-pixel DDA lines, half-open endpoints, no diamond-exit rule,
     * wide lines, smoothing or stipple. The coordinate bound caps this loop. */
    double inv = 1.0 / steps;
    int last_x = -32769, last_y = -32769;
    for (int i = 0; i < steps; i++) {
        double t = i * inv, attr[ATTRIBUTES];
        int x = floorInt(x0 + t * dx), y = floorInt(y0 + t * dy);
        if (x != last_x || y != last_y) {
            if (x >= clip.x0 && x < clip.x1 && y >= clip.y0 && y < clip.y1) {
                for (int k = 0; k < ATTRIBUTES; k++) { attr[k] = v[0].a[k] + t * (v[1].a[k] - v[0].a[k]); }
                fragment(x, y, attr, perspective, 0, 0);
            }
            last_x = x; last_y = y;
        }
    }
}

static int setTarget(const uint32_t* p)
{
    struct Target t = { p[0], p[1], p[2], p[3], p[4] };
    uint32_t bpp = t.format == RTG3D_BGRA8 ? 4 : 2;
    if (!t.width || t.width > RTG3D_MAX_WIDTH || !t.height || t.height > RTG3D_MAX_HEIGHT ||
        t.format > RTG3D_BGRA8 || t.pitch < t.width * bpp || ((t.offset | t.pitch) & (bpp - 1)) ||
        (uint64_t)t.offset + (uint64_t)(t.height - 1) * t.pitch + t.width * bpp > RTG3D_VIDEO_BYTES) {
        return RTG3D_BAD_VALUE;
    }
    int err = targetMapped(&t);
    if (err) { return err; }
    if (t.offset != target.offset || t.width != target.width || t.height != target.height ||
        t.pitch != target.pitch || t.format != target.format) {
        if (!spend(t.width * t.height)) { return RTG3D_WORK_EXCEEDED; }
        for (uint32_t i = 0; i < t.width * t.height; i++) { depth[i] = 1; }
    }
    target = t;
    return RTG3D_OK;
}

static int clear(const uint32_t* p)
{
    if (!target.width) { return RTG3D_NO_TARGET; }
    if (!p[0] || p[0] > 3 || p[1] > RTG3D_MAX_WIDTH || p[2] > RTG3D_MAX_HEIGHT ||
        p[3] > RTG3D_MAX_WIDTH || p[4] > RTG3D_MAX_HEIGHT || !bounded(p[6], 0, 1)) {
        return RTG3D_BAD_VALUE;
    }
    struct Box box = clipBox(p[1], p[2], p[3], p[4], 0);
    int err = targetMapped(&target);
    if (err) { return err; }
    if (!spend(boxArea(box))) { return RTG3D_WORK_EXCEEDED; }
    double color[4];
    unpack(p[5], color);
    for (int y = box.y0; y < box.y1; y++) {
        for (int x = box.x0; x < box.x1; x++) {
            if (p[0] & RTG3D_CLEAR_COLOR) { writePixel(pixel(x, y), color, 15); }
            if (p[0] & RTG3D_CLEAR_DEPTH) { depth[(uint32_t)y * target.width + (uint32_t)x] = real(p[6]); }
        }
    }
    return RTG3D_OK;
}

static uint32_t texturePixel(uint32_t ea, uint32_t first_page, uint32_t format)
{
    /* canonical RGBA only, without legacy format-specific environments. */
    uint8_t b[4] = { 0, 0, 0, 0 };
    uint32_t bytes = format <= RTG3D_RGBA8 ? 4 : (format == RTG3D_L8 || format == RTG3D_A8 ? 1 : 2);
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = upload_pages[(ea >> 12) - first_page][ea & 4095]; ea++;
    }
    uint32_t v = format == RTG3D_TEX_RGB565_LE ? b[0] | (uint32_t)b[1] << 8 :
                 (uint32_t)b[0] << 8 | b[1];
    double c[4] = { 255, 255, 255, 255 };
    switch (format) {
        case RTG3D_ARGB8: return word(b);
        case RTG3D_RGBA8: return (uint32_t)b[3] << 24 | (uint32_t)b[0] << 16 | (uint32_t)b[1] << 8 | b[2];
        case RTG3D_RGB565_BE: case RTG3D_TEX_RGB565_LE:
            c[0] = (v >> 11) * (255.0 / 31); c[1] = ((v >> 5) & 63) * (255.0 / 63);
            c[2] = (v & 31) * (255.0 / 31); break;
        case RTG3D_ARGB1555_BE:
            c[0] = ((v >> 10) & 31) * (255.0 / 31); c[1] = ((v >> 5) & 31) * (255.0 / 31);
            c[2] = (v & 31) * (255.0 / 31); c[3] = v & 32768 ? 255 : 0; break;
        case RTG3D_ARGB4444_BE:
            c[0] = ((v >> 8) & 15) * 17; c[1] = ((v >> 4) & 15) * 17;
            c[2] = (v & 15) * 17; c[3] = (v >> 12) * 17; break;
        case RTG3D_L8: c[0] = c[1] = c[2] = b[0]; break;
        case RTG3D_A8: c[3] = b[0]; break;
        case RTG3D_LA8: c[0] = c[1] = c[2] = b[0]; c[3] = b[1]; break;
    }
    return pack(c);
}

static int upload(const uint32_t* p, int update)
{
    uint32_t handle = p[0], level = p[1], x = update ? p[2] : 0, y = update ? p[3] : 0;
    const uint32_t* d = p + (update ? 4 : 2);
    uint32_t w = d[0], h = d[1], format = d[2], ea = d[3], pitch = d[4];
    if (!handle || handle > RTG3D_HANDLES || level >= RTG3D_LEVELS) { return RTG3D_BAD_HANDLE; }
    struct Texture* t = &textures[handle - 1];
    struct Level* l = &t->level[level];
    if (format > RTG3D_LA8 || !w || !h || w > RTG3D_MAX_TEXTURE || h > RTG3D_MAX_TEXTURE) {
        return RTG3D_BAD_VALUE;
    }
    uint32_t bpp = format <= RTG3D_RGBA8 ? 4 : (format == RTG3D_L8 || format == RTG3D_A8 ? 1 : 2);
    uint64_t end = (uint64_t)ea + (uint64_t)(h - 1) * pitch + w * bpp;
    if (pitch < w * bpp || pitch > RTG3D_MAX_TEXTURE * 4 || end > 0x100000000ULL) {
        return RTG3D_BAD_VALUE;
    }
    if (update) {
        if (!l->blocks) { return RTG3D_BAD_HANDLE; }
        if ((uint64_t)x + w > l->width || (uint64_t)y + h > l->height) { return RTG3D_BAD_VALUE; }
    } else {
        if (l->blocks || (level && !t->level[0].blocks)) { return RTG3D_BAD_HANDLE; }
        if (level && (w != (t->level[0].width >> level ? t->level[0].width >> level : 1) ||
                      h != (t->level[0].height >> level ? t->level[0].height >> level : 1))) {
            return RTG3D_BAD_VALUE;
        }
    }
    /* Snapshot page mappings before any texture mutation; includes row padding. */
    uint32_t first = ea >> 12, last = (uint32_t)((end - 1) >> 12);
    for (uint32_t i = first; i <= last; i++) {
        upload_pages[i - first] = guest_map(i << 12, 0);
        if (!upload_pages[i - first]) { return RTG3D_UNMAPPED; }
    }
    if (!spend(w * h)) { return RTG3D_WORK_EXCEEDED; }
    if (!update) {
        uint32_t blocks = (w * h + TEXELS_PER_BLOCK - 1) / TEXELS_PER_BLOCK;
        uint32_t run = 0, i;
        for (i = 0; i < TEX_BLOCKS; i++) {
            run = used[i] ? 0 : run + 1;
            if (run == blocks) { break; }
        }
        if (i == TEX_BLOCKS) { return RTG3D_NO_MEMORY; }
        l->block = i + 1 - blocks; l->blocks = blocks; l->width = w; l->height = h;
        for (uint32_t j = l->block; j <= i; j++) { used[j] = 1; }
    }
    for (uint32_t row = 0; row < h; row++) {
        for (uint32_t col = 0; col < w; col++) {
            texels[l->block * TEXELS_PER_BLOCK + (y + row) * l->width + x + col] =
                texturePixel(ea + row * pitch + col * bpp, first, format);
        }
    }
    return RTG3D_OK;
}

static int release(uint32_t handle)
{
    if (!handle || handle > RTG3D_HANDLES || !textures[handle - 1].level[0].blocks) {
        return RTG3D_BAD_HANDLE;
    }
    for (uint32_t i = 0; i < RTG3D_LEVELS; i++) {
        struct Level* l = &textures[handle - 1].level[i];
        for (uint32_t j = 0; j < l->blocks; j++) { used[l->block + j] = 0; }
        l->blocks = 0;
    }
    return RTG3D_OK;
}

static int setState(const uint32_t* p)
{
    if (p[RTG3D_S_FLAGS] > 1023 || p[RTG3D_S_TEXTURE] > RTG3D_HANDLES || p[RTG3D_S_ENV] > RTG3D_BLEND ||
        !rtg3dFilterValid(p[RTG3D_S_FILTER]) || p[RTG3D_S_WRAP_U] > RTG3D_REPEAT ||
        p[RTG3D_S_WRAP_V] > RTG3D_REPEAT || p[RTG3D_S_DEPTH_FUNC] > RTG3D_ALWAYS ||
        p[RTG3D_S_ALPHA_FUNC] > RTG3D_ALWAYS || p[RTG3D_S_ALPHA_REF] > 255 ||
        p[RTG3D_S_SRC_FACTOR] > RTG3D_SRC_ALPHA_SATURATE || p[RTG3D_S_DST_FACTOR] > RTG3D_SRC_ALPHA_SATURATE ||
        p[RTG3D_S_COLOR_MASK] > 15 || p[RTG3D_S_SCISSOR_X] > RTG3D_MAX_WIDTH ||
        p[RTG3D_S_SCISSOR_Y] > RTG3D_MAX_HEIGHT || p[RTG3D_S_SCISSOR_W] > RTG3D_MAX_WIDTH ||
        p[RTG3D_S_SCISSOR_H] > RTG3D_MAX_HEIGHT) { return RTG3D_BAD_VALUE; }
    if ((p[RTG3D_S_FLAGS] & RTG3D_TEXTURE) &&
        (!p[RTG3D_S_TEXTURE] || !textures[p[RTG3D_S_TEXTURE] - 1].level[0].blocks)) {
        return RTG3D_BAD_HANDLE;
    }
    for (int i = 0; i < RTG3D_STATE_WORDS; i++) { state[i] = p[i]; }
    return RTG3D_OK;
}

static int draw(const uint32_t* p, unsigned dual)
{
    if ((dual && !(state[0] & RTG3D_COMBINE)) || dual != !!(state[0] & RTG3D_TEXTURE1) || ((state[0] & RTG3D_COMBINE) && !(state[0] & RTG3D_TEXTURE))) { return RTG3D_BAD_VALUE; }
    if (!dual && (state[0] & RTG3D_COMBINE) && rtg3dCombineUses(combine_state, 3)) { return RTG3D_BAD_VALUE; }
    unsigned stride = dual ? 44 : 32;
    if (dual && (!combine_state[0] || !textures[combine_state[0]-1].level[0].blocks)) { return RTG3D_BAD_HANDLE; }
    uint32_t type = p[0], count = p[1], index_count = p[3], n = index_count ? index_count : count;
    if (!target.width) { return RTG3D_NO_TARGET; }
    if (type > RTG3D_POINTS || !count || count > RTG3D_MAX_VERTICES || index_count > RTG3D_MAX_INDICES ||
        (p[2] & 3) || (index_count && (p[4] & 1)) || (!index_count && p[4]) ||
        (type == RTG3D_TRIANGLES && n % 3) || (type == RTG3D_LINES && n % 2) ||
        ((type == RTG3D_STRIP || type == RTG3D_FAN) && n < 3)) { return RTG3D_BAD_VALUE; }
    if ((state[RTG3D_S_FLAGS] & RTG3D_TEXTURE) &&
        !textures[state[RTG3D_S_TEXTURE] - 1].level[0].blocks) { return RTG3D_BAD_HANDLE; }
    int err = targetMapped(&target);
    if (err) { return err; }
    err = guestRead(p[2], count * stride, vertex_bytes);
    if (err) { return err; }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* raw = vertex_bytes + i * stride;
        uint32_t bits[6];
        for (int k = 0; k < 6; k++) { bits[k] = word(raw + k * 4); }
        if (!bounded(bits[0], -32768, 32768) || !bounded(bits[1], -32768, 32768) ||
            !bounded(bits[2], 0, 1) || !bounded(bits[3], 0.000001f, 1000000) ||
            !bounded(bits[4], -16384, 16384) || !bounded(bits[5], -16384, 16384)) { return RTG3D_BAD_VALUE; }
        struct Vertex* v = &vertices[i];
        v->x = floorInt((double)real(bits[0]) * 256 + 0.5);
        v->y = floorInt((double)real(bits[1]) * 256 + 0.5);
        for (int k = 0; k < 4; k++) { v->a[k] = real(bits[k + 2]); }
        unpack(word(raw + 24), v->a + R);
        v->a[U1] = v->a[V1] = 0; v->a[Q1] = 1;
        if (dual) {
            if (!bounded(word(raw+32), -16384, 16384) || !bounded(word(raw+36), -16384, 16384) ||
                !bounded(word(raw+40), .000001f, 1000000)) { return RTG3D_BAD_VALUE; }
            v->a[U1] = real(word(raw+32)); v->a[V1] = real(word(raw+36)); v->a[Q1] = real(word(raw+40));
        }
        v->a[FOG_FACTOR] = 1;
        if ((state[0] & RTG3D_FOG) && fog[0] == 4) {
            if (!bounded(word(raw + 28), -1000000, 1000000)) { return RTG3D_BAD_VALUE; }
            v->a[FOG_FACTOR] = real(word(raw + 28));
        }
    }
    if (index_count) {
        err = guestRead(p[4], index_count * 2, index_bytes);
        if (err) { return err; }
    }
    for (uint32_t i = 0; i < n; i++) {
        indices[i] = index_count ? (uint16_t)((uint16_t)index_bytes[i * 2] << 8 | index_bytes[i * 2 + 1]) :
                                  (uint16_t)i;
        if (indices[i] >= count) { return RTG3D_BAD_VALUE; }
    }
    uint32_t increment = type == RTG3D_TRIANGLES ? 3 : (type == RTG3D_LINES ? 2 : 1);
    uint32_t start = type == RTG3D_FAN || type == RTG3D_STRIP ? 2 : 0;
    for (int pass = 0; pass < 2; pass++) {
        for (uint32_t i = start; i < n; i += increment) {
            const struct Vertex* a = &vertices[indices[i]];
            const struct Vertex* b = a;
            const struct Vertex* c = a;
            if (type == RTG3D_TRIANGLES) { b = &vertices[indices[i + 1]]; c = &vertices[indices[i + 2]]; }
            if (type == RTG3D_STRIP) { a = &vertices[indices[i - 2]]; b = &vertices[indices[i - 1]]; }
            if (type == RTG3D_FAN) { a = &vertices[indices[0]]; b = &vertices[indices[i - 1]]; }
            if (type == RTG3D_LINES) { b = &vertices[indices[i + 1]]; }
            if (!pass) {
                uint32_t cost = boxArea(primitiveBox(a, b, c));
                if (type == RTG3D_LINES) {
                    int dx = b->x - a->x, dy = b->y - a->y;
                    if (dx < 0) { dx = -dx; }
                    if (dy < 0) { dy = -dy; }
                    cost = (uint32_t)((dx > dy ? dx : dy) / 256 + 1);
                }
                if (!spend(cost)) { return RTG3D_WORK_EXCEEDED; }
            } else if (type <= RTG3D_FAN) {
                triangle(*a, *b, *c);
            } else if (type == RTG3D_LINES) {
                line(*a, *b);
            } else {
                struct Box box = primitiveBox(a, a, a);
                if (boxArea(box)) { fragment(box.x0, box.y0, a->a, 0, 0, 0); }
            }
        }
    }
    return RTG3D_OK;
}

static int stencilIo(const uint32_t* a)
{
    if (!target.width) { return RTG3D_NO_TARGET; }
    if (!rtg3dStencilIoValid(a, target.width, target.height)) { return RTG3D_BAD_VALUE; }
    unsigned n = a[3] * a[4];
    if (!n) { return 0; }
    if (n > work_left) { return RTG3D_WORK_EXCEEDED; }
    if (a[0]) {
        for (unsigned kind = 0; kind < 2; kind++) {
            unsigned ea = a[6+kind], length = kind ? (a[7] ? n : 0) : n*(a[5]/8);
            for (unsigned at = 0; at < length;) {
                if (!guest_map(ea+at, !kind && a[0] == 2)) { return RTG3D_UNMAPPED; }
                at += smaller(length-at, 4096-((ea+at)&4095));
            }
        }
    }
    work_left -= n;
    for (unsigned y = 0; y < a[4]; y++) {
        for (unsigned x = 0; x < a[3]; x++) {
            unsigned at = y*a[3]+x;
            uint8_t* st = pools->stencil + (a[2]+y)*target.width+a[1]+x;
            if (a[0] == 2) {
                for (unsigned k = 0; k < 4; k++) { *(uint8_t*)guest_map(a[6]+at*4+k,1) = k==3 ? *st : 0; }
            } else if (!a[7] || *(const uint8_t*)guest_map(a[7]+at,0)) {
                unsigned value = a[0] ? *(const uint8_t*)guest_map(a[6]+(at+1)*(a[5]/8)-1,0) : a[6];
                *st = (*st & ~a[8]) | (value & a[8]);
            }
        }
    }
    return 0;
}

void rtg3dReset(void)
{
    if (!pools) { initialized = 0; return; }    /* nothing to reset before the first command buffer */
    target.width = 0;
    for (uint32_t i = 0; i < RTG3D_HANDLES; i++) {
        for (uint32_t j = 0; j < RTG3D_LEVELS; j++) { textures[i].level[j].blocks = 0; }
    }
    for (uint32_t i = 0; i < TEX_BLOCKS; i++) { used[i] = 0; }
    for (int i = 0; i < RTG3D_STATE_WORDS; i++) { state[i] = 0; }
    state[RTG3D_S_FLAGS] = RTG3D_GOURAUD;
    state[RTG3D_S_DEPTH_FUNC] = RTG3D_LESS;
    state[RTG3D_S_ALPHA_FUNC] = RTG3D_ALWAYS;
    state[RTG3D_S_SRC_FACTOR] = RTG3D_ONE;
    state[RTG3D_S_COLOR_MASK] = 15;
    state[RTG3D_S_SCISSOR_W] = RTG3D_MAX_WIDTH;
    state[RTG3D_S_SCISSOR_H] = RTG3D_MAX_HEIGHT;
    for (unsigned i = 0; i < 8; i++) { stencil_state[i] = 0; }
    rtg3dCombineDefault(combine_state);
    fog[0] = 1; fog[1] = fog[3] = fog[4] = 0; fog[2] = 0x3f800000;
    initialized = 1;
}

uint32_t rtg3dQuery(uint32_t selector)
{
    const uint32_t values[] = { RTG3D_VERSION, RTG3D_MAX_WIDTH, RTG3D_MAX_HEIGHT, RTG3D_HANDLES,
        RTG3D_MAX_TEXTURE, RTG3D_TEXTURE_BYTES, RTG3D_LEVELS, RTG3D_MAX_COMMAND_BYTES,
        RTG3D_MAX_VERTICES, RTG3D_MAX_INDICES, RTG3D_WORK_LIMIT, RTG3D_VIDEO_BYTES, RTG3D_CAP_FLUSH | RTG3D_CAP_MIP | RTG3D_CAP_FOG | RTG3D_CAP_MULTITEXTURE | RTG3D_CAP_STENCIL | RTG3D_CAP_FOG_FACTOR };
    return selector < sizeof(values) / sizeof(values[0]) ? values[selector] : 0;
}

uint32_t rtg3dExecute(uint32_t ea, uint32_t bytes, Rtg3dMap map, uint8_t* const* video_pages)
{
#ifndef RTG3D_HOST
    if (!depth) { depth = tlsf_malloc(tlsf, sizeof(float) * RTG3D_MAX_WIDTH * RTG3D_MAX_HEIGHT); }
    if (!texels) { texels = tlsf_malloc(tlsf, RTG3D_TEXTURE_BYTES); }
    if (!pools) { pools = tlsf_malloc(tlsf, sizeof(struct Pools)); }
    if (!depth || !texels || !pools) { return RTG3D_NO_MEMORY; }
#endif
    if (!initialized) { rtg3dReset(); }
    if (!bytes || bytes > RTG3D_MAX_COMMAND_BYTES || (bytes & 3) || (ea & 3)) { return RTG3D_BAD_LENGTH; }
    if (!map || !video_pages) { return RTG3D_BAD_VALUE; }
    guest_map = map; video = video_pages; work_left = RTG3D_WORK_LIMIT;
    int err = guestRead(ea, bytes, commands);
    if (err) { return (uint32_t)err; }
    uint32_t at = 0, command_index = 0;
    while (at < bytes) {
        if (bytes - at < 8) { return command_index << 8 | RTG3D_BAD_LENGTH; }
        uint32_t op = word(commands + at), words = word(commands + at + 4);
        static const uint32_t lengths[] = { 0, 7, 9, 9, 11, 3, 2 + RTG3D_STATE_WORDS, 7, 2, 7, 28, 7, 10, 11 };
        if (!op || op > RTG3D_STENCIL_IO) { return command_index << 8 | RTG3D_BAD_COMMAND; }
        if (words != lengths[op] || words > (bytes - at) / 4) { return command_index << 8 | RTG3D_BAD_LENGTH; }
        uint32_t p[RTG3D_COMBINE_WORDS];
        for (uint32_t i = 2; i < words; i++) { p[i - 2] = word(commands + at + i * 4); }
        switch (op) {
            case RTG3D_SET_TARGET: err = setTarget(p); break;
            case RTG3D_CLEAR: err = clear(p); break;
            case RTG3D_TEXTURE_CREATE: err = upload(p, 0); break;
            case RTG3D_TEXTURE_UPDATE: err = upload(p, 1); break;
            case RTG3D_TEXTURE_RELEASE: err = release(p[0]); break;
            case RTG3D_SET_STATE: err = setState(p); break;
            case RTG3D_FLUSH: err = RTG3D_OK; break;
            case RTG3D_SET_FOG:
                if (!rtg3dFogValid(p)) { err = RTG3D_BAD_VALUE; }
                else { for (unsigned i = 0; i < 5; i++) { fog[i] = p[i]; } }
                break;
            case RTG3D_SET_COMBINE:
                if (!rtg3dCombineValid(p)) { err = RTG3D_BAD_VALUE; }
                else { for (unsigned i = 0; i < RTG3D_COMBINE_WORDS; i++) { combine_state[i] = p[i]; } }
                break;
            case RTG3D_SET_STENCIL:
                if (!rtg3dStencilValid(p)) { err = RTG3D_BAD_VALUE; }
                else { for (unsigned i = 0; i < 8; i++) { stencil_state[i] = p[i]; } }
                break;
            case RTG3D_STENCIL_IO: err = stencilIo(p); break;
            default: err = draw(p, op == RTG3D_DRAW_DUAL); break;
        }
        if (err) { return command_index << 8 | (uint32_t)err; }
        at += words * 4; command_index++;
    }
    return RTG3D_OK;
}
#endif
