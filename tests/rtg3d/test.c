/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "rtg3d.h"

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define GUEST_BYTES (20u * 1024u * 1024u)
#define CMD 0x1000u
#define VERT 0x20000u
#define INDEX 0x50000u
#define TEX 0x100000u
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static uint8_t* guest;
static uint8_t* vram;
static uint8_t* pages[4096];
static uint8_t mapped[GUEST_BYTES / 4096];
static uint32_t s[RTG3D_STATE_WORDS], command_size;
static uint32_t width, height, pitch, offset, target_format;
static uint32_t rng = 0x39e5ab21;

struct Input { float x, y, z, q, u, v; uint32_t color, specular; };

static uint32_t randomWord(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}

static uint8_t* guarded(uint32_t size)
{
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    CHECK(!(size % page));
    uint8_t* p = mmap(NULL, size + 2 * page, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(p != MAP_FAILED);
    CHECK(mprotect(p + page, size, PROT_READ | PROT_WRITE) == 0);
    return p + page;
}

static void* mapGuest(uint32_t ea, int write)
{
    CHECK(write == 0);
    return ea < GUEST_BYTES && mapped[ea >> 12] ? guest + ea : NULL;
}

static void put(uint32_t ea, uint32_t n)
{
    CHECK(ea <= GUEST_BYTES - 4);
    guest[ea] = (uint8_t)(n >> 24); guest[ea + 1] = (uint8_t)(n >> 16);
    guest[ea + 2] = (uint8_t)(n >> 8); guest[ea + 3] = (uint8_t)n;
}

static uint32_t bits(float f)
{
    uint32_t n;
    memcpy(&n, &f, 4);
    return n;
}

static void append(uint32_t op, const uint32_t* p, uint32_t n)
{
    CHECK(command_size + (n + 2) * 4 <= RTG3D_MAX_COMMAND_BYTES);
    put(CMD + command_size, op); put(CMD + command_size + 4, n + 2);
    for (uint32_t i = 0; i < n; i++) { put(CMD + command_size + 8 + i * 4, p[i]); }
    command_size += (n + 2) * 4;
}

static uint32_t submit(void)
{
    uint32_t result = rtg3dExecute(CMD, command_size, mapGuest, pages);
    command_size = 0;
    return result;
}

static uint32_t command(uint32_t op, const uint32_t* p, uint32_t n)
{
    command_size = 0; append(op, p, n); return submit();
}

static void target(uint32_t w, uint32_t h, uint32_t format, uint32_t at, uint32_t row)
{
    uint32_t p[] = { at, w, h, row, format };
    CHECK(command(RTG3D_SET_TARGET, p, 5) == 0);
    width = w; height = h; offset = at; pitch = row; target_format = format;
}

static void defaults(void)
{
    memset(s, 0, sizeof(s));
    s[RTG3D_S_FLAGS] = RTG3D_GOURAUD;
    s[RTG3D_S_DEPTH_FUNC] = RTG3D_LESS; s[RTG3D_S_ALPHA_FUNC] = RTG3D_ALWAYS;
    s[RTG3D_S_SRC_FACTOR] = RTG3D_ONE; s[RTG3D_S_COLOR_MASK] = 15;
    s[RTG3D_S_SCISSOR_W] = RTG3D_MAX_WIDTH; s[RTG3D_S_SCISSOR_H] = RTG3D_MAX_HEIGHT;
}

static void setState(void) { CHECK(command(RTG3D_SET_STATE, s, RTG3D_STATE_WORDS) == 0); }

static void reset(void)
{
    rtg3dReset(); command_size = 0;
    memset(mapped, 1, sizeof(mapped));
    memset(vram, 0xa5, RTG3D_VIDEO_BYTES);
    /* Adjacent logical pages are deliberately noncontiguous/reversed. */
    for (uint32_t i = 0; i < 4096; i++) { pages[i] = vram + (i ^ 1) * 4096; }
    defaults();
}

static void clearRect(uint32_t flags, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                      uint32_t color, float z)
{
    uint32_t p[] = { flags, x, y, w, h, color, bits(z) };
    CHECK(command(RTG3D_CLEAR, p, 7) == 0);
}

static void clearAll(uint32_t color, float z) { clearRect(3, 0, 0, width, height, color, z); }

static uint8_t* pixel(uint32_t x, uint32_t y)
{
    uint32_t at = offset + y * pitch + x * (target_format ? 4 : 2);
    return pages[at >> 12] + (at & 4095);
}

static uint32_t getPixel(uint32_t x, uint32_t y)
{
    uint8_t* p = pixel(x, y);
    if (target_format) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
    uint32_t n = p[0] | (uint32_t)p[1] << 8;
    return 0xff000000u | ((n >> 11) * 255 + 15) / 31 << 16 |
        (((n >> 5) & 63) * 255 + 31) / 63 << 8 | ((n & 31) * 255 + 15) / 31;
}

static void verticesAt(const struct Input* v, uint32_t n, uint32_t ea)
{
    for (uint32_t i = 0; i < n; i++) {
        uint32_t at = ea + i * 32;
        put(at, bits(v[i].x)); put(at + 4, bits(v[i].y)); put(at + 8, bits(v[i].z));
        put(at + 12, bits(v[i].q)); put(at + 16, bits(v[i].u)); put(at + 20, bits(v[i].v));
        put(at + 24, v[i].color); put(at + 28, v[i].specular);
    }
}

static uint32_t drawAt(uint32_t type, uint32_t n, uint32_t ea, uint32_t ni, uint32_t iea)
{
    uint32_t p[] = { type, n, ea, ni, iea };
    return command(RTG3D_DRAW, p, 5);
}

static void draw(uint32_t type, const struct Input* v, uint32_t n)
{
    verticesAt(v, n, VERT); CHECK(drawAt(type, n, VERT, 0, 0) == 0);
}

static void point(uint32_t color, float z, float u, float v)
{
    struct Input p = { 0.5f, 0.5f, z, 1, u, v, color, 0 };
    draw(RTG3D_POINTS, &p, 1);
}

static uint32_t create(uint32_t handle, uint32_t level, uint32_t w, uint32_t h, uint32_t fmt,
                       uint32_t ea, uint32_t row)
{
    uint32_t p[] = { handle, level, w, h, fmt, ea, row };
    return command(RTG3D_TEXTURE_CREATE, p, 7);
}

static void bind(uint32_t handle)
{
    s[RTG3D_S_FLAGS] |= RTG3D_TEXTURE; s[RTG3D_S_TEXTURE] = handle; setState();
}

static void dumpFrame(const char* name)
{
    FILE* f = fopen(name, "wb"); CHECK(f);
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            uint32_t c = getPixel(x, y);
            uint8_t rgba[] = { (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, (uint8_t)(c >> 24) };
            CHECK(fwrite(rgba, 4, 1, f) == 1);
        }
    }
    CHECK(fclose(f) == 0);
}

