/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

    Stage 2 binning/shader record flow also follows Mesa v3dx_draw.c and
    the MIT Random06457 gl_rainbow_triangle.cpp (revision recorded in V3D.md).
    Copyright (c) 2022 Random06457

    The clear-list ordering and GFXH-1742 workaround are adapted from Mesa
    src/gallium/drivers/v3d/v3dx_rcl.c and
    src/broadcom/vulkan/v3dvx_meta_common.c, revision
    5719eb72fdfa70add61954c51e066b7d3642c729. Field layout: cle/v3d_packet.xml, v42.

    Copyright © 2014-2017 Broadcom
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
#include "v3d_encode.h"
#include "v3d_shaders.h"

void v3dStoreLe32(uint8_t* bytes, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) {
        bytes[i] = (uint8_t)(value >> (8 * i));
    }
}

uint32_t v3dLoadLe32(const uint8_t* bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

int v3dEncodePte(uint8_t* entry, uint64_t axi_address, int writable)
{
    if (!entry || (axi_address & 4095) || axi_address >= (UINT64_C(1) << 36)) {
        return -1;
    }
    v3dStoreLe32(entry, (uint32_t)(axi_address >> 12) | (1u << 28) |
                (writable ? (1u << 29) : 0));
    return 0;
}

static uint8_t* packet(uint8_t* out, uint8_t opcode, unsigned payload_bytes, uint64_t value)
{
    *out++ = opcode;
    for (unsigned i = 0; i < payload_bytes; i++) {
        *out++ = (uint8_t)(value >> (i * 8));
    }
    return out;
}

static uint8_t* storeTile(uint8_t* out, int none, uint32_t target_va)
{
    // XML payload: buffer[3:0], rgba8 format[17:12], raster byte stride[47:28].
    const uint64_t value = none ? 8 : ((UINT64_C(27) << 12) | (UINT64_C(256) << 28));
    out = packet(out, 29, 8, value);
    v3dStoreLe32(out, none ? 0 : target_va);
    return out + 4;
}

static int encodeRender(uint8_t* rcl, size_t rcl_capacity, uint8_t* tile, size_t tile_capacity,
                        uint32_t tile_va, uint32_t target_va, uint32_t color, struct V3dClearLists* sizes,
                        uint32_t pool_va)
{
    // fixed-size lists; reject first, so insufficient capacity never emits a partial list.
    if (!rcl || !tile || !sizes || rcl_capacity < (pool_va ? 106u : 101u) || tile_capacity < (pool_va ? 23u : 19u) ||
        (tile_va & 63) || (target_va & 63) || tile_va > UINT32_MAX - 19 ||
        target_va > UINT32_MAX - V3D_IMAGE_BYTES) {
        return -1;
    }
    uint8_t* p = tile;
    p = packet(p, 125, 0, 0); // TILE_COORDINATES_IMPLICIT.
    p = packet(p, 26, 0, 0);  // END_OF_LOADS.
    if (pool_va) {
        p = packet(p, 56, 1, 2); // PRIM_LIST_FORMAT: triangles, not strip/fan.
        p = packet(p, 21, 1, 0); // BRANCH_TO_IMPLICIT_TILE_LIST, set 0.
    }
    // step 3 deliberately omits the branch: no binning, no primitives.
    p = storeTile(p, 0, target_va);
    p = packet(p, 25, 1, 3);  // CLEAR_TILE_BUFFERS, as in Mesa's end-of-tile sequence.
    p = packet(p, 27, 0, 0);
    p = packet(p, 18, 0, 0);
    sizes->tile_bytes = (size_t)(p - tile);

    p = rcl;
    p = packet(p, 121, 8, (UINT64_C(64) << 8) | (UINT64_C(64) << 24) | (UINT64_C(1) << 46));
    p = packet(p, 121, 8, 3 | ((uint64_t)color << 8));
    p = packet(p, 121, 8, 1 | (UINT64_C(2) << 6)); // RT0: internal type 8, 32 bpp, no clamp.
    p = packet(p, 121, 8, 2 | (UINT64_C(0x3f800000) << 16)); // ZS config LAST; float bits, no FP.
    p = packet(p, 126, 1, pool_va ? 5 : 4); // 128 B initial bin block (Mesa); clear-only preserves 64 B.
    if (pool_va) {
        p = packet(p, 123, 4, pool_va); // Tile list set 0, address aligned to 64 B.
    }
    // One 64x64 tile, one supertile, one tile list, no multicore/double buffer/MSAA.
    p = packet(p, 122, 8, (UINT64_C(1) << 16) | (UINT64_C(1) << 24) |
                          (UINT64_C(1) << 32) | (UINT64_C(1) << 44));
    // GFXH-1742: two dummy stores after configuring the internal tile buffer.
    for (unsigned i = 0; i < 2; i++) {
        p = packet(p, 124, 3, 0);
        p = packet(p, 26, 0, 0);
        p = storeTile(p, 1, 0);
        if (i == 0) {
            p = packet(p, 25, 1, 3);
        }
        p = packet(p, 27, 0, 0);
    }
    p = packet(p, 19, 0, 0);
    p = packet(p, 20, 8, (uint64_t)tile_va | ((uint64_t)(tile_va + sizes->tile_bytes) << 32));
    p = packet(p, 23, 2, 0);
    p = packet(p, 13, 0, 0);
    sizes->rcl_bytes = (size_t)(p - rcl);
    return 0;
}

int v3dEncodeClear(uint8_t* rcl, size_t rcl_capacity, uint8_t* tile, size_t tile_capacity,
                   uint32_t tile_va, uint32_t target_va, uint32_t color, struct V3dClearLists* sizes)
{
    return encodeRender(rcl, rcl_capacity, tile, tile_capacity, tile_va, target_va, color, sizes, 0);
}

static void storeProgram(uint8_t* destination, const uint64_t* words, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        v3dStoreLe32(destination + i * 8, (uint32_t)words[i]);
        v3dStoreLe32(destination + i * 8 + 4, (uint32_t)(words[i] >> 32));
    }
}

