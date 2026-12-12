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
#if (PPC_BOARD && PPC_V3D) || defined(V3D_HOST_TEST)
#include "v3d_scene.h"
#include "v3d_shaders.h"

uint32_t v3dFloatRatio(int numerator, unsigned denominator)
{
    if (!numerator || !denominator) {
        return 0;
    }
    uint32_t sign = numerator < 0 ? 0x80000000u : 0;
    uint64_t n = numerator < 0 ? -(int64_t)numerator : numerator;
    uint64_t d = denominator;
    int exponent = 127;
    // finite small integer ratios only; both normalization loops bounded by 32.
    for (unsigned i = 0; i < 32 && n < d; i++) {
        n *= 2;
        exponent--;
    }
    for (unsigned i = 0; i < 32 && n >= 2 * d; i++) {
        d *= 2;
        exponent++;
    }
    uint64_t scaled = n << 23;
    uint32_t mantissa = scaled / d;
    uint64_t rem = scaled % d;
    mantissa += rem * 2 > d || (rem * 2 == d && (mantissa & 1));
    if (mantissa == 0x1000000) {
        mantissa >>= 1;
        exponent++;
    }
    return sign | ((uint32_t)exponent << 23) | (mantissa & 0x7fffff);
}

unsigned v3dScenePixelsBytes(const struct V3dScene* scene)
{
    return scene->format == V3D_SCENE_RGB565 ? 2 : 4;
}

unsigned v3dSceneTriangles(const struct V3dScene* scene)
{
    return scene->kind == V3D_SCENE_BENCH ? 400 : scene->kind == V3D_SCENE_DEPTH ? 2 : 1;
}

unsigned v3dUif64Offset(unsigned x, unsigned y)
{
    // 4x4 RGBA8 utile; 2x2 utiles/UIF block; four block columns, eight block rows, no XOR/pad.
    unsigned block_x = x / 8, block_y = y / 8;
    return ((block_x / 4) * 32 + block_y * 4 + block_x % 4) * 256 +
           ((y & 4) ? 128 : 0) + ((x & 4) ? 64 : 0) + (y & 3) * 16 + (x & 3) * 4;
}

uint32_t v3dTexturePattern(unsigned x, unsigned y)
{
    unsigned blue = ((x / 8) ^ (y / 8)) & 1 ? 192 : 64;
    return 0xff000000u | (blue << 16) | ((32 + 3 * y) << 8) | (32 + 3 * x);
}

void v3dTexture64(uint8_t* output)
{
    for (unsigned y = 0; y < 64; y++) {
        for (unsigned x = 0; x < 64; x++) {
            v3dStoreLe32(output + v3dUif64Offset(x, y), v3dTexturePattern(x, y));
        }
    }
}

struct SceneTriangle {
    int x, y, width, height;
    unsigned depth, color, perspective;
};

static struct SceneTriangle sceneTriangle(const struct V3dScene* scene, unsigned index, uint32_t* seed)
{
    struct SceneTriangle t = { 64, 48, 512, 384, 64, 0, 0 }; // Depth /256, colors /256.
    if (scene->kind == V3D_SCENE_DEPTH) {
        unsigned far = index ^ scene->reverse;
        t.depth = far && !scene->equal_depth ? 192 : 64;
        t.color = far ? 1 : 0;
    } else if (scene->kind == V3D_SCENE_TEXTURE) {
        t.y = 64;
        t.width = t.height = 128;
        t.color = 2;
        t.perspective = scene->perspective;
    } else if (scene->kind == V3D_SCENE_BLEND) {
        t.color = 3;
    } else if (scene->kind == V3D_SCENE_BENCH) {
        // Same first-frame LCG positions/areas/depths as tests/rtg3d/w3dtest.c; freeze across frames.
        *seed = *seed * 1103515245u + 12345u;
        t.x = (*seed >> 8) % 580;
        t.y = (*seed >> 18) % 420;
        t.width = t.height = 60;
        t.depth = (*seed >> 4) & 255;
        t.color = 2;
    }
    return t;
}

static unsigned vertexColor(unsigned scheme, unsigned vertex, unsigned channel)
{
    if (scheme == 3) {
        return channel == 0 ? 256 : channel == 1 ? 64 : 128;
    }
    if (channel == 3) {
        return 256;
    }
    if (scheme == 1) {
        return channel == 2 ? 0 : 256; // Far triangle yellow, visibly distinct from RGB gradient.
    }
    if (scheme == 0) {
        return vertex == channel ? 256 : 0;
    }
    return vertex == channel ? 256 : ((channel + 3 - vertex) % 3 == 1 ? 128 : 64);
}