static void acceptance(void)
{
    reset(); target(640, 480, RTG3D_BGRA8, 0, 2560);
    struct Input v[] = { {64,48,.5f,1,0,0,0xffffffff,0}, {576,48,.5f,1,1,0,0xffffffff,0},
                         {64,432,.5f,1,0,1,0xffffffff,0} };
    put(TEX, 0xffff0000); put(TEX + 4, 0xff00ff00);
    CHECK(create(1, 0, 2, 1, RTG3D_ARGB8, TEX, 8) == 0); bind(1);
    for (int frame = 0; frame < 2; frame++) {
        if (frame) {
            put(TEX, 0x0000ffff); put(TEX + 4, 0xffff00ff);
            uint32_t p[] = { 1, 0, 0, 0, 2, 1, RTG3D_RGBA8, TEX, 8 };
            CHECK(command(RTG3D_TEXTURE_UPDATE, p, 9) == 0);
        }
        clearAll(0xff000000, 1); draw(RTG3D_TRIANGLES, v, 3);
        for (uint32_t y = 0; y < height; y++) {
            for (uint32_t x = 0; x < width; x++) {
                int edge = 3840 - 3 * (int)(2 * x + 1) - 4 * (int)(2 * y + 1);
                uint32_t expected = 0xff000000;
                if (x >= 64 && y >= 48 && edge > 0) {
                    expected = frame ? (x < 320 ? 0xff0000ff : 0xffffff00) :
                                       (x < 320 ? 0xffff0000 : 0xff00ff00);
                }
                CHECK(getPixel(x, y) == expected);
            }
        }
        dumpFrame(frame ? "frame-B.rgba" : "frame-A.rgba");
    }
    puts("PASS acceptance: 640x480 textured triangle, A/B uploads and RGBA dumps");
}

static void fillAndPrimitives(void)
{
    reset(); target(16, 16, RTG3D_BGRA8, 0, 64);
    s[RTG3D_S_FLAGS] = RTG3D_BLEND_ENABLE;
    s[RTG3D_S_SRC_FACTOR] = s[RTG3D_S_DST_FACTOR] = RTG3D_ONE; setState();
    struct Input q[] = { {2,2,.5f,1,0,0,0x10101010,0}, {10,2,.5f,1,0,0,0x10101010,0},
                         {10,10,.5f,1,0,0,0x10101010,0}, {2,10,.5f,1,0,0,0x10101010,0} };
    const uint16_t patterns[4][6] = { {0,1,2,0,2,3}, {2,1,0,3,2,0}, {0,1,3,3,1,2}, {3,1,0,2,1,3} };
    for (int subpixel = 0; subpixel < 2; subpixel++) {
        for (int pattern = 0; pattern < 4; pattern++) {
            clearAll(0, 1); verticesAt(q, 4, VERT);
            for (int i = 0; i < 6; i++) {
                guest[INDEX + i * 2] = 0; guest[INDEX + i * 2 + 1] = (uint8_t)patterns[pattern][i];
            }
            CHECK(drawAt(RTG3D_TRIANGLES, 4, VERT, 6, INDEX) == 0);
            for (uint32_t y = 0; y < 16; y++) {
                for (uint32_t x = 0; x < 16; x++) {
                    CHECK(getPixel(x,y) == (x >= 2 && x < 10 && y >= 2 && y < 10 ? 0x10101010u : 0));
                }
            }
        }
        for (int i = 0; i < 4; i++) { q[i].x += .25f; q[i].y += .25f; }
    }
    for (int type = RTG3D_STRIP; type <= RTG3D_FAN; type++) {
        clearAll(0, 1);
        struct Input p[] = {q[0], q[1], q[type == RTG3D_STRIP ? 3 : 2], q[type == RTG3D_STRIP ? 2 : 3]};
        /* Restore integer coordinates, accumulated quarter-pixels tested above. */
        for (int i = 0; i < 4; i++) { p[i].x -= .5f; p[i].y -= .5f; }
        draw((uint32_t)type, p, 4);
        for (uint32_t y = 2; y < 10; y++) {
            for (uint32_t x = 2; x < 10; x++) { CHECK(getPixel(x,y) == 0x10101010); }
        }
    }
    clearAll(0, 1);
    struct Input l[] = { {2,12,.5f,1,0,0,0x10101010,0}, {10,12,.5f,1,0,0,0x10101010,0} };
    draw(RTG3D_LINES, l, 2); draw(RTG3D_POINTS, l + 1, 1);
    for (uint32_t x = 0; x < 16; x++) { CHECK(getPixel(x,12) == (x >= 2 && x <= 10 ? 0x10101010u : 0)); }
    puts("PASS fill rule: shared edges, both windings/diagonals, subpixels, indexed lists, strips, fans, lines, points");
}

