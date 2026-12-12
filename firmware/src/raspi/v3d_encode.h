/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#pragma once

#include <stddef.h>
#include <stdint.h>

#define V3D_PAGE_BYTES 4096u
#define V3D_PT_BYTES (4u * 1024u * 1024u)
#define V3D_IMAGE_BYTES (64u * 64u * 4u)
#define V3D_CLEAR_COLOR UINT32_C(0xff563412) // Memory bytes R=12 G=34 B=56 A=ff.

struct V3dClearLists {
    size_t rcl_bytes;
    size_t tile_bytes;
};

// Used for native 32-bit MMIO loads/stores, never C bitfields.
static inline uint32_t v3dLe32(uint32_t value)
{
#if defined(V3D_TEST_BIG_ENDIAN) || __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap32(value);
#else
    return value;
#endif
}

void v3dStoreLe32(uint8_t* bytes, uint32_t value);
uint32_t v3dLoadLe32(const uint8_t* bytes);
// Failure leaves the entry unchanged. Physical/AXI address, NOT a firmware bus alias.
int v3dEncodePte(uint8_t* entry, uint64_t axi_address, int writable);
// The only supported image is 64x64 RGBA8, raster stride 256. No BCL or shaders.
int v3dEncodeClear(uint8_t* rcl, size_t rcl_capacity, uint8_t* tile, size_t tile_capacity,
                   uint32_t tile_va, uint32_t target_va, uint32_t color, struct V3dClearLists* sizes);

// Stage 2: four runtime-allocated pages, offsets shared with the host oracle.
#define V3D_DRAW_BYTES 16384u
#define V3D_POOL_BYTES 65536u
#define V3D_TRIANGLE_COLOR UINT32_C(0xff0000ff)
#define V3D_RECORD_OFFSET 0x1000u
#define V3D_CS_OFFSET 0x2000u
#define V3D_VS_OFFSET 0x2100u
#define V3D_FS_OFFSET 0x2200u
#define V3D_VERTEX_OFFSET 0x3000u
#define V3D_CS_UNIFORM_OFFSET 0x3100u
#define V3D_VS_UNIFORM_OFFSET 0x3120u
#define V3D_FS_UNIFORM_OFFSET 0x3140u
#define V3D_DEFAULT_OFFSET 0x3180u

struct V3dTriangleLists {
    size_t bcl_bytes;
    struct V3dClearLists render;
};

int v3dEncodeTriangle(uint8_t* draw, size_t draw_capacity, uint8_t* rcl, size_t rcl_capacity,
                      uint8_t* tile, size_t tile_capacity, uint32_t draw_va, uint32_t tile_va,
                      uint32_t pool_va, uint32_t target_va, struct V3dTriangleLists* sizes);
// +1: safely inside; -1: safely outside; 0: two-pixel boundary band.
int v3dTriangleRegion(unsigned x, unsigned y);