static void sceneVertices(uint8_t* output, const struct V3dScene* scene)
{
    uint32_t seed = 12345;
    for (unsigned i = 0; i < v3dSceneTriangles(scene); i++) {
        struct SceneTriangle t = sceneTriangle(scene, i, &seed);
        for (unsigned v = 0; v < 3; v++, output += 44) {
            int x = t.x + (v == 1 ? t.width : 0);
            int y = t.y + (v == 2 ? t.height : 0);
            unsigned w = t.perspective ? 1u << v : 1;
            v3dStoreLe32(output, v3dFloatRatio((x - 320) * (int)w, 320));
            v3dStoreLe32(output + 4, v3dFloatRatio((240 - y) * (int)w, 240));
            v3dStoreLe32(output + 8, v3dFloatRatio(((int)t.depth - 128) * (int)w, 128));
            v3dStoreLe32(output + 12, v3dFloatRatio(w, 1));
            for (unsigned c = 0; c < 4; c++) {
                v3dStoreLe32(output + 16 + 4 * c, v3dFloatRatio(vertexColor(t.color, v, c), 256));
            }
            // Texture test covers negative and >1 coordinates. Bench uses [0,1].
            int u = v == 1 ? 4 : 0, uv = v == 2 ? 4 : 0;
            if (scene->kind == V3D_SCENE_TEXTURE) {
                u = v == 1 ? 7 : -1;
                uv = v == 2 ? 7 : -1;
            }
            v3dStoreLe32(output + 32, v3dFloatRatio(u, 4));
            v3dStoreLe32(output + 36, v3dFloatRatio(uv, 4));
            v3dStoreLe32(output + 40, v3dFloatRatio(1, w));
        }
    }
}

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

static uint8_t* sceneStore(uint8_t* p, const struct V3dScene* scene, uint32_t target, int none)
{
    uint64_t value = 8;
    if (!none) {
        value = (uint64_t)(scene->format == V3D_SCENE_RGB565 ? 7 : 27) << 12;
        value |= (uint64_t)(scene->format == V3D_SCENE_BGRA || scene->format == V3D_SCENE_ARGB) << 20;
        value |= (uint64_t)(scene->format == V3D_SCENE_ARGB) << 19;
        value |= (uint64_t)(640 * v3dScenePixelsBytes(scene)) << 28;
    }
    p = emit(p, 29, 8, value);
    v3dStoreLe32(p, none ? 0 : target);
    return p + 4;
}