static void depthOrder(void)
{
    reset(); target(16,16,RTG3D_BGRA8,0,64);
    s[RTG3D_S_FLAGS] = RTG3D_DEPTH_TEST | RTG3D_DEPTH_WRITE; setState();
    uint32_t first[256];
    struct Input v[] = { {0,0,0,1,0,0,0,0}, {16,0,0,1,0,0,0,0}, {0,16,0,1,0,0,0,0} };
    for (int order = 0; order < 2; order++) {
        clearAll(0xff000000, 1);
        for (int pass = 0; pass < 2; pass++) {
            int near = pass ^ order;
            for (int i = 0; i < 3; i++) { v[i].z = near ? .25f : .75f; v[i].color = near ? 0xffff0000 : 0xff0000ff; }
            draw(RTG3D_TRIANGLES, v, 3);
        }
        for (uint32_t y = 0; y < 16; y++) {
            for (uint32_t x = 0; x < 16; x++) {
                if (!order) { first[y * 16 + x] = getPixel(x,y); }
                else { CHECK(first[y * 16 + x] == getPixel(x,y)); }
            }
        }
        CHECK(getPixel(1,1) == 0xffff0000);
    }
    /* Alpha rejection must not update depth; depth writes can also be disabled. */
    clearAll(0, 1); s[RTG3D_S_FLAGS] |= RTG3D_ALPHA_TEST;
    s[RTG3D_S_ALPHA_FUNC] = RTG3D_GREATER; s[RTG3D_S_ALPHA_REF] = 128; setState();
    point(0x10ff0000,.1f,0,0); point(0xff00ff00,.5f,0,0); CHECK(getPixel(0,0) == 0xff00ff00);
    clearAll(0, 1); s[RTG3D_S_FLAGS] = RTG3D_DEPTH_TEST; setState();
    point(0xffff0000,.1f,0,0); point(0xff0000ff,.9f,0,0); CHECK(getPixel(0,0) == 0xff0000ff);
    puts("PASS depth: order independence, alpha rejection, depth write disable");
}

static int expectedCompare(int op, int relation)
{
    /* Truth table indexed by comparison (less/equal/greater), independent of renderer. */
    const unsigned truth[] = {0,1,2,3,4,5,6,7};
    return (truth[op] & (1u << (relation + 1))) != 0;
}

static void comparisons(void)
{
    reset(); target(1,1,RTG3D_BGRA8,0,4);
    for (int alpha = 0; alpha < 2; alpha++) {
        for (int op = 0; op < 8; op++) {
            for (int relation = -1; relation <= 1; relation++) {
                clearAll(0, .5f); defaults();
                s[RTG3D_S_FLAGS] = alpha ? RTG3D_ALPHA_TEST : RTG3D_DEPTH_TEST;
                s[RTG3D_S_DEPTH_FUNC] = s[RTG3D_S_ALPHA_FUNC] = (uint32_t)op;
                s[RTG3D_S_ALPHA_REF] = 128; setState();
                uint32_t color = (uint32_t)(128 + relation * 64) << 24 | 0x123456;
                point(color, .5f + relation * .25f, 0, 0);
                CHECK(getPixel(0,0) == (expectedCompare(op, relation) ? color : 0));
            }
        }
    }
    puts("PASS comparisons: all 8 depth and alpha functions, less/equal/greater cases");
}

static void split(uint32_t c, unsigned* v)
{
    v[0] = (c >> 16) & 255; v[1] = (c >> 8) & 255; v[2] = c & 255; v[3] = c >> 24;
}

static unsigned blendNumerator(int f, int k, const unsigned* a, const unsigned* b)
{
    unsigned values[] = {0,255,a[k],255-a[k],b[k],255-b[k],a[3],255-a[3],b[3],255-b[3],
                         k == 3 ? 255 : (a[3] < 255-b[3] ? a[3] : 255-b[3])};
    return values[f];
}

