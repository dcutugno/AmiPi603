/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/.
 * Private GPU-owned arena, never guest VRAM. */
#pragma once
#include "v3d_scene.h"
#include "rtg3d_combine.h"
#if PI5_V3D
#define G_COMPOSITE (36u * 1024u * 1024u)
#define V3D_GUEST_BYTES (G_COMPOSITE + 8u * 1024u * 1024u)
#else
#define V3D_GUEST_BYTES (36u * 1024u * 1024u)
#endif
#define V3D_GUEST_VA 0x1000000u
#define G_COLOR 0u
#define G_DEPTH 0x800000u
#define G_TEXTURE 0x1000000u
#define G_STENCIL 0x2000000u
#define G_STENCIL_IO 0x2200000u
#define G_JOB 0x1800000u
#define G_POOL 0x1c00000u
#define G_TSDA 0x1e00000u
#define G_BCL G_JOB
#define G_RCL (G_JOB + 0x10000u)
#define G_TILE (G_JOB + 0x12000u)
#define G_CODE (G_JOB + 0x13000u)
#define G_RECORD (G_JOB + 0x18000u)
#define G_VERTEX (G_JOB + 0x80000u)
#define G_UNIFORM (G_CODE + 16384u)
#define G_CODE_BYTES 16512u
#define G_GEO_CS (G_CODE + 12288u)
#define G_GEO_VS (G_CODE + 13312u)
#define G_FOG_CODE (G_JOB + 0x40000u)
#define G_FOG_UNIFORM (G_JOB + 0x50000u)
#define G_FOG_CODE_BYTES (10u * 2048u)
#define G_MT_VERTEX (G_JOB + 0x100000u)
#define G_MT_VS (G_JOB + 0x130000u)
#define G_MT_UNIFORM (G_JOB + 0x140000u)
#define G_MT_CODE (G_JOB + 0x180000u)
#define G_MT_CODE_BYTES (2u * 1024u * 1024u)
#define G_FACTOR_VERTEX (G_MT_CODE + G_MT_CODE_BYTES)
#define G_MAX_DRAWS 512u
#define G_MAX_VERTICES 3072u
struct V3dJobTexture { unsigned offset, width, height, max_level; };
struct V3dJob {
    unsigned width, height, pitch, color_format, clear, color, depth, direct_address;
    unsigned color_only, raster_source;
#if PI5_V3D && PI5_TILE_IO
    // Bits for the existing 2x2 groups of 64x64 tiles. Zero means no coverage supplied.
    unsigned coverage[9], depth_used, groups_sent, groups_total, z_skipped;
#endif
    unsigned bcl_bytes, rcl_bytes, tile_bytes, draws, vertices, pressure;
    unsigned programs_ready, code_dirty, fog_used, fog[5];
    unsigned stencil[8], stencil_used;
    unsigned factor_used, mt_used, mt_code_bytes, combine[RTG3D_COMBINE_WORDS];
    struct V3dJobTexture texture1;
};
void v3dJobStart(uint8_t* arena, struct V3dJob* job);
void v3dJobDraw(uint8_t* arena, struct V3dJob* job, const uint32_t* state,
                struct V3dJobTexture texture, unsigned first_vertex, unsigned count);
void v3dJobFinish(uint8_t* arena, struct V3dJob* job);
struct V3dMip { unsigned offset, width, height, tiling; };
unsigned v3dMipLayout(unsigned width, unsigned height, struct V3dMip* levels);
unsigned v3dMipOffset(const struct V3dMip* level, unsigned x, unsigned y);
unsigned v3dUifOffset(unsigned height, unsigned x, unsigned y);
// Worker mailbox. All pointers reference retained heap owned by firmware.
struct V3dGuestIo {
#if PI5_QPU_GEO
    /* Only valid during a synchronous Pi 5 triangle service call. */
    void (*import_color)(int);
#endif
    unsigned request, abandoned, claim, op, result;
    uint8_t* arena;
    uint8_t* cpu;
    unsigned cpu_bytes, image_bytes, bcl_bytes, rcl_bytes, texture_dirty, draws, vertices;
    unsigned color_pitch, color_bpp, color_x, color_y, color_w, color_h;
    unsigned code_dirty, texture_start, texture_bytes, fog_used, factor_used, mt_used, mt_code_bytes;
    const uint32_t* clears;
    uint8_t* const* direct_pages;
    unsigned direct_count, direct_offset;
    unsigned stencil_io[9];
    unsigned clear_count, depth_init, depth_value, width, height;
    uint64_t bin_ticks, render_ticks, frequency;
};
extern struct V3dGuestIo v3d_guest_io;
void v3dGuestService(void);

void v3dFillPixels(uint8_t* p, unsigned pixels, unsigned color, unsigned bpp);
// The cache callback touches only private depth memory, never guest pages: 0 invalidate, 1 clean.
void v3dClearDepth(struct V3dGuestIo* io, void (*cache)(uintptr_t, unsigned, int));

void v3dStencilIo(struct V3dGuestIo* io, void (*cache)(uintptr_t, unsigned, int));