int v3dEncodeScene(uint8_t* draw, size_t draw_size, uint8_t* rcl, size_t rcl_size,
                   uint8_t* tile, size_t tile_size, const struct V3dSceneAddress* a,
                   const struct V3dScene* scene, struct V3dTriangleLists* lists)
{
    // fixed 640x480 experiment, maximum 400 draws; preflight before writing anything.
    if (!draw || !rcl || !tile || !a || !scene || !lists || draw_size < V3D_SCENE_BYTES ||
        rcl_size < 343 || tile_size < 23 || scene->kind > V3D_SCENE_BENCH || scene->format > V3D_SCENE_ARGB ||
        scene->reverse > 1 || scene->lequal > 1 || scene->equal_depth > 1 || scene->linear > 1 ||
        scene->clamp > 1 || scene->perspective > 1 || !a->pool ||
        ((a->draw | a->pool | a->texture) & 4095) || ((a->target | a->tile) & 63) ||
        a->draw > UINT32_MAX - V3D_SCENE_BYTES || a->pool > UINT32_MAX - V3D_SCENE_POOL_BYTES ||
        a->texture > UINT32_MAX - V3D_TEXTURE_BYTES || a->target > UINT32_MAX - V3D_SCENE_IMAGE_BYTES ||
        a->tile > UINT32_MAX - 23) {
        return -1;
    }
    for (unsigned i = 0; i < V3D_SCENE_BYTES; i++) {
        draw[i] = 0;
    }
    int textured = scene->kind == V3D_SCENE_TEXTURE || scene->kind == V3D_SCENE_BENCH;
    program(draw + V3D_SCENE_CS, v3d_scene_cs_words, sizeof(v3d_scene_cs_words));
    program(draw + V3D_SCENE_VS, v3d_scene_vs_words, sizeof(v3d_scene_vs_words));
    program(draw + V3D_SCENE_FS, textured ? v3d_texture_fs_words : v3d_gouraud_fs_words,
            textured ? sizeof(v3d_texture_fs_words) : sizeof(v3d_gouraud_fs_words));
    uint8_t* uniform = draw + V3D_SCENE_UNIF;
    v3dStoreLe32(uniform, v3dFloatRatio(81920, 1));
    v3dStoreLe32(uniform + 4, v3dFloatRatio(-61440, 1));
    v3dStoreLe32(uniform + 16, v3dFloatRatio(81920, 1));
    v3dStoreLe32(uniform + 20, v3dFloatRatio(-61440, 1));
    v3dStoreLe32(uniform + 24, 0x3f000000);
    v3dStoreLe32(uniform + 28, 0x3f000000);
    unsigned fs_uniform = 32;
    if (textured) {
        v3dStoreLe32(uniform + fs_uniform, (a->draw + V3D_SCENE_TEX) | 3); // RG/BA F16.
        v3dStoreLe32(uniform + fs_uniform + 4, a->draw + V3D_SCENE_SAMPLER);
        fs_uniform += 8;
    }
    v3dStoreLe32(uniform + fs_uniform, 0xffffffff); // TLBU consumes after WRTMUC P0/P1.
    uint8_t* record = draw + V3D_SCENE_RECORD;
    record[0] = 2;
    record[1] = 0x12; // Early Z off; real pixel centre W provided in rf0.
    record[2] = 4;
    record[3] = textured ? 6 : 4;
    record[4] = record[5] = 1;
    record[6] = record[7] = 2; // VS input 11 / output 10 components, shared blocks.
    v3dStoreLe32(record + 8, a->draw + V3D_SCENE_DEFAULT);
    v3dStoreLe32(record + 12, (a->draw + V3D_SCENE_FS) | 5);
    v3dStoreLe32(record + 16, a->draw + V3D_SCENE_UNIF + 32);
    v3dStoreLe32(record + 20, (a->draw + V3D_SCENE_VS) | 7);
    v3dStoreLe32(record + 24, a->draw + V3D_SCENE_UNIF + 16);
    v3dStoreLe32(record + 28, (a->draw + V3D_SCENE_CS) | 7);
    v3dStoreLe32(record + 32, a->draw + V3D_SCENE_UNIF);
    for (unsigned attr = 0; attr < 3; attr++) {
        uint8_t* p = record + 36 + attr * 16;
        v3dStoreLe32(p, a->draw + V3D_SCENE_VERTEX + attr * 16);
        p[4] = attr == 2 ? 11 : 8; // Float vec3 / vec4.
        p[5] = attr == 0 ? 0x44 : attr == 1 ? 0x40 : 0x33;
        v3dStoreLe32(p + 8, 44);
        v3dStoreLe32(p + 12, v3dSceneTriangles(scene) * 3 - 1);
        v3dStoreLe32(draw + V3D_SCENE_DEFAULT + attr * 16 + 12, 0x3f800000);
    }
    uint8_t* texture = draw + V3D_SCENE_TEX;
    v3dStoreLe32(texture, a->texture);
    bits(texture, 32, 26, 256); // Array stride in 64-byte units.
    bits(texture, 58, 14, 64);
    bits(texture, 72, 14, 64);
    bits(texture, 86, 14, 1);
    bits(texture, 100, 7, 4); // RGBA8.
    bits(texture, 107, 1, 1); // Extended required for the UIF/XOR fields (v3dx_state.c).
    bits(texture, 108, 3, 2);
    bits(texture, 111, 3, 3);
    bits(texture, 114, 3, 4);
    bits(texture, 117, 3, 5);
    bits(texture, 134, 1, 1); // Level0 strictly UIF, UB_PAD=0, XOR disabled.
    bits(texture, 135, 1, 1);
    uint8_t* sampler = draw + V3D_SCENE_SAMPLER;
    sampler[0] = 4 | (scene->linear ? 0 : 3); // No mip chain; max LOD=0.
    sampler[6] = scene->clamp ? 1 | (1 << 3) | (1 << 6) : 0;
    sceneVertices(draw + V3D_SCENE_VERTEX, scene);

    uint8_t* p = draw;
    p = emit(p, 119, 1, 0);
    p = emit(p, 120, 8, 4 | (UINT64_C(639) << 32) | (UINT64_C(479) << 48));
    p = emit(p, 19, 0, 0);
    p = emit(p, 92, 4, 0);
    p = emit(p, 6, 0, 0);
    p = emit(p, 107, 8, (UINT64_C(640) << 32) | (UINT64_C(480) << 48));
    unsigned depth = scene->kind == V3D_SCENE_BLEND ? 7 : scene->lequal ? 3 : 1;
    p = emit(p, 96, 3, 3 | (depth << 12) | (scene->kind == V3D_SCENE_BLEND ? 1u << 19 : 1u << 15));
    p = emit(p, 104, 4, 0x3f800000);
    p = emit(p, 105, 4, 0x3f800000);
    p = emit(p, 110, 8, (uint64_t)v3dFloatRatio(81920, 1) | ((uint64_t)v3dFloatRatio(-61440, 1) << 32));
    p = emit(p, 111, 8, UINT64_C(0x3f0000003f000000));
    p = emit(p, 109, 8, UINT64_C(0x3f80000000000000));
    p = emit(p, 108, 8, UINT64_C(320 * 256) | (UINT64_C(240 * 256) << 32));
    p = emit(p, 87, 4, 0);
    p = emit(p, 83, 1, scene->kind == V3D_SCENE_BLEND ? 1 : 0);
    // Src alpha / inverse src alpha, ADD, all channels. XML Blend Factor 6/7.
    p = emit(p, 84, 4, (1u << 24) | (7u << 20) | (6u << 16) | (7u << 8) | (6u << 4));
    p = emit(p, 97, 0, 0);
    p = emit(p, 99, 0, 0);
    p = emit(p, 88, 0, 0);
    p = emit(p, 74, 1, 0);
    p = emit(p, 91, 4, 0x3f80000f);
    p = emit(p, 71, 1, 0x44);
    p = emit(p, 64, 4, (a->draw + V3D_SCENE_RECORD) | 3);
    for (unsigned i = 0; i < v3dSceneTriangles(scene); i++) {
        p = emit(p, 36, 5, (UINT64_C(3) << 8) | 4);
        v3dStoreLe32(p, i * 3);
        p += 4;
    }
    p = emit(p, 4, 0, 0);
    lists->bcl_bytes = p - draw;
    p = tile;
    p = emit(p, 125, 0, 0);
    p = emit(p, 26, 0, 0);
    p = emit(p, 56, 1, 2);
    p = emit(p, 21, 1, 0);
    p = sceneStore(p, scene, a->target, 0);
    p = emit(p, 25, 1, 3); // Clear color AND Z between tiles; no Z store.
    p = emit(p, 27, 0, 0);
    p = emit(p, 18, 0, 0);
    lists->render.tile_bytes = p - tile;
    p = rcl;
    p = emit(p, 121, 8, (UINT64_C(640) << 8) | (UINT64_C(480) << 24) |
                         (UINT64_C(1) << 46) | (UINT64_C(1) << 47)); // Z24, late Z.
    p = emit(p, 121, 8, 3 | ((uint64_t)V3D_CLEAR_COLOR << 8));
    p = emit(p, 121, 8, 1 | (UINT64_C(2) << 6));
    p = emit(p, 121, 8, 2 | (UINT64_C(0x3f800000) << 16));
    p = emit(p, 126, 1, 5);
    p = emit(p, 123, 4, a->pool);
    // 10x8 64px tiles; 80 supertiles (below limit256), one tile per supertile.
    p = emit(p, 122, 8, (UINT64_C(10) << 16) | (UINT64_C(8) << 24) |
                         (UINT64_C(10) << 32) | (UINT64_C(8) << 44));
    for (unsigned i = 0; i < 2; i++) {
        p = emit(p, 124, 3, 0);
        p = emit(p, 26, 0, 0);
        p = sceneStore(p, scene, 0, 1);
        if (!i) {
            p = emit(p, 25, 1, 3);
        }
        p = emit(p, 27, 0, 0);
    }
    p = emit(p, 19, 0, 0);
    p = emit(p, 20, 8, (uint64_t)a->tile | ((uint64_t)(a->tile + lists->render.tile_bytes) << 32));
    for (unsigned y = 0; y < 8; y++) {
        for (unsigned x = 0; x < 10; x++) {
            p = emit(p, 23, 2, x | (y << 8));
        }
    }
    p = emit(p, 13, 0, 0);
    lists->render.rcl_bytes = p - rcl;
    return 0;
}