static void blending(void)
{
    reset(); target(1,1,RTG3D_BGRA8,0,4);
    unsigned src[4], dst[4]; split(0xa0406080,src); split(0x90305070,dst);
    for (int sf = 0; sf <= RTG3D_SRC_ALPHA_SATURATE; sf++) {
        for (int df = 0; df <= RTG3D_SRC_ALPHA_SATURATE; df++) {
            clearAll(0x90305070,1); s[RTG3D_S_FLAGS] = RTG3D_BLEND_ENABLE;
            s[RTG3D_S_SRC_FACTOR] = (uint32_t)sf; s[RTG3D_S_DST_FACTOR] = (uint32_t)df; setState();
            point(0xa0406080,.5f,0,0);
            unsigned got[4]; split(getPixel(0,0),got);
            for (int k = 0; k < 4; k++) {
                unsigned result = (src[k]*blendNumerator(sf,k,src,dst) + dst[k]*blendNumerator(df,k,src,dst) + 127)/255;
                if (result > 255) { result = 255; }
                CHECK(got[k] == result);
            }
        }
    }
    puts("PASS blending: all 121 source/destination factor pairs against integer reference");
}

static void perspective(void)
{
    reset(); target(8,8,RTG3D_BGRA8,0,32);
    for (uint32_t i = 0; i < 8; i++) { put(TEX + i * 4, 0xff000000 | i * 0x202020); }
    CHECK(create(1,0,8,1,RTG3D_ARGB8,TEX,32) == 0); bind(1);
    struct Input v[] = { {0,0,.5f,1,0,0,0xffffffff,0}, {8,0,.5f,.25f,1,0,0xffffffff,0},
                         {0,8,.5f,1,0,1,0xffffffff,0}, {8,8,.5f,.25f,1,1,0xffffffff,0} };
    uint32_t affine_pixel = 0;
    for (int perspective_on = 0; perspective_on < 2; perspective_on++) {
        s[RTG3D_S_FLAGS] = RTG3D_TEXTURE | (perspective_on ? RTG3D_PERSPECTIVE : 0); setState();
        clearAll(0,1); draw(RTG3D_STRIP,v,4);
        for (uint32_t y = 0; y < 8; y++) {
            for (uint32_t x = 0; x < 8; x++) {
                double t = (x + .5)/8, u = perspective_on ? (.25*t)/(1-.75*t) : t;
                uint32_t texel = (uint32_t)floor(u * 8);
                CHECK(getPixel(x,y) == (0xff000000 | texel * 0x202020));
            }
        }
        if (!perspective_on) { affine_pixel = getPixel(3,3); }
        else { CHECK(affine_pixel != getPixel(3,3)); }
    }
    /* Same-q perspective must exactly match affine, even when q != 1. */
    for (int i = 0; i < 4; i++) { v[i].q = .25f; }
    draw(RTG3D_STRIP,v,4); CHECK(getPixel(3,3) == affine_pixel);
    puts("PASS perspective: analytic quad vs affine, varying and constant reciprocal-w");
}

static void textureFormats(void)
{
    reset(); target(2,2,RTG3D_BGRA8,0,8);
    const uint8_t raw[][4] = { {0x88,0x33,0x66,0x99}, {0x33,0x66,0x99,0x88}, {0xf8,0x00,0,0},
        {0x00,0xf8,0,0}, {0xfc,0x00,0,0}, {0x83,0x69,0,0}, {0x77,0,0,0}, {0x44,0,0,0}, {0x55,0x66,0,0} };
    const uint32_t expected[] = {0x88336699,0x88336699,0xffff0000,0xffff0000,0xffff0000,
                                0x88336699,0xff777777,0x44ffffff,0x66555555};
    for (uint32_t fmt = 0; fmt <= RTG3D_LA8; fmt++) {
        memcpy(guest + TEX + 4095, raw[fmt], 4);
        CHECK(create(fmt + 1,0,1,1,fmt,TEX + 4095,4) == 0); bind(fmt + 1);
        memset(guest + TEX + 4095,0,4); point(0xffffffff,.5f,0,0);
        CHECK(getPixel(0,0) == expected[fmt]);
    }
    for (int i = 0; i < 4; i++) { put(TEX + (uint32_t)i * 4, 0xffff0000); }
    CHECK(create(10,0,2,2,RTG3D_ARGB8,TEX,8) == 0);
    put(TEX,0xff0000ff); CHECK(create(10,1,1,1,RTG3D_ARGB8,TEX,4) == 0); bind(10);
    point(0xffffffff,.5f,.75f,.75f); CHECK(getPixel(0,0) == 0xffff0000);
    uint32_t update[] = {10,0,1,1,1,1,RTG3D_ARGB8,TEX,4};
    CHECK(command(RTG3D_TEXTURE_UPDATE,update,9) == 0);
    point(0xffffffff,.5f,.75f,.75f); CHECK(getPixel(0,0) == 0xff0000ff);
    point(0xffffffff,.5f,.25f,.75f); CHECK(getPixel(0,0) == 0xffff0000);
    uint32_t handle = 10; CHECK(command(RTG3D_TEXTURE_RELEASE,&handle,1) == 0);
    CHECK(drawAt(RTG3D_POINTS,1,VERT,0,0) == RTG3D_BAD_HANDLE);
    CHECK(create(10,0,2,2,RTG3D_ARGB8,TEX,8) == 0);
    CHECK(create(10,1,1,1,RTG3D_ARGB8,TEX,4) == 0);
    puts("PASS textures: all 9 formats, cross-page reads, owned copies, subrect update, mip retention, release/reuse");
}

static unsigned rounded(double v) { return (unsigned)floor(v + .5); }

