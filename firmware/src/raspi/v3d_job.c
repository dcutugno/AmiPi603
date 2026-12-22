/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

    Stage 3 list/record flow follows Mesa v3dx_draw.c/v3dx_rcl.c and
    the MIT Random06457 gl_rainbow_triangle.cpp (revision recorded in V3D.md).
    Copyright (c) 2022 Random06457

    The clear-list ordering and GFXH-1742 workaround are adapted from Mesa
    src/gallium/drivers/v3d/v3dx_rcl.c and
    src/broadcom/vulkan/v3dvx_meta_common.c, revision
    5719eb72fdfa70add61954c51e066b7d3642c729. Field layout: cle/v3d_packet.xml, v42.

    Mip slice layout adapted from Mesa v3d_resource.c:v3d_setup_slices (same revision).
    Copyright (C) 2012 Rob Clark <robclark@freedesktop.org>
    Copyright © 2014-2017 Broadcom
    UIF conversion adapted from src/broadcom/common/v3d_tiling.c (same Mesa revision).
    Copyright © 2017 Broadcom
    Copyright © 2021 Raspberry Pi Ltd

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice (including the next
    paragraph) shall be included in all copies or substantial portions of the
    Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
    THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
    IN THE SOFTWARE.
*/

#include "config.h"
#include "hdmi_audio_yield.h"
#if (PPC_BOARD && PPC_V3D) || defined(V3D_HOST_TEST)
#include "v3d_job.h"
#if PI5_V3D
#include "../bcm2712/v71_shaders.h"
extern unsigned v71_revision;
#define SUBPIXEL 64
#define TILE_CONFIG ((3u << 8) | (3u << 11))
#else
#include "v3d_shaders.h"
#define SUBPIXEL 256
#define TILE_CONFIG 0u
#endif
#include "rtg3d_protocol.h"
static uint8_t* emit(uint8_t* p, unsigned opcode, unsigned bytes, uint64_t value)
{
    *p++ = opcode;
    for (unsigned i = 0; i < bytes; i++) {
        *p++ = value >> (8 * i);
    }
    return p;
}

static void bits(uint8_t* p, unsigned start, unsigned count, uint32_t value)
{
    for (unsigned i = 0; i < count; i++) {
        if ((value >> i) & 1) {
            p[(start + i) / 8] |= 1u << ((start + i) & 7);
        }
    }
}

static void program(uint8_t* p, const uint64_t* code, unsigned bytes)
{
    for (unsigned i = 0; i < bytes / 8; i++) {
        v3dStoreLe32(p + i * 8, code[i]);
        v3dStoreLe32(p + i * 8 + 4, code[i] >> 32);
    }
}


unsigned v3dUifOffset(unsigned height, unsigned x, unsigned y)
{
    unsigned rows = (height + 7) / 8;
    return ((x / 32) * rows * 4 + (y / 8) * 4 + (x / 8) % 4) * 256 +
           ((y & 4) ? 128 : 0) + ((x & 4) ? 64 : 0) + (y & 3) * 16 + (x & 3) * 4;
}

static unsigned alignMip(unsigned v, unsigned a) { return (v + a - 1) & ~(a - 1); }
static unsigned minifyMip(unsigned v, unsigned l) { v >>= l; return v ? v : 1; }
static unsigned potMip(unsigned v) { unsigned p = 1; while (p < v) { p *= 2; } return p; }
unsigned v3dMipLayout(unsigned width, unsigned height, struct V3dMip* levels)
{
    // reserve all 12 wire levels on the first nonzero-level upload; level 0 keeps proven forced UIF/no XOR.
    unsigned offset = 0, pw = 2 * potMip(minifyMip(width, 1)), ph = 2 * potMip(minifyMip(height, 1));
    for (int l = RTG3D_LEVELS - 1; l >= 0; l--) {
        unsigned w = minifyMip(l < 2 ? width : pw, l), h = minifyMip(l < 2 ? height : ph, l), tiling;
        if (l && (w <= 4 || h <= 4)) { tiling = 1; w = alignMip(w, 4); h = alignMip(h, 4); }
        else if (l && w <= 16) { tiling = w <= 8 ? 2 : 3; w = alignMip(w, tiling == 2 ? 8 : 16); h = alignMip(h, 8); }
        else {
            tiling = 4; w = alignMip(w, 32); h = alignMip(h, 8);
            if (l) {
                unsigned rows = h / 8, rem = rows % 32, pad = 0;
                if (rem && rem < 6 && rows >= 32) { pad = 6 - rem; }
                if (rem > 26) { pad = 32 - rem; }
                h += pad * 8;
            }
        }
        levels[l] = (struct V3dMip){ offset, w, h, tiling };
        unsigned size = w * h * 4;
        if (l == 1 && w > 32 && h > 26 * 8) { size = alignMip(size, 4096); }
        offset += size;
    }
    unsigned pad = alignMip(levels[0].offset, 4096) - levels[0].offset;
    for (unsigned l = 0; l < RTG3D_LEVELS; l++) { levels[l].offset += pad; }
    return alignMip(offset + pad, 4096);
}
unsigned v3dMipOffset(const struct V3dMip* l, unsigned x, unsigned y)
{
    unsigned pixel = (y & 3) * 16 + (x & 3) * 4;
    if (l->tiling == 1) { return l->offset + (x / 4 + y / 4) * 64 + pixel; }
    if (l->tiling < 4) {
        return l->offset + ((y / 8) * (l->tiling - 1) + x / 8) * 256 +
               (x & 4 ? 64 : 0) + (y & 4 ? 128 : 0) + pixel;
    }
    return l->offset + v3dUifOffset(l->height, x, y);
}