static int wrapTexel(int coordinate, unsigned clamp)
{
    if (clamp) {
        return coordinate < 0 ? 0 : coordinate > 63 ? 63 : coordinate;
    }
    return (unsigned)coordinate & 63;
}

static int floorDiv(int64_t value, int64_t divisor)
{
    return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}

static unsigned textureChannel(int64_t u, int64_t v, int64_t denominator, unsigned channel,
                                const struct V3dScene* scene)
{
    // u/v are normalized-coordinate numerators. Fixed 8-bit filter fractions, like a scalar sampler.
    int sx = floorDiv(u * 64 * 256, denominator) - (scene->linear ? 128 : 0);
    int sy = floorDiv(v * 64 * 256, denominator) - (scene->linear ? 128 : 0);
    int x = floorDiv(sx, 256), y = floorDiv(sy, 256);
    unsigned fx = scene->linear ? sx - x * 256 : 0;
    unsigned fy = scene->linear ? sy - y * 256 : 0;
    unsigned sum = 0;
    for (unsigned j = 0; j < 2; j++) {
        for (unsigned i = 0; i < 2; i++) {
            unsigned value = (v3dTexturePattern(wrapTexel(x + i, scene->clamp),
                                              wrapTexel(y + j, scene->clamp)) >> (8 * channel)) & 255;
            sum += value * (i ? fx : 256 - fx) * (j ? fy : 256 - fy);
        }
    }
    return (sum + 32768) / 65536;
}