int v3dEncodeTriangle(uint8_t* draw, size_t draw_capacity, uint8_t* rcl, size_t rcl_capacity,
                      uint8_t* tile, size_t tile_capacity, uint32_t draw_va, uint32_t tile_va,
                      uint32_t pool_va, uint32_t target_va, struct V3dTriangleLists* sizes)
{
    if (!draw || !rcl || !tile || !sizes || draw_capacity < V3D_DRAW_BYTES ||
        rcl_capacity < 106 || tile_capacity < 23 || !pool_va ||
        (draw_va & 4095) || (pool_va & 4095) || (tile_va & 63) || (target_va & 63) ||
        draw_va > UINT32_MAX - V3D_DRAW_BYTES || pool_va > UINT32_MAX - V3D_POOL_BYTES ||
        tile_va > UINT32_MAX - 23 || target_va > UINT32_MAX - V3D_IMAGE_BYTES) {
        return -1;
    }
    for (unsigned i = 0; i < V3D_DRAW_BYTES; i++) {
        draw[i] = 0; // CLE/code read-ahead and unused default attributes remain in our allocation.
    }
    storeProgram(draw + V3D_CS_OFFSET, v3d_cs_words, sizeof(v3d_cs_words) / 8);
    storeProgram(draw + V3D_VS_OFFSET, v3d_vs_words, sizeof(v3d_vs_words) / 8);
    storeProgram(draw + V3D_FS_OFFSET, v3d_fs_words, sizeof(v3d_fs_words) / 8);
    // Clip-space vec4: (-.75,+.75,0,1), (+.75,+.75,0,1), (-.75,-.75,0,1).
    // Integer IEEE bits only: no ARM floating point even when the host compiler vectorizes other C code.
    for (unsigned i = 0; i < 3; i++) {
        uint8_t* vertex = draw + V3D_VERTEX_OFFSET + 16 * i;
        v3dStoreLe32(vertex, i == 1 ? 0x3f400000 : 0xbf400000);
        v3dStoreLe32(vertex + 4, i == 2 ? 0xbf400000 : 0x3f400000);
        v3dStoreLe32(vertex + 12, 0x3f800000);
    }
    v3dStoreLe32(draw + V3D_CS_UNIFORM_OFFSET, 0x46000000); // +8192 = width/2 * 256.
    v3dStoreLe32(draw + V3D_CS_UNIFORM_OFFSET + 4, 0xc6000000); // -8192.
    v3dStoreLe32(draw + V3D_VS_UNIFORM_OFFSET, 0x46000000);
    v3dStoreLe32(draw + V3D_VS_UNIFORM_OFFSET + 4, 0xc6000000);
    v3dStoreLe32(draw + V3D_VS_UNIFORM_OFFSET + 8, 0x3f000000); // Z scale .5.
    v3dStoreLe32(draw + V3D_VS_UNIFORM_OFFSET + 12, 0x3f000000); // Z offset .5.
    v3dStoreLe32(draw + V3D_FS_UNIFORM_OFFSET, 0x3f800000); // R=A=1; next uniform G=B=0.
    v3dStoreLe32(draw + V3D_FS_UNIFORM_OFFSET + 8, 0xffffffff); // Consumed implicitly by TLBU.
    v3dStoreLe32(draw + V3D_DEFAULT_OFFSET + 12, 0x3f800000);

    uint8_t* record = draw + V3D_RECORD_OFFSET; // 32-byte aligned; record 36 bytes, attribute 16.
    record[0] = 2; // Enable clipping.
    record[1] = 2; // Turn off early-Z.
    record[2] = 4; // Disable implicit point/line varyings. Scoreboard enabled, zero FS varyings.
    record[4] = record[5] = record[6] = record[7] = 1; // One 8-component VPM segment, shared in/out.
    v3dStoreLe32(record + 8, draw_va + V3D_DEFAULT_OFFSET);
    v3dStoreLe32(record + 12, (draw_va + V3D_FS_OFFSET) | 5); // 4-way, NaNs, NOT final section.
    v3dStoreLe32(record + 16, draw_va + V3D_FS_UNIFORM_OFFSET);
    v3dStoreLe32(record + 20, (draw_va + V3D_VS_OFFSET) | 7); // 4-way, NaNs, starts final section.
    v3dStoreLe32(record + 24, draw_va + V3D_VS_UNIFORM_OFFSET);
    v3dStoreLe32(record + 28, (draw_va + V3D_CS_OFFSET) | 7);
    v3dStoreLe32(record + 32, draw_va + V3D_CS_UNIFORM_OFFSET);
    v3dStoreLe32(record + 36, draw_va + V3D_VERTEX_OFFSET);
    record[40] = 8; // Float type 2, vec size 0 means four components.
    record[41] = 0x44; // Four values read by CS and VS.
    v3dStoreLe32(record + 44, 16); // Stride.
    v3dStoreLe32(record + 48, 2); // Inclusive last valid vertex index.

    uint8_t* p = draw;
    p = packet(p, 119, 1, 0); // One layer, BEFORE binning mode.
    p = packet(p, 120, 8, 4 | (UINT64_C(63) << 32) | (UINT64_C(63) << 48));
    p = packet(p, 19, 0, 0);
    p = packet(p, 92, 4, 0); // Disable occlusion query stores.
    p = packet(p, 6, 0, 0);
    p = packet(p, 107, 8, (UINT64_C(64) << 32) | (UINT64_C(64) << 48));
    p = packet(p, 96, 3, 0x7003); // Both faces, depth ALWAYS, no depth writes, blend or MSAA.
    p = packet(p, 104, 4, 0x3f800000);
    p = packet(p, 105, 4, 0x3f800000);
    p = packet(p, 110, 8, UINT64_C(0xc600000046000000));
    p = packet(p, 111, 8, UINT64_C(0x3f0000003f000000));
    p = packet(p, 109, 8, UINT64_C(0x3f80000000000000));
    p = packet(p, 108, 8, UINT64_C(0x0000200000002000)); // Offset (32,32) in .8 fixed point.
    p = packet(p, 87, 4, 0); // No channels masked.
    p = packet(p, 83, 1, 0); // Blend enables disabled explicitly.
    p = packet(p, 97, 0, 0);
    p = packet(p, 99, 0, 0);
    p = packet(p, 88, 0, 0);
    p = packet(p, 74, 1, 0); // No transform feedback.
    p = packet(p, 91, 4, 0x3f80000f); // Coverage 1.0 in f187, mask 0xf.
    p = packet(p, 71, 1, 0x44); // Four 16-vertex batches, bin and render.
    p = packet(p, 64, 4, (draw_va + V3D_RECORD_OFFSET) | 1);
    p = packet(p, 36, 5, (UINT64_C(3) << 8) | 4); // Triangle list, three vertices.
    v3dStoreLe32(p, 0); // First vertex: 32 bits; this packet has NINE payload bytes.
    p += 4;
    p = packet(p, 4, 0, 0);
    sizes->bcl_bytes = (size_t)(p - draw);
    return encodeRender(rcl, rcl_capacity, tile, tile_capacity, tile_va, target_va,
                        V3D_CLEAR_COLOR, &sizes->render, pool_va);
}

int v3dTriangleRegion(unsigned x, unsigned y)
{
    // ignore the edge fill convention, but require the right colour well inside/outside.
    if (x >= 10 && y >= 10 && x + y <= 60) {
        return 1;
    }
    if (x <= 5 || y <= 5 || x + y >= 67) {
        return -1;
    }
    return 0;
}
#endif