static void textureState(void)
{
    reset(); target(1,1,RTG3D_BGRA8,0,4);
    put(TEX,0x804080c0); CHECK(create(1,0,1,1,RTG3D_ARGB8,TEX,4) == 0); bind(1);
    unsigned c[4], t[4], env[4]; split(0xc0609040,c); split(0x804080c0,t); split(0x302050a0,env);
    s[RTG3D_S_ENV_COLOR] = 0x302050a0;
    for (int mode = 0; mode <= RTG3D_BLEND; mode++) {
        s[RTG3D_S_ENV] = (uint32_t)mode; setState(); point(0xc0609040,.5f,.5f,.5f);
        unsigned got[4]; split(getPixel(0,0),got);
        for (int k = 0; k < 4; k++) {
            double e = 0;
            if (mode == RTG3D_REPLACE) { e = t[k]; }
            if (mode == RTG3D_MODULATE) { e = c[k]*t[k]/255.0; }
            if (mode == RTG3D_DECAL) { e = k == 3 ? c[k] : (c[k]*(255-t[3])+t[k]*t[3])/255.0; }
            if (mode == RTG3D_BLEND) { e = k == 3 ? c[k]*t[k]/255.0 : (c[k]*(255-t[k])+env[k]*t[k])/255.0; }
            CHECK(got[k] == rounded(e));
        }
    }
    put(TEX,0xffff0000); put(TEX+4,0xff00ff00); put(TEX+8,0xff0000ff); put(TEX+12,0xffffffff);
    CHECK(create(2,0,2,2,RTG3D_ARGB8,TEX,8) == 0); bind(2); s[RTG3D_S_ENV] = RTG3D_REPLACE;
    s[RTG3D_S_FILTER] = RTG3D_BILINEAR; setState();
    point(0,.5f,.5f,.5f); CHECK(getPixel(0,0) == 0xff808080);
    point(0,.5f,-.5f,-.5f); CHECK(getPixel(0,0) == 0xffff0000);
    s[RTG3D_S_WRAP_U] = s[RTG3D_S_WRAP_V] = RTG3D_REPEAT; setState();
    point(0,.5f,0,0); CHECK(getPixel(0,0) == 0xff808080);
    s[RTG3D_S_FILTER] = RTG3D_NEAREST; setState();
    point(0,.5f,-.25f,1.25f); CHECK(getPixel(0,0) == 0xff00ff00);
    point(0,.5f,1,1); CHECK(getPixel(0,0) == 0xffff0000);
    /* Independent Gouraud barycentric sample, and flat first-vertex colour. */
    target(4,4,RTG3D_BGRA8,0,16); defaults(); setState();
    struct Input v[] = { {0,0,.5f,1,0,0,0xffff0000,0}, {4,0,.5f,1,0,0,0xff00ff00,0},
                         {0,4,.5f,1,0,0,0xff0000ff,0} };
    clearAll(0,1); draw(RTG3D_TRIANGLES,v,3); CHECK(getPixel(0,0) == 0xffbf2020);
    s[RTG3D_S_FLAGS] = 0; setState(); draw(RTG3D_TRIANGLES,v,3); CHECK(getPixel(0,0) == 0xffff0000);
    puts("PASS shading: Gouraud/flat, 4 texture environments, nearest/bilinear, clamp/repeat seams");
}

static uint32_t quantize565(uint32_t c)
{
    unsigned a[4]; split(c,a);
    unsigned r = (a[0]*31+127)/255, g = (a[1]*63+127)/255, b = (a[2]*31+127)/255;
    return 0xff000000u | (r*255+15)/31 << 16 | (g*255+31)/63 << 8 | (b*255+15)/31;
}

static void targetsAndScissor(void)
{
    reset();
    for (uint32_t fmt = 0; fmt < 2; fmt++) {
        memset(vram, 0xa5, RTG3D_VIDEO_BYTES);
        uint32_t bpp = fmt ? 4 : 2;
        /* Final pixel sits exactly at the end of video memory; padded rows. */
        uint32_t stride = 16*bpp, at = RTG3D_VIDEO_BYTES - (7*stride + 8*bpp);
        target(8,8,fmt,at,stride); defaults();
        s[RTG3D_S_SCISSOR_X] = 2; s[RTG3D_S_SCISSOR_Y] = 3;
        s[RTG3D_S_SCISSOR_W] = 3; s[RTG3D_S_SCISSOR_H] = 2; setState();
        clearAll(0xff000000,1);
        struct Input v[] = { {-20,-20,.5f,1,0,0,0xff39a5d6,0}, {40,-20,.5f,1,0,0,0xff39a5d6,0},
                             {-20,40,.5f,1,0,0,0xff39a5d6,0} };
        draw(RTG3D_TRIANGLES,v,3);
        for (uint32_t y = 0; y < 8; y++) {
            for (uint32_t x = 0; x < 8; x++) {
                uint32_t expected = x >= 2 && x < 5 && y >= 3 && y < 5 ? 0xff39a5d6 : 0xff000000;
                CHECK(getPixel(x,y) == (fmt ? expected : quantize565(expected)));
            }
        }
        /* Clear uses its explicit rectangle, independent of scissor and masks. */
        clearRect(1,6,6,8,8,0xff00ff00,1);
        CHECK(getPixel(7,7) == 0xff00ff00); CHECK(getPixel(5,7) == 0xff000000);
        for (uint32_t y = 0; y < 7; y++) {
            for (uint32_t x = 8*bpp; x < stride; x++) {
                uint32_t pos = at + y*stride + x; CHECK(pages[pos>>12][pos&4095] == 0xa5);
            }
        }
        defaults();
        for (uint32_t mask = 0; mask < 16; mask++) {
            clearAll(0xff000000,1); s[RTG3D_S_COLOR_MASK] = mask; setState(); point(0x70ffffff,.5f,0,0);
            uint32_t expected = (mask&1 ? 0xff0000 : 0) | (mask&2 ? 0xff00 : 0) | (mask&4 ? 0xff : 0) |
                                (mask&8 && fmt ? 0x70000000 : 0xff000000);
            CHECK(getPixel(0,0) == expected);
        }
    }
    puts("PASS targets: RGB565 LE/BGRA8, last VRAM byte, padded rows, scissor, clear rectangle, all color masks");
}