int v3dSceneReference(const struct V3dScene* scene, unsigned x, unsigned y, uint8_t rgba[4])
{
    uint32_t seed = 12345;
    unsigned depth = 256;
    for (unsigned c = 0; c < 4; c++) {
        rgba[c] = (V3D_CLEAR_COLOR >> (8 * c)) & 255;
    }
    for (unsigned i = 0; i < v3dSceneTriangles(scene); i++) {
        struct SceneTriangle t = sceneTriangle(scene, i, &seed);
        int64_t b[3];
        b[1] = ((int)x * 2 + 1 - t.x * 2) * t.height;
        b[2] = ((int)y * 2 + 1 - t.y * 2) * t.width;
        b[0] = 2 * t.width * t.height - b[1] - b[2];
        if (b[0] >= 0 && b[1] >= 0 && b[2] >= 0 && (!b[0] || !b[1] || !b[2])) {
            return 0; // edge rule isn't a reference-test claim.
        }
        if (b[0] < 0 || b[1] < 0 || b[2] < 0 || t.depth > depth ||
            (t.depth == depth && !scene->lequal)) {
            continue;
        }
        depth = t.depth;
        for (unsigned j = 0; j < 3; j++) {
            b[j] *= t.perspective ? 4u >> j : 4u;
        }
        int64_t sum = b[0] + b[1] + b[2];
        for (unsigned c = 0; c < 4; c++) {
            int64_t color = 0;
            for (unsigned j = 0; j < 3; j++) {
                color += b[j] * vertexColor(t.color, j, c);
            }
            if (scene->kind == V3D_SCENE_TEXTURE || scene->kind == V3D_SCENE_BENCH) {
                int64_t u = scene->kind == V3D_SCENE_TEXTURE ? 8 * b[1] - sum : 4 * b[1];
                int64_t v = scene->kind == V3D_SCENE_TEXTURE ? 8 * b[2] - sum : 4 * b[2];
                unsigned tex = textureChannel(u, v, 4 * sum, c, scene);
                rgba[c] = (tex * color + 128 * sum) / (256 * sum);
            } else if (scene->kind == V3D_SCENE_BLEND) {
                // Constant source alpha .5; both RGB and A use SRC_ALPHA / ONE_MINUS_SRC_ALPHA.
                rgba[c] = (color * 255 + (int64_t)rgba[c] * 256 * sum + 256 * sum) / (512 * sum);
            } else {
                rgba[c] = (color * 255 + 128 * sum) / (256 * sum);
            }
        }
    }
    return 1;
}

void v3dSceneReadPixel(const struct V3dScene* scene, const uint8_t* p, uint8_t rgba[4])
{
    if (scene->format == V3D_SCENE_RGB565) {
        unsigned value = p[0] | (p[1] << 8);
        rgba[0] = (((value >> 11) & 31) * 255 + 15) / 31;
        rgba[1] = (((value >> 5) & 63) * 255 + 31) / 63;
        rgba[2] = ((value & 31) * 255 + 15) / 31;
        rgba[3] = 255;
    } else {
        for (unsigned c = 0; c < 4; c++) {
            unsigned index = scene->format == V3D_SCENE_ARGB ? (c + 1) % 4 :
                             scene->format == V3D_SCENE_BGRA && c != 1 && c != 3 ? 2 - c : c;
            rgba[c] = p[index];
        }
    }
}
#endif