#include "v3d_mt.h"

void v3dJobStart(uint8_t* arena, struct V3dJob* j)
{
    // fixed partitions with checked draw/vertex caps; never reference guest memory from a list.
    if (!j->programs_ready) {
        j->code_dirty = 1;
        for (unsigned i = 0; i < G_CODE_BYTES; i += 4) { v3dStoreLe32(arena + G_CODE + i, 0); }
        program(arena + G_CODE, v3d_guest_cs_words, sizeof(v3d_guest_cs_words));
        program(arena + G_CODE + 1024, v3d_guest_vs_words, sizeof(v3d_guest_vs_words));
        program(arena + G_CODE + 2048, v3d_guest_color_fs_words, sizeof(v3d_guest_color_fs_words));
        program(arena + G_CODE + 3072, v3d_guest_mod_fs_words, sizeof(v3d_guest_mod_fs_words));
        program(arena + G_CODE + 4096, v3d_guest_replace_fs_words, sizeof(v3d_guest_replace_fs_words));
        program(arena + G_CODE + 5120, v3d_guest_decal_fs_words, sizeof(v3d_guest_decal_fs_words));
        program(arena + G_CODE + 6144, v3d_guest_blend_fs_words, sizeof(v3d_guest_blend_fs_words));
        program(arena + G_CODE + 7168, v3d_guest_color_alpha_fs_words, sizeof(v3d_guest_color_alpha_fs_words));
        program(arena + G_CODE + 8192, v3d_guest_mod_alpha_fs_words, sizeof(v3d_guest_mod_alpha_fs_words));
        program(arena + G_CODE + 9216, v3d_guest_replace_alpha_fs_words, sizeof(v3d_guest_replace_alpha_fs_words));
        program(arena + G_CODE + 10240, v3d_guest_decal_alpha_fs_words, sizeof(v3d_guest_decal_alpha_fs_words));
        program(arena + G_CODE + 11264, v3d_guest_blend_alpha_fs_words, sizeof(v3d_guest_blend_alpha_fs_words));
#if PI5_QPU_GEO
        _Static_assert(G_GEO_CS + sizeof(v71_geo_cs) <= G_GEO_VS, "CS space");
        _Static_assert(G_GEO_VS + sizeof(v71_geo_vs) <= G_UNIFORM, "VS space");
        program(arena + G_GEO_CS, v71_geo_cs, sizeof(v71_geo_cs));
        program(arena + G_GEO_VS, v71_geo_vs, sizeof(v71_geo_vs));
#endif

        for (unsigned i = 0; i < G_FOG_CODE_BYTES; i += 4) { v3dStoreLe32(arena + G_FOG_CODE + i, 0); }
        program(arena + G_FOG_CODE + 0, v3d_guest_color_fog_fs_words, sizeof(v3d_guest_color_fog_fs_words));
        program(arena + G_FOG_CODE + 2048, v3d_guest_mod_fog_fs_words, sizeof(v3d_guest_mod_fog_fs_words));
        program(arena + G_FOG_CODE + 4096, v3d_guest_replace_fog_fs_words, sizeof(v3d_guest_replace_fog_fs_words));
        program(arena + G_FOG_CODE + 6144, v3d_guest_decal_fog_fs_words, sizeof(v3d_guest_decal_fog_fs_words));
        program(arena + G_FOG_CODE + 8192, v3d_guest_blend_fog_fs_words, sizeof(v3d_guest_blend_fog_fs_words));
        program(arena + G_FOG_CODE + 10240, v3d_guest_color_alpha_fog_fs_words, sizeof(v3d_guest_color_alpha_fog_fs_words));
        program(arena + G_FOG_CODE + 12288, v3d_guest_mod_alpha_fog_fs_words, sizeof(v3d_guest_mod_alpha_fog_fs_words));
        program(arena + G_FOG_CODE + 14336, v3d_guest_replace_alpha_fog_fs_words, sizeof(v3d_guest_replace_alpha_fog_fs_words));
        program(arena + G_FOG_CODE + 16384, v3d_guest_decal_alpha_fog_fs_words, sizeof(v3d_guest_decal_alpha_fog_fs_words));
        program(arena + G_FOG_CODE + 18432, v3d_guest_blend_alpha_fog_fs_words, sizeof(v3d_guest_blend_alpha_fog_fs_words));

        for (unsigned i = 0; i < 1024; i += 4) { v3dStoreLe32(arena + G_MT_VS + i, 0); }
        program(arena + G_MT_VS, v3d_mt_words + v3d_mt_blocks[V3D_MT_VS].offset,
                v3d_mt_blocks[V3D_MT_VS].count * 8);
        for (unsigned i = 0; i < 3; i++) {
            const struct V3dMtBlock* b = v3d_mt_blocks + V3D_MT_VS_FACTOR0 + i;
            program(arena + G_MT_VS + (i + 1) * 1024, v3d_mt_words + b->offset, b->count * 8);
        }
        j->programs_ready = 1;
    }
    j->direct_address = 0;
#if PI5_V3D && PI5_TILE_IO
    for (unsigned i = 0; i < 9; i++) { j->coverage[i] = 0; }
    j->depth_used = 0;
#endif
    j->factor_used = j->fog_used = j->mt_used = j->mt_code_bytes = j->stencil_used = 0;
    for (unsigned i = 0; i < 128; i += 4) { v3dStoreLe32(arena + G_TILE + i, 0); }
    uint8_t* u = arena + G_UNIFORM;
    v3dStoreLe32(u, v3dFloatRatio(-(int)j->width, 2));
    v3dStoreLe32(u + 4, v3dFloatRatio(-(int)j->height, 2));
    v3dStoreLe32(u + 8, v3dFloatRatio(SUBPIXEL, 1));
    v3dStoreLe32(u + 12, v3dFloatRatio(2, j->width));
    v3dStoreLe32(u + 16, v3dFloatRatio(-2, j->height));
    v3dStoreLe32(u + 20, 0x40000000);
    v3dStoreLe32(u + 24, 0xbf800000);
    uint8_t* p = arena + G_BCL;
    p = emit(p, 119, 1, 0);
    p = emit(p, 120, 8, TILE_CONFIG | 4 | ((uint64_t)(j->width - 1) << 32) | ((uint64_t)(j->height - 1) << 48));
    p = emit(p, 19, 0, 0);
    p = emit(p, 92, 4, 0);
    p = emit(p, 6, 0, 0);
    p = emit(p, 104, 4, 0x3f800000);
    p = emit(p, 105, 4, 0x3f800000);
    p = emit(p, 110, 8, (uint64_t)v3dFloatRatio(j->width * (SUBPIXEL / 2), 1) |
                         ((uint64_t)v3dFloatRatio(-(int)j->height * (SUBPIXEL / 2), 1) << 32));
    p = emit(p, 111, 8, UINT64_C(0x3f0000003f000000));
    p = emit(p, 109, 8, UINT64_C(0x3f80000000000000));
    p = emit(p, 108, 8, (uint64_t)(j->width * 128) | ((uint64_t)(j->height * 128) << 32));
    p = emit(p, 97, 0, 0);
    p = emit(p, 99, 0, 0);
    p = emit(p, 100, 4, 0xf00); // Affine RGBA, perspective UV. W still supplied to the FS.
    p = emit(p, 88, 0, 0);
    p = emit(p, 74, 1, 0);
    p = emit(p, 91, 4, 0x3f80000f);
    p = emit(p, 71, 1, 0x44);
    j->bcl_bytes = p - arena - G_BCL;
    j->draws = j->vertices = 0;
    j->pressure = ((j->width + 63) / 64) * ((j->height + 63) / 64) * 128 + 8192;
}