static void validation(void)
{
    reset(); target(8,8,RTG3D_BGRA8,0,32); clearAll(0x12345678,1);
    CHECK(rtg3dQuery(RTG3D_QUERY_VERSION) == RTG3D_VERSION); CHECK(rtg3dQuery(RTG3D_QUERY_HANDLES) == 256);
    CHECK(rtg3dQuery(0xffffffff) == 0);
    uint32_t bad_target[] = {RTG3D_VIDEO_BYTES-4,2,1,8,RTG3D_BGRA8};
    CHECK(command(RTG3D_SET_TARGET,bad_target,5) == RTG3D_BAD_VALUE);
    bad_target[0] = 1; CHECK(command(RTG3D_SET_TARGET,bad_target,5) == RTG3D_BAD_VALUE);
    CHECK(getPixel(0,0) == 0x12345678);
    uint32_t clear[] = {1,0,0,8,8,0,0};
    uint8_t* saved = pages[0]; pages[0] = NULL;
    CHECK(command(RTG3D_CLEAR,clear,7) == RTG3D_UNMAPPED); pages[0] = saved;
    CHECK(getPixel(0,0) == 0x12345678);
    struct Input v[] = { {1,1,.5f,1,0,0,0xffffffff,0}, {2,2,.5f,1,0,0,0xffffffff,0} };
    verticesAt(v,2,VERT+4096-32); mapped[(VERT>>12)+1] = 0;
    CHECK(drawAt(RTG3D_POINTS,2,VERT+4096-32,0,0) == RTG3D_UNMAPPED);
    CHECK(getPixel(1,1) == 0x12345678); mapped[(VERT>>12)+1] = 1;
    CHECK(drawAt(RTG3D_POINTS,2,VERT+4096-32,0,0) == 0);
    uint32_t release_handle = 257; CHECK(command(RTG3D_TEXTURE_RELEASE,&release_handle,1) == RTG3D_BAD_HANDLE);
    CHECK(create(0,0,1,1,RTG3D_RGBA8,TEX,4) == RTG3D_BAD_HANDLE);
    CHECK(create(1,0,0xffffffff,1,RTG3D_RGBA8,TEX,4) == RTG3D_BAD_VALUE);
    mapped[(TEX>>12)+1] = 0;
    CHECK(create(1,0,2,1,RTG3D_RGBA8,TEX+4092,8) == RTG3D_UNMAPPED);
    mapped[(TEX>>12)+1] = 1; CHECK(create(1,0,2,1,RTG3D_RGBA8,TEX+4092,8) == 0);
    put(TEX+4092,0xff0000ff); put(TEX+4096,0x00ff00ff);
    uint32_t crossing_update[] = {1,0,0,0,2,1,RTG3D_RGBA8,TEX+4092,8};
    CHECK(command(RTG3D_TEXTURE_UPDATE,crossing_update,9) == 0);
    put(TEX+4092,0x0000ffff); mapped[(TEX>>12)+1] = 0;
    CHECK(command(RTG3D_TEXTURE_UPDATE,crossing_update,9) == RTG3D_UNMAPPED);
    mapped[(TEX>>12)+1] = 1; bind(1); point(0,.5f,.25f,0); CHECK(getPixel(0,0) == 0xffff0000);
    defaults(); setState();
    uint32_t update[] = {1,0,0xffffffff,0,2,1,RTG3D_RGBA8,TEX,8};
    CHECK(command(RTG3D_TEXTURE_UPDATE,update,9) == RTG3D_BAD_VALUE);
    verticesAt(v,2,VERT); guest[INDEX] = 0; guest[INDEX+1] = 2;
    CHECK(drawAt(RTG3D_POINTS,2,VERT,1,INDEX) == RTG3D_BAD_VALUE);
    CHECK(drawAt(RTG3D_POINTS,1,0xfffffff0,0,0) == RTG3D_BAD_VALUE);
    CHECK(rtg3dExecute(CMD,0,mapGuest,pages) == RTG3D_BAD_LENGTH);
    CHECK(rtg3dExecute(CMD,RTG3D_MAX_COMMAND_BYTES+4,mapGuest,pages) == RTG3D_BAD_LENGTH);
    CHECK(rtg3dExecute(CMD+1,4,mapGuest,pages) == RTG3D_BAD_LENGTH);
    CHECK(rtg3dExecute(0xfffffffc,8,mapGuest,pages) == RTG3D_BAD_VALUE);
    command_size = 0; append(RTG3D_CLEAR,clear,7); put(CMD+command_size,RTG3D_DRAW);
    put(CMD+command_size+4,0xffffffff); command_size += 8;
    CHECK(submit() == (1u<<8 | RTG3D_BAD_LENGTH));
    CHECK(getPixel(0,0) == 0); /* Prior command completed. */
    command_size = 0; append(RTG3D_CLEAR,clear,7); mapped[CMD>>12] = 0;
    CHECK(submit() == RTG3D_UNMAPPED); mapped[CMD>>12] = 1;
    /* Map/fetch the complete command buffer before executing any of it. */
    command_size = 0; append(RTG3D_CLEAR,clear,7); mapped[(CMD>>12)+1] = 0;
    CHECK(rtg3dExecute(CMD,4100,mapGuest,pages) == RTG3D_UNMAPPED); mapped[(CMD>>12)+1] = 1;
    command_size = 0;
    /* Reject excessive work before drawing the first line. */
    struct Input long_line[RTG3D_MAX_VERTICES];
    for (uint32_t i = 0; i < RTG3D_MAX_VERTICES; i++) {
        long_line[i] = (struct Input){i&1 ? 32768 : -32768,4,.5f,1,0,0,0xffffffff,0};
    }
    verticesAt(long_line,RTG3D_MAX_VERTICES,VERT);
    clearAll(0,1);
    CHECK(drawAt(RTG3D_LINES,RTG3D_MAX_VERTICES,VERT,0,0) == RTG3D_WORK_EXCEEDED);
    CHECK(getPixel(0,4) == 0);
    puts("PASS validation: lengths, overflow, alignment, unmapped/retry, handles, indices, first-error index, work bound");
}

