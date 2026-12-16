/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Host test of the command encoder of the Warp3D driver (drivers/warp3d/enc.c):
 * what it writes goes into the rasterizer of the fork (rtg3d.c) the way test.c feeds it.
 * Draws the acceptance scene (dumps enc-A.rgba, enc-B.rgba; run.sh compares them with the
 * frames of test.c), then the three things the driver relies on: retry after "unmapped",
 * a draw larger than the work budget, and batches that overflow the arena.
 */
#include "rtg3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GUEST_BYTES (4u * 1024u * 1024u)
#define ARENA 0x200000u
#define TEX 0x100000u
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL enc-test line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static uint8_t *guest, *vram, *pages[4096];
static uint8_t mapped[GUEST_BYTES / 4096];

/* Reading a page is what gives the guest CPU a translation for it */
static uint8_t *touched(uint32_t ea)
{
    static uint8_t nothing;
    if (ea >= GUEST_BYTES) return &nothing; /* an address the guest does not have */
    mapped[ea >> 12] = 1;
    return guest + ea;
}
#define RTG3D_GUEST_PTR(ea) touched(ea)
#include "../../drivers/warp3d/enc.c"

static void *mapGuest(uint32_t ea, int write)
{
    (void)write;
    return ea < GUEST_BYTES && mapped[ea >> 12] ? guest + ea : NULL;
}
static uint32_t submit(uint32_t ea, uint32_t bytes) { return rtg3dExecute(ea, bytes, mapGuest, pages); }

static void word(uint32_t ea, uint32_t n)
{
    guest[ea] = (uint8_t)(n >> 24); guest[ea + 1] = (uint8_t)(n >> 16); guest[ea + 2] = (uint8_t)(n >> 8); guest[ea + 3] = (uint8_t)n;
}
static uint32_t pixel(const struct enc *e, uint32_t x, uint32_t y)
{
    const uint8_t *p = vram + e->target[0] + y * e->target[3] + x * 4;
    return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}
static void triangle(struct enc *e, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t colour)
{
    uint32_t *p = enc_vertices(e, RTG3D_TRIANGLES, 3);
    CHECK(p);
    enc_vertex(p, x0, y0, .5f, 1, 0, 0, colour);
    enc_vertex(p + 8, x1, y1, .5f, 1, 1, 0, colour);
    enc_vertex(p + 16, x2, y2, .5f, 1, 0, 1, colour);
}
static void start(struct enc *e, uint32_t w, uint32_t h)
{
    rtg3dReset();
    memset(mapped, 1, sizeof(mapped));
    memset(vram, 0xa5, RTG3D_VIDEO_BYTES);
    enc_init(e, guest + ARENA, ARENA, submit);
    enc_target(e, 1, 0, w, h, w * 4, RTG3D_BGRA8);
}

static void native_create(void)
{
    struct enc e;
    uint32_t s[RTG3D_STATE_WORDS];
    start(&e, 64, 64);
    word(TEX, 0x112233ff); word(TEX + 4, 0xdeadbeef);
    word(TEX + 8, 0x445566ff);
    e.create_pitch = 8;
    e.create_format = RTG3D_RGBA8;
    uint32_t before = e.submits;
    CHECK(enc_tex_create_level(&e, 1, 0, 1, 2, TEX) == 0);
    CHECK(e.submits == before + 1);
    e.create_pitch = 0;
    memcpy(s, e.state, sizeof(s));
    s[RTG3D_S_FLAGS] |= RTG3D_TEXTURE; s[RTG3D_S_TEXTURE] = 1;
    enc_state(&e, s);
    triangle(&e, 0, 0, 64, 0, 0, 64, 0xffffffff);
    CHECK(enc_flush(&e) == 0);
    CHECK(pixel(&e, 4, 8) == 0xff112233 && pixel(&e, 4, 48) == 0xff445566);
    puts("PASS native CREATE: one submit, RGBA8 and padded row pitch");
}