static void textureState(uint8_t* tex, uint8_t* sampler, struct V3dJobTexture t, const uint32_t* s)
{
        v3dStoreLe32(tex, V3D_GUEST_VA + G_TEXTURE + t.offset);
        #if PI5_V3D
        bits(tex, 33, 24,
#else
        bits(tex, 32, 26,
#endif
            ((t.width + 31) & ~31u) * ((t.height + 7) & ~7u) / 16);
        bits(tex, 58, 14, t.width);
        bits(tex, 72, 14, t.height);
        bits(tex, 86, 14, 1);
        bits(tex, 100, 7, 4);
        bits(tex, 107, 1, 1);
        bits(tex, 108, 3, 2);
        bits(tex, 111, 3, 3);
        bits(tex, 114, 3, 4);
        bits(tex, 117, 3, 5);
        bits(tex, 120, 4, t.max_level);
        bits(tex, 134, 1, 1);
        bits(tex, 135, 1, 1);
        unsigned filter = s[0], mip = rtg3dMipFilter(filter);
        sampler[0] = (mip == 2 ? 0 : 4) | (!rtg3dMinLinear(filter) << 1) | !rtg3dMagLinear(filter);
        // 1/256 permits min/mag selection without sampling level 1 (Mesa create_sampler_state).
        if (filter >= 16) { bits(sampler, 20, 12, mip ? t.max_level * 256 : 1); }
        sampler[6] = (!s[1]) | ((!s[2]) << 3);
}

void v3dJobDraw(uint8_t* arena, struct V3dJob* j, const uint32_t* s,
               struct V3dJobTexture t, unsigned first_vertex, unsigned count)
{
    unsigned factor = (s[0] & RTG3D_FOG) && j->fog[0] == 4;
    unsigned multi = factor || (s[0] & RTG3D_COMBINE), dual = !!(s[0] & RTG3D_TEXTURE1);
    unsigned textured = !!(s[RTG3D_S_FLAGS] & RTG3D_TEXTURE);
    uint32_t classic[RTG3D_COMBINE_WORDS] = { 0 };
    const uint32_t* combine = j->combine;
    if (factor && !(s[0] & RTG3D_COMBINE)) {
        // reuse the checked combiner blocks for the four classic environments.
        combine = classic;
        if (textured) {
            classic[4] = classic[5] = 4; classic[7] = classic[10] = 2;
            classic[12] = classic[13] = 1; classic[14] = s[RTG3D_S_ENV_COLOR];
            if (s[RTG3D_S_ENV] == RTG3D_REPLACE) { classic[4] = classic[5] = 2; }
            if (s[RTG3D_S_ENV] == RTG3D_DECAL) {
                classic[4] = 8; classic[5] = 1; classic[6] = 2; classic[7] = 0; classic[8] = 10;
            }
            if (s[RTG3D_S_ENV] == RTG3D_BLEND) {
                classic[4] = 8; classic[6] = 4; classic[7] = 0; classic[8] = 2;
            }
        }
    }
    unsigned variant = !textured ? 0 : s[RTG3D_S_ENV] == RTG3D_REPLACE ? 2 :
                       s[RTG3D_S_ENV] == RTG3D_MODULATE ? 1 : s[RTG3D_S_ENV] + 1;
    unsigned alpha = (s[RTG3D_S_FLAGS] & RTG3D_ALPHA_TEST) && s[RTG3D_S_ALPHA_FUNC] != RTG3D_ALWAYS;
    if (alpha) { variant += 5; }
    unsigned fog = !!(s[RTG3D_S_FLAGS] & RTG3D_FOG);
    unsigned uniform_offset = multi ? G_MT_UNIFORM + j->draws * 128 : fog ? G_FOG_UNIFORM + j->draws * 128 : G_RECORD + j->draws * 256 + 192;
    if (fog) { j->fog_used = 1; }
    unsigned offset = G_RECORD + j->draws * 256;
    uint32_t address = V3D_GUEST_VA + offset;
    uint8_t* record = arena + offset;
    for (unsigned i = 0; i < 256; i += 4) { v3dStoreLe32(record + i, 0); }
#if PI5_V3D
    // D0 added draw-index flags. The six address words retain their positions.
    unsigned flags71 = 2u | ((2u | alpha) << 8) | (1u << 12) | (1u << 18);
    if (v71_revision >= 10)
        flags71 = 2u | ((2u | alpha) << 12) | (1u << 15) | (1u << 21);
    v3dStoreLe32(record, flags71);
#else
    record[0] = 2;
    record[1] = 0x12 | alpha;
    record[2] = 4;
#endif
    record[3] = (dual ? 9 : textured ? 6 : 4) + factor;
    if (factor) { j->factor_used = 1; }
    record[4] = record[5] = 1;
    record[6] = record[7] = 2;
    v3dStoreLe32(record + 8, V3D_GUEST_VA + G_UNIFORM + 64);
    v3dStoreLe32(record + 12, (multi ? mtProgram(arena, j, combine, dual, fog, alpha, factor, textured) :
        V3D_GUEST_VA + (fog ? G_FOG_CODE + variant * 2048 : G_CODE + 2048 + variant * 1024)) | 5);
    v3dStoreLe32(record + 16, V3D_GUEST_VA + uniform_offset);
    v3dStoreLe32(record + 20, (V3D_GUEST_VA + (factor ? G_MT_VS + (dual ? 3 : textured ? 2 : 1) * 1024 : dual ? G_MT_VS : G_CODE + 1024)) | 7);
    v3dStoreLe32(record + 24, V3D_GUEST_VA + G_UNIFORM);
    v3dStoreLe32(record + 28, (V3D_GUEST_VA + G_CODE) | 7);
    v3dStoreLe32(record + 32, V3D_GUEST_VA + G_UNIFORM);
#if PI5_V3D
    record[5] = record[7] = 0; // shared VPM input/output
    // The VC VII record is 32 bytes and omits the default-attribute pointer.
    for (unsigned i = 8; i < 32; ++i) record[i] = record[i+4];
    if (multi) record[8] &= ~1u;
    if (factor || dual) record[16] &= ~1u;
    const unsigned attributes = 32;
#else
    const unsigned attributes = 36;
#endif
    for (unsigned a = 0; a < (dual || factor ? 4u : 3u); a++) {
        uint8_t* p = record + attributes + a * 16;
        v3dStoreLe32(p, V3D_GUEST_VA + (factor ? G_FACTOR_VERTEX : dual ? G_MT_VERTEX : G_VERTEX) + (a == 3 ? 40 : a * 16));
        // Vec size is component count & 3 (0 means four), not four minus count.
        // UV1/Q1 must fetch all three floats; scalar fetch replaces V1/Q1 with defaults.
        p[4] = a == 2 ? 10 : a == 3 && !factor ? 11 : 8; // Float vec2/vec3/vec4.
        p[5] = a == 0 ? 0x44 : a == 1 ? 0x40 : a == 2 ? 0x20 : factor ? 0x40 : 0x30;
        v3dStoreLe32(p + 8, factor ? 56 : dual ? 52 : 40);
        v3dStoreLe32(p + 12, first_vertex + count - 1);
    }
    uint8_t* u = arena + uniform_offset;
    if (fog || multi) {
        for (unsigned i = 0; i < 128; i += 4) { v3dStoreLe32(u + i, 0); }
        v3dStoreLe32(u, !!(s[0] & RTG3D_PERSPECTIVE));
        v3dStoreLe32(u + 4, 0x3f800000); u += 8;
        if (multi) { v3dStoreLe32(u, 0x3f000000); u += 4; }
    }
    if (textured) {
        v3dStoreLe32(u, (address + 128) | 3);
        v3dStoreLe32(u + 4, address + 160);
        u += 8;
        if (!multi && s[RTG3D_S_ENV] != RTG3D_MODULATE) {
            v3dStoreLe32(u, 0x3f800000);
            u += 4;
        }
        if (!multi && s[RTG3D_S_ENV] == RTG3D_BLEND) {
            for (unsigned c = 0; c < 3; c++) {
                v3dStoreLe32(u, v3dFloatRatio((s[RTG3D_S_ENV_COLOR] >> (16-8*c)) & 255, 255)); u += 4;
            }
        }
        textureState(record + 128, record + 160, t, s + RTG3D_S_FILTER);
    }
    if (multi) {
        if (dual) {
            textureState(record + 192, record + 224, j->texture1, j->combine + 1);
            v3dStoreLe32(u, (address + 192) | 3); v3dStoreLe32(u + 4, address + 224); u += 8;
        }
        for (unsigned stage = 0; stage < 2; stage++) {
            unsigned color = combine[14 + stage * 11];
            for (unsigned c = 0; c < 4; c++) {
                v3dStoreLe32(u, v3dFloatRatio((color >> (c == 3 ? 24 : 16-8*c)) & 255, 255)); u += 4;
            }
        }
    }
    if (factor) {
        for (unsigned c = 0; c < 3; c++) {
            v3dStoreLe32(u, v3dFloatRatio((j->fog[4] >> (16-8*c)) & 255, 255)); u += 4;
        }
    } else if (fog) {
        v3dStoreLe32(u, j->fog[1]); v3dStoreLe32(u + 4, j->fog[2]);
        v3dStoreLe32(u + 8, j->fog[3]); v3dStoreLe32(u + 12, j->fog[0]);
        v3dStoreLe32(u + 16, 0xbfb8aa3b); v3dStoreLe32(u + 20, 0x3f800000); // -log2(e), 1.
        for (unsigned c = 0; c < 3; c++) { v3dStoreLe32(u + 24 + c * 4, v3dFloatRatio((j->fog[4] >> (16-8*c)) & 255, 255)); }
        u += 36;
    }
    if (alpha) {
        v3dStoreLe32(u, 0x437f0000); // 255.0
        v3dStoreLe32(u + 4, 0x3f000000); // 0.5: software rounds source alpha to UNORM8 before compare.
        v3dStoreLe32(u + 8, s[RTG3D_S_ALPHA_REF]);
        v3dStoreLe32(u + 12, s[RTG3D_S_ALPHA_FUNC]);
        u += 16;
    }
    v3dStoreLe32(u, alpha ? 0xffffff84u : UINT32_MAX); // Invariant FEP Z followed by RGBA F16.

    uint8_t* p = arena + G_BCL + j->bcl_bytes;
    unsigned x = s[RTG3D_S_SCISSOR_X], y = s[RTG3D_S_SCISSOR_Y];
    unsigned w = s[RTG3D_S_SCISSOR_W], h = s[RTG3D_S_SCISSOR_H];
    if (x > j->width) { x = j->width; }
    if (y > j->height) { y = j->height; }
    if (w > j->width - x) { w = j->width - x; }
    if (h > j->height - y) { h = j->height - y; }
    p = emit(p, 107, 8, x | ((uint64_t)y << 16) | ((uint64_t)w << 32) | ((uint64_t)h << 48));
    unsigned flags = s[RTG3D_S_FLAGS];
    unsigned depth = (flags & RTG3D_DEPTH_TEST) ? s[RTG3D_S_DEPTH_FUNC] : RTG3D_ALWAYS;
#if PI5_V3D && PI5_TILE_IO
    j->depth_used |= flags & (RTG3D_DEPTH_TEST | RTG3D_DEPTH_WRITE);
#endif
    p = emit(p, 96, 3, 3 | (depth << 12) | (!!(flags & RTG3D_DEPTH_WRITE) << 15) |
                      (!!(flags & RTG3D_BLEND_ENABLE) << 19) | (j->stencil[0] << 18));
    if (j->stencil[0]) {
        const unsigned* st = j->stencil;
        p = emit(p, 80, 5, st[2] | ((uint64_t)st[3] << 8) | ((uint64_t)st[1] << 16) |
            ((uint64_t)st[5] << 19) | ((uint64_t)st[6] << 22) | ((uint64_t)st[7] << 25) |
            (UINT64_C(3) << 28) | ((uint64_t)st[4] << 32));
        j->stencil_used = 1;
    }
    // RGB565 has implicit destination alpha=1 even across several draws in one job.
    p = emit(p, 87, 4, (s[RTG3D_S_COLOR_MASK] ^ 15) | (j->color_format == RTG3D_BGRA8 ? 0 : 8));
    p = emit(p, 83, 1, !!(flags & RTG3D_BLEND_ENABLE));
    unsigned src = s[RTG3D_S_SRC_FACTOR], dst = s[RTG3D_S_DST_FACTOR];
    unsigned sa = src == 10 ? 1 : src, da = dst == 10 ? 1 : dst;
    src = src == 10 ? 14 : src;
    dst = dst == 10 ? 14 : dst;
    p = emit(p, 84, 4, (1u << 24) | (dst << 20) | (src << 16) | (da << 8) | (sa << 4));
    if (factor) { p = emit(p, 100, 4, (15u | (1u << (dual ? 9 : textured ? 6 : 4))) << 8); }
    p = emit(p, 64, 4, address | (dual || factor ? 4 : 3));
    p = emit(p, 36, 5, ((uint64_t)count << 8) | 4);
    v3dStoreLe32(p, first_vertex);
    p += 4;
    if (factor) { p = emit(p, 100, 4, 0xf00); }
    j->bcl_bytes = p - arena - G_BCL;
    j->draws++;
}

static uint8_t* imagePacket(uint8_t* p, unsigned opcode, unsigned buffer,
                            unsigned format, unsigned pitch, unsigned address)
{
    p = emit(p, opcode, 8, buffer | ((uint64_t)format << 12) |
                            ((uint64_t)(format == 27) << 20) | ((uint64_t)(opcode == 30 && format == 7) << 18) |
                            ((uint64_t)pitch << 28));
    v3dStoreLe32(p, address);
    return p + 4;
}

static uint8_t* clearTile(uint8_t* p)
{
#if PI5_V3D
    return emit(p, 25, 0, 0);
#else
    return emit(p, 25, 1, 3);
#endif
}

void v3dJobFinish(uint8_t* arena, struct V3dJob* j)
{
    arena[G_BCL + j->bcl_bytes++] = 4;
    unsigned format = j->color_format == RTG3D_BGRA8 ? 27 : 7;
    unsigned depth_pitch = ((j->width + 63) & ~63u) * 4;
    unsigned use_depth = !j->color_only;
#if PI5_V3D && PI5_TILE_IO
    // A target change schedules a full depth initialization even on a colour draw.
    j->z_skipped = use_depth && j->draws && !(j->clear & 2) && !j->depth_used && !j->stencil_used;
    if (j->z_skipped) { use_depth = 0; }
#endif
    uint8_t* p = arena + G_TILE;
    p = emit(p, 125, 0, 0);
    if (!(j->clear & 1)) {
        p = imagePacket(p, 30, 0, format, j->pitch, j->raster_source ? j->raster_source : j->direct_address ? j->direct_address : V3D_GUEST_VA + G_COLOR);
    }
    if (use_depth && !(j->clear & 2)) {
        p = imagePacket(p, 30, 9, 40, depth_pitch, V3D_GUEST_VA + G_DEPTH);
    }
    if (j->stencil_used) { p = imagePacket(p, 30, 10, 44, depth_pitch / 4, V3D_GUEST_VA + G_STENCIL); }
    p = emit(p, 26, 0, 0);
    if (j->draws) {
        p = emit(p, 56, 1, 2);
        p = emit(p, 21, 1, 0);
    }
    p = imagePacket(p, 29, 0, format, j->pitch, j->direct_address ? j->direct_address : V3D_GUEST_VA + G_COLOR);
    if (use_depth) { p = imagePacket(p, 29, 9, 40, depth_pitch, V3D_GUEST_VA + G_DEPTH); }
    if (j->stencil_used) { p = imagePacket(p, 29, 10, 44, depth_pitch / 4, V3D_GUEST_VA + G_STENCIL); }
    p = clearTile(p);
    p = emit(p, 27, 0, 0);
    p = emit(p, 18, 0, 0);
    j->tile_bytes = p - arena - G_TILE;
    p = arena + G_RCL;
#if PI5_V3D
    unsigned color = (j->color & 0xff00ff00) | ((j->color & 255) << 16) | ((j->color >> 16) & 255);
    p = emit(p, 121, 8, ((uint64_t)j->width << 8) | ((uint64_t)j->height << 24) |
                         (UINT64_C(1) << 46) | (UINT64_C(3) << 52) | (UINT64_C(3) << 55));
    // Internal RGBA8, 64x64 tiles. Stride in 128-bit units for two rows, minus one.
    p = emit(p, 121, 8, 2 | (31u << 18) | (8u << 27) | ((uint64_t)color << 32));
    p = emit(p, 121, 8, 1 | ((uint64_t)j->depth << 16));
#else
    p = emit(p, 121, 8, ((uint64_t)j->width << 8) | ((uint64_t)j->height << 24) |
                         (UINT64_C(1) << 46)); // Z32F; early-Z disabled.
    // Clear color is internal RGBA byte order even when raster memory is BGRA.
    unsigned color = (j->color & 0xff00ff00) | ((j->color & 255) << 16) | ((j->color >> 16) & 255);
    p = emit(p, 121, 8, 3 | ((uint64_t)color << 8));
    p = emit(p, 121, 8, 1 | (UINT64_C(2) << 6));
    p = emit(p, 121, 8, 2 | ((uint64_t)j->depth << 16));
#endif
    p = emit(p, 126, 1, j->draws ? 5 : 4);
    if (j->draws) {
        p = emit(p, 123, 4, V3D_GUEST_VA + G_POOL);
    }
    unsigned tx = (j->width + 63) / 64, ty = (j->height + 63) / 64;
    unsigned sx = (tx + 1) / 2, sy = (ty + 1) / 2;
    p = emit(p, 122, 8, 0x101 | ((uint64_t)sx << 16) | ((uint64_t)sy << 24) |
                          ((uint64_t)tx << 32) | ((uint64_t)ty << 44));
    for (unsigned i = 0; i < 2; i++) {
        p = emit(p, 124, 3, 0);
        p = emit(p, 26, 0, 0);
        p = imagePacket(p, 29, 8, 0, 0, 0);
        if (!i) { p = clearTile(p); }
        p = emit(p, 27, 0, 0);
    }
    p = emit(p, 19, 0, 0);
    p = emit(p, 20, 8, (uint64_t)(V3D_GUEST_VA + G_TILE) |
                       ((uint64_t)(V3D_GUEST_VA + G_TILE + j->tile_bytes) << 32));
#if PI5_V3D && PI5_TILE_IO
    j->groups_total = sx * sy;
    j->groups_sent = 0;
    unsigned covered = 0;
    if (!j->clear && !j->color_only && !j->direct_address && !j->stencil_used &&
        j->draws && sy <= 9 && sx <= 16) {
        for (unsigned y = 0; y < sy; y++) { covered |= j->coverage[y] & ((1u << sx) - 1); }
    }
#endif
    for (unsigned y = 0; y < sy; y++) {
        for (unsigned x = 0; x < sx; x++) {
#if PI5_V3D && PI5_TILE_IO
            if (covered && !(j->coverage[y] & (1u << x))) { continue; }
            j->groups_sent++;
#endif
            p = emit(p, 23, 2, x | (y << 8));
        }
    }
    p = emit(p, 13, 0, 0);
    j->rcl_bytes = p - arena - G_RCL;
}

void v3dFillPixels(uint8_t* p, unsigned pixels, unsigned color, unsigned bpp)
{
    unsigned word = bpp == 2 ? (color & 65535) * 0x10001u : color;
    unsigned bytes = pixels * bpp;
    for (; bytes >= 16; bytes -= 16, p += 16) {
        if ((bytes&4095)<16) { AUDIO_YIELD(); }
        v3dStoreLe32(p, word); v3dStoreLe32(p + 4, word);
        v3dStoreLe32(p + 8, word); v3dStoreLe32(p + 12, word);
    }
    for (; bytes >= 4; bytes -= 4, p += 4) { v3dStoreLe32(p, word); }
    if (bytes) { p[0] = color; p[1] = color >> 8; }
}

static void clearDepthBox(struct V3dGuestIo* io, unsigned x, unsigned y, unsigned w, unsigned h,
                          unsigned z, void (*cache)(uintptr_t, unsigned, int))
{
    unsigned pitch = ((io->width + 63) & ~63u) * 4;
    for (unsigned row = 0; row < h; row++) {
        AUDIO_YIELD();
        uint8_t* p = io->arena + G_DEPTH + (y + row) * pitch + x * 4;
        // Invalidate before partial-line modification: neighboring depth may have been written by GPU.
        cache((uintptr_t)p, w * 4, 0);
        v3dFillPixels(p, w, z, 4);
        cache((uintptr_t)p, w * 4, 1);
    }
}
void v3dClearDepth(struct V3dGuestIo* io, void (*cache)(uintptr_t, unsigned, int))
{
    unsigned init = io->depth_init;
    for (unsigned i = 0; i < io->clear_count; i++) {
        const uint32_t* c = io->clears + i * 7;
        if ((c[0] & 2) && !c[1] && !c[2] && c[3] == io->width && c[4] == io->height) { init = 0; }
    }
    if (init) { clearDepthBox(io, 0, 0, io->width, io->height, io->depth_value, cache); }
    for (unsigned i = 0; i < io->clear_count; i++) {
        const uint32_t* c = io->clears + i * 7;
        if (c[0] & 2) { clearDepthBox(io, c[1], c[2], c[3], c[4], c[6], cache); }
    }
}


// Runs on core 2 only, after any prior GPU job. Scratch is retained firmware memory.
void v3dStencilIo(struct V3dGuestIo* io, void (*cache)(uintptr_t, unsigned, int))
{
    const unsigned* a = io->stencil_io;
    unsigned pitch = (io->width + 63) & ~63u;
    uint8_t* scratch = io->arena + G_STENCIL_IO;
    for (unsigned y = 0; y < a[4]; y++) {
        AUDIO_YIELD();
        uint8_t* p = io->arena + G_STENCIL + (a[2]+y)*pitch + a[1];
        uintptr_t start = (uintptr_t)p & ~(uintptr_t)63;
        unsigned bytes = (((uintptr_t)p + a[3] + 63) & ~(uintptr_t)63) - start;
        if (!a[3]) { continue; }
        cache(start, bytes, 0);
        for (unsigned x = 0; x < a[3]; x++) {
            if (a[0] == 2) { scratch[x] = p[x]; }
            else if (!a[7] || scratch[RTG3D_MAX_WIDTH+x]) {
                unsigned value = a[0] ? scratch[x] : a[6];
                p[x] = (p[x] & ~a[8]) | (value & a[8]);
            }
        }
        if (a[0] != 2) { cache(start, bytes, 1); }
    }
}
#endif /* (PPC_BOARD && PPC_V3D) || V3D_HOST_TEST */