static void pools(void)
{
    reset();
    for (uint32_t i = 1; i <= RTG3D_HANDLES; i++) { CHECK(create(i,0,1,1,RTG3D_ARGB8,TEX,4) == 0); }
    for (uint32_t i = 1; i <= RTG3D_HANDLES; i++) { CHECK(command(RTG3D_TEXTURE_RELEASE,&i,1) == 0); }
    CHECK(create(1,0,1024,1024,RTG3D_ARGB8,TEX,4096) == 0);
    CHECK(create(2,0,1024,1024,RTG3D_ARGB8,TEX,4096) == 0);
    CHECK(create(3,0,1,1,RTG3D_ARGB8,TEX,4) == RTG3D_NO_MEMORY);
    uint32_t handle = 1; CHECK(command(RTG3D_TEXTURE_RELEASE,&handle,1) == 0);
    CHECK(create(3,0,1024,1024,RTG3D_ARGB8,TEX,4096) == 0);
    reset(); target(1920,1080,RTG3D_BGRA8,0,7680); clearAll(0xff123456,1);
    CHECK(getPixel(1919,1079) == 0xff123456);
    /* SET_TARGET's depth reinitialization participates in the work budget too. */
    for (uint32_t i = 0; i < 20; i++) {
        uint32_t p[] = {i&1 ? 4u : 0u,1920,1080,7680,RTG3D_BGRA8}; append(RTG3D_SET_TARGET,p,5);
    }
    CHECK(RTG3D_STATUS_REASON(submit()) == RTG3D_WORK_EXCEEDED);
    puts("PASS pools: 256 handles, exhaustion/reuse, full-HD depth/target, target-switch work bound");
}

