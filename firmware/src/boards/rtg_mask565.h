/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once

/* Blend directly in 5/6/5 space. The destination is a private snapshot:
 * all source and mask reads finish before any guest VRAM is overwritten. */
static inline void mask565Pixel(uint8_t *d, const uint8_t *s, unsigned coverage, unsigned alpha)
{
    unsigned a = (coverage * alpha + 127) / 255;
    unsigned src = s[0] | s[1] << 8, dst = d[0] | d[1] << 8;
    unsigned out = 0;
    for (unsigned k = 0; k < 3; ++k) {
        unsigned shift = k == 0 ? 0 : k == 1 ? 5 : 11, bits = k == 1 ? 63 : 31;
        unsigned v = ((src >> shift) & bits) * a + ((dst >> shift) & bits) * (255-a);
        out |= ((v + 127) / 255) << shift;
    }
    d[0] = out;
    d[1] = out >> 8;
}

#if defined(__aarch64__) && defined(__ELF__)
/* n is a positive multiple of eight. LD1/ST1 preserve PC byte order.
 * No SIMD state escapes into the PPC guest. Products fit in 16 bits.
 * For p <= 65025, round(p/255) = (p+128+((p+128)>>8))>>8. */
extern void pi5MaskSpan(uint8_t *, const uint8_t *, const uint8_t *, unsigned, unsigned);
#define MASK565_CHANNEL \
    " mul v5.8h, v5.8h, v2.8h\n" \
    " mla v5.8h, v6.8h, v3.8h\n" \
    " urshr v6.8h, v5.8h, #8\n" \
    " add v5.8h, v5.8h, v6.8h\n" \
    " urshr v5.8h, v5.8h, #8\n"
__asm__(
".pushsection .text.pi5MaskSpan,\"ax\",%progbits\n"
".balign 32\n"
".global pi5MaskSpan\n"
".type pi5MaskSpan,%function\n"
"pi5MaskSpan:\n"
" stp q0, q1, [sp, #-128]!\n"
" stp q2, q3, [sp, #32]\n"
" stp q4, q5, [sp, #64]\n"
" stp q6, q7, [sp, #96]\n"
" dup v4.8b, w3\n"
"1:\n"
" ld1 {v2.8b}, [x2], #8\n"
" ld1 {v0.16b}, [x1], #16\n"
" ld1 {v1.16b}, [x0]\n"
" cmp w3, #255\n"
" b.eq 2f\n"
" umull v2.8h, v2.8b, v4.8b\n"
" urshr v3.8h, v2.8h, #8\n"
" add v2.8h, v2.8h, v3.8h\n"
" rshrn v2.8b, v2.8h, #8\n"
"2:\n"
" mvn v3.8b, v2.8b\n"
" uxtl v2.8h, v2.8b\n"
" uxtl v3.8h, v3.8b\n"
" ushr v5.8h, v0.8h, #11\n"
" ushr v6.8h, v1.8h, #11\n"
MASK565_CHANNEL
" shl v7.8h, v5.8h, #11\n"
" shl v5.8h, v0.8h, #5\n"
" shl v6.8h, v1.8h, #5\n"
" ushr v5.8h, v5.8h, #10\n"
" ushr v6.8h, v6.8h, #10\n"
MASK565_CHANNEL
" shl v5.8h, v5.8h, #5\n"
" orr v7.16b, v7.16b, v5.16b\n"
" shl v5.8h, v0.8h, #11\n"
" shl v6.8h, v1.8h, #11\n"
" ushr v5.8h, v5.8h, #11\n"
" ushr v6.8h, v6.8h, #11\n"
MASK565_CHANNEL
" orr v7.16b, v7.16b, v5.16b\n"
" st1 {v7.16b}, [x0], #16\n"
" subs w4, w4, #8\n"
" b.ne 1b\n"
" ldp q6, q7, [sp, #96]\n"
" ldp q4, q5, [sp, #64]\n"
" ldp q2, q3, [sp, #32]\n"
" ldp q0, q1, [sp], #128\n"
" ret\n"
".size pi5MaskSpan,.-pi5MaskSpan\n"
".popsection\n");
#undef MASK565_CHANNEL
#else
static void pi5MaskSpan(uint8_t *dst, const uint8_t *src, const uint8_t *mask, unsigned alpha, unsigned n)
{
    for (unsigned x=0; x<n; ++x) mask565Pixel(dst+2*x,src+2*x,mask[x],alpha);
}
#endif