static void acceptance(void)
{
    struct enc e;
    uint32_t s[RTG3D_STATE_WORDS];
    start(&e, 640, 480);
    word(TEX, 0xffff0000); word(TEX + 4, 0xff00ff00);
    CHECK(enc_tex_create(&e, 1, 2, 1, TEX) == 0);
    CHECK(enc_tex_update(&e, 1, 0, 0, 2, 1, RTG3D_ARGB8, TEX, 8) == 0);
    memcpy(s, e.state, sizeof(s));
    s[RTG3D_S_FLAGS] |= RTG3D_TEXTURE; s[RTG3D_S_TEXTURE] = 1;
    enc_state(&e, s);
    for (int frame = 0; frame < 2; frame++) {
        if (frame) {
            word(TEX, 0x0000ffff); word(TEX + 4, 0xffff00ff);
            CHECK(enc_tex_update(&e, 1, 0, 0, 2, 1, RTG3D_RGBA8, TEX, 8) == 0);
        }
        uint32_t before = e.submits;
        enc_clear(&e, 3, 0, 0, 640, 480, 0xff000000, 1);
        triangle(&e, 64, 48, 576, 48, 64, 432, 0xffffffff);
        CHECK(e.submits == before);              /* nothing leaves before the flush */
        CHECK(enc_flush(&e) == 0);
        CHECK(e.submits == before + 1);          /* target, state, clear and draw in one submission */
        FILE *f = fopen(frame ? "enc-B.rgba" : "enc-A.rgba", "wb");
        CHECK(f);
        for (uint32_t y = 0; y < 480; y++) {
            for (uint32_t x = 0; x < 640; x++) {
                int edge = 3840 - 3 * (int)(2 * x + 1) - 4 * (int)(2 * y + 1);
                uint32_t expected = 0xff000000, c = pixel(&e, x, y);
                if (x >= 64 && y >= 48 && edge > 0)
                    expected = frame ? (x < 320 ? 0xff0000ff : 0xffffff00) : (x < 320 ? 0xffff0000 : 0xff00ff00);
                CHECK(c == expected);
                uint8_t rgba[] = { (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, (uint8_t)(c >> 24) };
                CHECK(fwrite(rgba, 4, 1, f) == 1);
            }
        }
        CHECK(fclose(f) == 0);
    }
    CHECK(!e.errors);
}

static void unmapped(void)
{
    struct enc e;
    start(&e, 64, 64);
    word(TEX, 0xff102030);
    mapped[TEX >> 12] = 0;                       /* texture source */
    CHECK(enc_tex_create(&e, 1, 1, 1, TEX) == 0);
    mapped[TEX >> 12] = 0;
    CHECK(enc_tex_update(&e, 1, 0, 0, 1, 1, RTG3D_ARGB8, TEX, 4) == 0);
    enc_clear(&e, 3, 0, 0, 64, 64, 0xff000000, 1);
    triangle(&e, 0, 0, 64, 0, 0, 64, 0xff0000ff);
    mapped[ARENA >> 12] = 0;                     /* command buffer */
    mapped[(ARENA + ENC_CMD_WORDS * 4) >> 12] = 0; /* vertices */
    CHECK(enc_flush(&e) == 0 && !e.errors);
    CHECK(pixel(&e, 5, 5) == 0xff0000ff);
    /* A page that never gets a translation: the command is given up after the tries and reported, the rest still runs */
    CHECK(RTG3D_STATUS_REASON(enc_tex_create(&e, 2, 1, 1, GUEST_BYTES + 4096)) == RTG3D_UNMAPPED);
    CHECK(e.errors == 1 && RTG3D_STATUS_REASON(e.first_error) == RTG3D_UNMAPPED && e.first_error_op == RTG3D_TEXTURE_CREATE);
    /* out-of-range and NaN coordinates are clamped, not rejected with the whole draw */
    triangle(&e, 0, 0, 1e9f, 0, 0, 64, 0xff00ff00);
    uint32_t *v = enc_vertices(&e, RTG3D_POINTS, 1);
    enc_vertex(v, 40, 40, NAN, -1, NAN, INFINITY, 0xffff0000);
    CHECK(enc_flush(&e) == 0 && e.errors == 1);
    CHECK(pixel(&e, 5, 5) == 0xff00ff00 && pixel(&e, 40, 40) == 0xffff0000);
}

static void budget(void)
{
    struct enc e;
    uint32_t s[RTG3D_STATE_WORDS];
    start(&e, 1920, 1080);
    memcpy(s, e.state, sizeof(s));
    s[RTG3D_S_FLAGS] |= RTG3D_BLEND_ENABLE; s[RTG3D_S_SRC_FACTOR] = s[RTG3D_S_DST_FACTOR] = RTG3D_ONE;
    enc_state(&e, s);
    enc_clear(&e, 3, 0, 0, 1920, 1080, 0xff000000, 1);
    /* 200 triangles over the whole target: 13 times the work budget of one submission, in one DRAW.
     * Additive blending shows a triangle drawn twice or not at all. */
    for (int i = 0; i < 200; i++) triangle(&e, 0, 0, 3840, 0, 0, 2160, 0x00010101);
    uint32_t before = e.submits;
    CHECK(enc_flush(&e) == 0 && !e.errors);
    CHECK(e.submits > before + 13);
    CHECK(pixel(&e, 0, 0) == 0xffc8c8c8 && pixel(&e, 1919, 1079) == 0xffc8c8c8 && pixel(&e, 700, 500) == 0xffc8c8c8);
    /* More triangles than the arena holds, with state changes in between: flushed on the way, all drawn once */
    enc_clear(&e, 3, 0, 0, 1920, 1080, 0xff000000, 1);
    before = e.submits;
    for (int i = 0; i < 2500; i++) {
        s[RTG3D_S_ALPHA_REF] = (uint32_t)(i / 500);
        enc_state(&e, s);
        triangle(&e, 0, 0, 16, 0, 0, 16, i % 10 ? 0 : 1); /* 250 times blue + 1 */
    }
    CHECK(enc_flush(&e) == 0 && !e.errors);
    CHECK(e.submits - before == 3);              /* 2500 * 3 vertices / 3072 per arena, rounded up */
    CHECK(pixel(&e, 2, 2) == 0xff0000fa);
}

/* Each state word must independently close an open DRAW. Also exercise
 * changes which cancel in an XOR checksum, and a practically full arena. */
static void append_checks(void)
{
    struct enc e;
    start(&e, 64, 64);
    uint32_t s[RTG3D_STATE_WORDS], stencil[8];
    memcpy(s, e.state, sizeof s);
    memcpy(stencil, e.stencil, sizeof stencil);
    for (unsigned j = 0; j < RTG3D_STATE_WORDS + 8; ++j) {
        CHECK(enc_vertices(&e, RTG3D_TRIANGLES, 3));
        unsigned off = e.open, words = e.words;
        enc_state(&e, s);
        enc_stencil(&e, stencil);
        CHECK(enc_vertices(&e, RTG3D_TRIANGLES, 3));
        CHECK(e.open == off && e.words == words && enc_be(e.cmd[off+3]) == 6);
        if (j < RTG3D_STATE_WORDS) {
            s[j] ^= 0x80000000u;
            enc_state(&e,s);
        } else {
            stencil[j-RTG3D_STATE_WORDS] ^= 0x80000000u;
            enc_stencil(&e,stencil);
        }
        CHECK(!e.open && !memcmp(s,e.state,sizeof s) && !memcmp(stencil,e.stencil,sizeof stencil));
    }
    CHECK(enc_vertices(&e, RTG3D_TRIANGLES, 3));
    s[2] ^= 1; s[3] ^= 1;
    enc_state(&e,s);
    CHECK(!e.open);
    /* Discard the intentionally invalid state. Fill a valid stream to
     * the prologue reserve limit with clears, then extend the last draw. */
    start(&e, 64, 64);
    unsigned initial = e.submits; /* enc_target fences the previous binding */
    triangle(&e, 0,0,16,0,0,16,0xff0000ff);
    unsigned reserve = 26+RTG3D_COMBINE_WORDS+2+RTG3D_STATE_WORDS;
    while (e.words+9+7+reserve <= ENC_CMD_WORDS)
        enc_clear(&e,1,0,0,64,64,0xff000000,1);
    triangle(&e, 0,0,16,0,0,16,0xffff0000);
    unsigned off = e.open;
    triangle(&e, 0,0,16,0,0,16,0xff00ff00);
    CHECK(e.words+7+reserve > ENC_CMD_WORDS);
    CHECK(e.submits == initial && e.open == off && enc_be(e.cmd[off+3]) == 6);
    CHECK(!enc_finish(&e) && pixel(&e,2,2)==0xff00ff00);
    puts("PASS repeated draw, state boundaries and command-space reserve");
}

int main(void)
{
    guest = calloc(1, GUEST_BYTES); vram = malloc(RTG3D_VIDEO_BYTES);
    CHECK(guest && vram);
    for (uint32_t i = 0; i < 4096; i++) pages[i] = vram + i * 4096;
    native_create(); acceptance(); unmapped(); budget(); append_checks();
    puts("PASS driver encoder: acceptance frames, one submission per frame, unmapped retry, work budget split, arena overflow");
    free(guest); free(vram);
    return 0;
}
