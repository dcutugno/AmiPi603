// SPDX-License-Identifier: MPL-2.0
// Host test of SoftComposite's pixel and triangle code (drivers/rtg/softcomp.c): exact 1:1 copy by two triangles with
// no pixel drawn twice on the shared edge, 2x scaling, clipping, ARGB -> BGRA, Src_Over_Dest arithmetic.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint32_t uint32; typedef int32_t int32; typedef uint16_t uint16; typedef uint8_t uint8;
enum { PIXF_A8R8G8B8 = 6, PIXF_A8B8G8R8 = 7, PIXF_R8G8B8A8 = 8, PIXF_B8G8R8A8 = 9 };
enum { COMPOSITE_Clear = 0, COMPOSITE_Src = 1, COMPOSITE_Src_Over_Dest = 3 };
#define COMPFLAG_SrcAlphaOverride (1L << 0)
#define COMPFLAG_IgnoreDestAlpha (1L << 4)
#define COMPFLAG_Color1Modulate (1L << 8)
#define SOFTCOMP_HOST
#include "../../drivers/rtg/softcomp.c"

/* the code keeps big-endian pixels: here 32-bit words in host order stand for them */
static uint32 src[16 * 16], dst[32 * 32];

static struct Job job(uint32 op, uint32 sfmt, uint32 dfmt, uint32 sw, uint32 sh, uint32 dw)
{
    struct Job j; memset(&j, 0, sizeof j);
    j.op = op; j.src_alpha = 255; j.src = (uint8 *)src; j.dst = (uint8 *)dst;
    j.src_bpr = sw * 4; j.dst_bpr = dw * 4; j.src_w = sw; j.src_h = sh;
    assert(layout(sfmt, j.ssh) && layout(dfmt, j.dsh));
    j.mod_a = j.mod_r = j.mod_g = j.mod_b = 255; j.solid = 0xffffffff;
    j.clip_x0 = 0; j.clip_y0 = 0; j.clip_x1 = dw; j.clip_y1 = 32;
    return j;
}

static void quad(const struct Job *j, float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1)
{
    struct V a = { x0, y0, s0, t0 }, b = { x1, y0, s1, t0 }, c = { x0, y1, s0, t1 }, d = { x1, y1, s1, t1 };
    triangle(j, a, b, c);
    triangle(j, b, d, c);
}

int main(void)
{
    for (int i = 0; i < 16 * 16; i++) src[i] = 0xff000000u | (uint32)i * 0x010203u;
    /* 1:1 copy of 8x4 into a 32-wide destination */
    memset(dst, 0, sizeof dst);
    struct Job j = job(COMPOSITE_Src, PIXF_A8R8G8B8, PIXF_A8R8G8B8, 8, 4, 32);
    quad(&j, 0, 0, 8, 4, 0, 0, 8, 4);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 32; x++)
        assert(dst[y * 32 + x] == (x < 8 ? src[y * 8 + x] : 0));
    assert(dst[4 * 32] == 0);
    /* each pixel once: half-transparent white over black gives 128 everywhere, 255 or 192 would mean twice */
    memset(dst, 0, sizeof dst);
    j = job(COMPOSITE_Src_Over_Dest, PIXF_A8R8G8B8, PIXF_A8R8G8B8, 8, 4, 32);
    for (int i = 0; i < 32; i++) src[i] = 0x80ffffffu;
    quad(&j, 0, 0, 8, 4, 0, 0, 8, 4);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) {
        const uint32 p = dst[y * 32 + x];
        assert(((p >> 16) & 255) == 128 && ((p >> 8) & 255) == 128 && (p & 255) == 128 && (p >> 24) == 128);
    }
    /* Src_Over_Dest over an opaque colour: 128/255 of 0xff plus 127/255 of 0x40 = 128 + 32 */
    for (int i = 0; i < 32 * 32; i++) dst[i] = 0xff404040u;
    j = job(COMPOSITE_Src_Over_Dest, PIXF_A8R8G8B8, PIXF_A8R8G8B8, 8, 4, 32);
    j.flags = COMPFLAG_IgnoreDestAlpha;
    quad(&j, 0, 0, 1, 1, 0, 0, 1, 1);
    assert(dst[0] == 0xffa0a0a0u && dst[1] == 0xff404040u);
    /* 2x enlargement */
    for (int i = 0; i < 16 * 16; i++) src[i] = 0xff000000u | (uint32)i;
    memset(dst, 0, sizeof dst);
    j = job(COMPOSITE_Src, PIXF_A8R8G8B8, PIXF_A8R8G8B8, 4, 2, 32);
    quad(&j, 0, 0, 8, 4, 0, 0, 4, 2);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) assert(dst[y * 32 + x] == src[(y / 2) * 4 + x / 2]);
    /* clipping to the destination rectangle */
    memset(dst, 0, sizeof dst);
    j = job(COMPOSITE_Src, PIXF_A8R8G8B8, PIXF_A8R8G8B8, 8, 4, 32);
    j.clip_x0 = 2; j.clip_y0 = 1; j.clip_x1 = 5; j.clip_y1 = 3;
    quad(&j, 0, 0, 8, 4, 0, 0, 8, 4);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) {
        const int in = x >= 2 && x < 5 && y >= 1 && y < 3;
        assert(dst[y * 32 + x] == (in ? src[y * 8 + x] : 0));
    }
    /* ARGB source to a BGRA destination */
    src[0] = 0xff112233u;
    memset(dst, 0, sizeof dst);
    j = job(COMPOSITE_Src, PIXF_A8R8G8B8, PIXF_B8G8R8A8, 1, 1, 32);
    quad(&j, 0, 0, 1, 1, 0, 0, 1, 1);
    assert(dst[0] == 0x332211ffu);
    /* Color1Modulate halves green */
    src[0] = 0xff00ff00u;
    j = job(COMPOSITE_Src, PIXF_A8R8G8B8, PIXF_A8R8G8B8, 1, 1, 32);
    j.flags = COMPFLAG_Color1Modulate; j.mod_g = 128;
    quad(&j, 0, 0, 1, 1, 0, 0, 1, 1);
    assert(dst[0] == 0xff008000u);
    puts("PASS SoftComposite: 1:1 copy, shared edge once, Src_Over_Dest, 2x scale, clipping, ARGB->BGRA, Color1Modulate");
    return 0;
}