static void fuzz(void)
{
    reset(); target(32,24,RTG3D_BGRA8,0,128); clearAll(0,1);
    for (int iteration = 0; iteration < 6000; iteration++) {
        uint32_t n = 4 * (1 + randomWord()%128);
        for (uint32_t i = 0; i < n; i++) { guest[CMD+i] = (uint8_t)randomWord(); }
        if (iteration & 1) { put(CMD,1+randomWord()%7); put(CMD+4,randomWord()%24); }
        (void)rtg3dExecute(CMD,n,mapGuest,pages);
    }
    /* Deep fuzzing: valid DRAW envelopes, mixed valid/random IEEE vertices and indices. */
    const uint32_t nasty[] = {0x7fc00000,0x7f800000,0xff800000,0x7f7fffff,0xff7fffff,0x80000000,
                             0x47800000,0xc7800000,0x00000001,0x3f800000,0x00000000};
    for (int iteration = 0; iteration < 3000; iteration++) {
        struct Input v[6];
        for (int i = 0; i < 6; i++) {
            v[i] = (struct Input){(float)(randomWord()%80)-24,(float)(randomWord()%64)-20,
                (randomWord()%100)/100.0f,.01f+(randomWord()%100)/10.0f,
                (float)(randomWord()%8)-4,(float)(randomWord()%8)-4,randomWord(),randomWord()};
        }
        verticesAt(v,6,VERT);
        if (iteration%3) {
            uint32_t at = VERT + (randomWord()%6)*32 + (randomWord()%6)*4;
            put(at,iteration&1 ? nasty[randomWord()%(sizeof(nasty)/sizeof(nasty[0]))] : randomWord());
        }
        uint32_t type = randomWord()%5;
        (void)drawAt(type,6,VERT,0,0);
        if (iteration%7 == 0) {
            for (uint32_t i = 0; i < 12; i++) { guest[INDEX+i] = (uint8_t)randomWord(); }
            (void)drawAt(type,6,VERT,6,INDEX);
        }
    }
    put(TEX,0xffff0000); put(TEX+4,0xff00ff00);
    CHECK(create(1,0,2,1,RTG3D_ARGB8,TEX,8) == 0);
    s[RTG3D_S_FLAGS] = RTG3D_TEXTURE | RTG3D_PERSPECTIVE | RTG3D_GOURAUD;
    s[RTG3D_S_FILTER] = RTG3D_BILINEAR;
    s[RTG3D_S_WRAP_U] = s[RTG3D_S_WRAP_V] = RTG3D_REPEAT; bind(1);
    for (int iteration = 0; iteration < 1000; iteration++) {
        struct Input v[3];
        for (int i = 0; i < 3; i++) {
            v[i] = (struct Input){(float)(randomWord()%16777217)/256-32768,
                (float)(randomWord()%16777217)/256-32768,.5f,randomWord()&1 ? .000001f : 1000000,
                randomWord()&1 ? -16384 : 16384,randomWord()&1 ? -16384 : 16384,randomWord(),0};
        }
        draw(RTG3D_TRIANGLES,v,3);
    }
    /* Syntactically valid texture/state/target commands with adversarial fields. */
    for (int iteration = 0; iteration < 2000; iteration++) {
        uint32_t p[RTG3D_STATE_WORDS];
        for (int i = 0; i < RTG3D_STATE_WORDS; i++) { p[i] = randomWord(); }
        uint32_t op = (uint32_t)iteration%4;
        if (op == 0) { (void)command(RTG3D_TEXTURE_UPDATE,p,9); }
        if (op == 1) { (void)command(RTG3D_SET_STATE,p,RTG3D_STATE_WORDS); }
        if (op == 2) { (void)command(RTG3D_SET_TARGET,p,5); }
        if (op == 3) { (void)command(RTG3D_TEXTURE_CREATE,p,7); }
    }
    /* Every byte outside the 32x24 target must still carry its canary. */
    for (uint32_t at = 32*24*4; at < RTG3D_VIDEO_BYTES; at++) { CHECK(pages[at>>12][at&4095] == 0xa5); }
    puts("PASS fuzz: 12000 seeded buffers/vertices, NaN/Inf/extreme perspective, guards/canaries, bounded completion");
}

static double seconds(void)
{
    struct timespec t; CHECK(clock_gettime(CLOCK_MONOTONIC,&t) == 0);
    return t.tv_sec + t.tv_nsec*1e-9;
}

static void benchmark(void)
{
    reset();
    for (uint32_t y = 0; y < 64; y++) {
        for (uint32_t x = 0; x < 64; x++) { put(TEX+(y*64+x)*4,0xff000000 | x*4<<16 | y*4<<8 | 0x80); }
    }
    CHECK(create(1,0,64,64,RTG3D_ARGB8,TEX,256) == 0);
    const uint32_t sizes[][2] = {{640,480},{1920,1080}};
    const char* names[] = {"flat","Gouraud","textured-modulated-bilinear-depth"};
    for (int size = 0; size < 2; size++) {
        uint32_t w = sizes[size][0], h = sizes[size][1]; target(w,h,RTG3D_BGRA8,0,w*4);
        struct Input v[] = { {0,0,.5f,1,0,0,0xffff8080,0}, {(float)w,0,.5f,1,1,0,0xff80ff80,0},
            {0,(float)h,.5f,1,0,1,0xff8080ff,0}, {(float)w,(float)h,.5f,1,1,1,0xffffffff,0} };
        verticesAt(v,4,VERT);
        for (int mode = 0; mode < 3; mode++) {
            defaults(); s[RTG3D_S_FLAGS] = mode ? RTG3D_GOURAUD : 0;
            if (mode == 2) {
                s[RTG3D_S_FLAGS] |= RTG3D_TEXTURE|RTG3D_DEPTH_TEST|RTG3D_DEPTH_WRITE;
                s[RTG3D_S_DEPTH_FUNC] = RTG3D_LEQUAL; s[RTG3D_S_TEXTURE] = 1;
                s[RTG3D_S_ENV] = RTG3D_MODULATE; s[RTG3D_S_FILTER] = RTG3D_BILINEAR;
            }
            setState(); clearAll(0,1); CHECK(drawAt(RTG3D_STRIP,4,VERT,0,0) == 0);
            int iterations = 5;
            double start = seconds();
            for (int i = 0; i < iterations; i++) { CHECK(drawAt(RTG3D_STRIP,4,VERT,0,0) == 0); }
            double elapsed = seconds()-start;
            printf("BENCH %ux%u %-33s %.0f pixels/s (5 frames, %.6f s)\n",
                   w,h,names[mode],(double)w*h*iterations/elapsed,elapsed);
        }
    }
}

int main(int argc, char** argv)
{
    /* Also makes an accidental unbounded fuzz/raster loop fail the runnable test. */
    alarm(120);
    guest = guarded(GUEST_BYTES); vram = guarded(RTG3D_VIDEO_BYTES);
    if (argc == 2 && strcmp(argv[1],"--bench") == 0) { benchmark(); return 0; }
    acceptance(); fillAndPrimitives(); depthOrder(); comparisons(); blending(); perspective();
    textureFormats(); textureState(); targetsAndScissor(); validation(); pools(); fuzz();
    return 0;
}
