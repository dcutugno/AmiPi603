/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once

#include <stdint.h>

/* Wire values, not native structs: every word and float is big-endian.
 * See docs/ARCHITECTURE.md. Register offsets are from 0x00f70000. */
#define RTG3D_VERSION 3u
#define RTG3D_REG_ADDRESS 0x144u
#define RTG3D_REG_SUBMIT  0x148u
#define RTG3D_REG_STATUS  0x14cu
#define RTG3D_REG_QUERY   0x150u
#define RTG3D_VIDEO_BYTES (16u * 1024u * 1024u)
#define RTG3D_MAX_WIDTH 1920u
#define RTG3D_MAX_HEIGHT 1080u
#define RTG3D_MAX_TEXTURE 2048u
#define RTG3D_HANDLES 256u
#define RTG3D_LEVELS 12u
#define RTG3D_TEXTURE_BYTES (8u * 1024u * 1024u)
#define RTG3D_MAX_COMMAND_BYTES 65536u
#define RTG3D_MAX_VERTICES 4096u
#define RTG3D_MAX_INDICES 4096u
#define RTG3D_WORK_LIMIT (32u * 1024u * 1024u)
#define RTG3D_VERTEX_WORDS 8u
#define RTG3D_DUAL_VERTEX_WORDS 11u
#define RTG3D_COMBINE_WORDS 26u
#define RTG3D_STATUS_REASON(s) ((uint32_t)(s) & 255u)
#define RTG3D_STATUS_INDEX(s) ((uint32_t)(s) >> 8)

enum Rtg3dQuery {
    RTG3D_QUERY_VERSION, RTG3D_QUERY_WIDTH, RTG3D_QUERY_HEIGHT, RTG3D_QUERY_HANDLES,
    RTG3D_QUERY_TEXTURE_SIZE, RTG3D_QUERY_TEXTURE_BYTES, RTG3D_QUERY_LEVELS,
    RTG3D_QUERY_COMMAND_BYTES, RTG3D_QUERY_VERTICES, RTG3D_QUERY_INDICES,
    RTG3D_QUERY_WORK_LIMIT, RTG3D_QUERY_VIDEO_BYTES, RTG3D_QUERY_CAPS
};

enum Rtg3dError {
    RTG3D_OK, RTG3D_BAD_LENGTH, RTG3D_BAD_COMMAND, RTG3D_BAD_VALUE,
    RTG3D_UNMAPPED, RTG3D_BAD_HANDLE, RTG3D_NO_MEMORY, RTG3D_NO_TARGET,
    RTG3D_WORK_EXCEEDED, RTG3D_UNSUPPORTED, RTG3D_GPU_ERROR, RTG3D_BUSY
};

/* Each command: opcode, total word count (including these two), payload below. */
enum Rtg3dCommand {
    RTG3D_SET_TARGET = 1, /* offset, width, height, pitch, target format */
    RTG3D_CLEAR,         /* flags, x, y, width, height, ARGB, float depth */
    RTG3D_TEXTURE_CREATE,/* handle, level, width, height, format, EA, pitch */
    RTG3D_TEXTURE_UPDATE,/* handle, level, x, y, width, height, format, EA, pitch */
    RTG3D_TEXTURE_RELEASE,/* handle (all levels) */
    RTG3D_SET_STATE,     /* RTG3D_STATE_WORDS words */
    RTG3D_DRAW,          /* primitive, vertex count, vertex EA, index count, index EA */
    RTG3D_FLUSH = 8,     /* no payload: make all earlier draws visible and preserve depth */
    RTG3D_SET_FOG = 9,   /* mode 1/2/3/4, float linear scale, float bias, float density, RGB */
    RTG3D_SET_COMBINE = 10, /* unit1 handle/filter/wrapU/wrapV, two 11-word combiners */
    RTG3D_DRAW_DUAL = 11, /* DRAW payload, vertex appends float u1,v1,q1 (44 bytes) */
    RTG3D_SET_STENCIL = 12, /* enable,func,ref,testmask,writemask,sfail,zfail,zpass */
    RTG3D_STENCIL_IO = 13 /* op,x,y,w,h,bits,EA/value,maskEA,writemask */
};

#define RTG3D_CAP_GPU 1u
#define RTG3D_CAP_FLUSH 2u
#define RTG3D_CAP_CARD_RGB565_BE 4u
#define RTG3D_CAP_ALPHA 8u
#define RTG3D_CAP_ENV 16u
#define RTG3D_CAP_MIP 32u
#define RTG3D_CAP_FOG 64u
#define RTG3D_CAP_MULTITEXTURE 128u
#define RTG3D_CAP_STENCIL 256u
#define RTG3D_CAP_FOG_FACTOR 512u // Mode 4: vertex word 7 is an affine float factor, not specular.
enum Rtg3dTargetFormat { RTG3D_RGB565_LE, RTG3D_BGRA8, RTG3D_TARGET_RGB565_BE };
enum Rtg3dTextureFormat {
    RTG3D_ARGB8, RTG3D_RGBA8, RTG3D_RGB565_BE, RTG3D_TEX_RGB565_LE,
    RTG3D_ARGB1555_BE, RTG3D_ARGB4444_BE, RTG3D_L8, RTG3D_A8, RTG3D_LA8
};
enum Rtg3dPrimitive { RTG3D_TRIANGLES, RTG3D_STRIP, RTG3D_FAN, RTG3D_LINES, RTG3D_POINTS };
enum Rtg3dCompare {
    RTG3D_NEVER, RTG3D_LESS, RTG3D_EQUAL, RTG3D_LEQUAL,
    RTG3D_GREATER, RTG3D_NOTEQUAL, RTG3D_GEQUAL, RTG3D_ALWAYS
};
enum Rtg3dBlendFactor {
    RTG3D_ZERO, RTG3D_ONE, RTG3D_SRC_COLOR, RTG3D_INV_SRC_COLOR,
    RTG3D_DST_COLOR, RTG3D_INV_DST_COLOR, RTG3D_SRC_ALPHA, RTG3D_INV_SRC_ALPHA,
    RTG3D_DST_ALPHA, RTG3D_INV_DST_ALPHA, RTG3D_SRC_ALPHA_SATURATE
};
enum Rtg3dEnvironment { RTG3D_REPLACE, RTG3D_MODULATE, RTG3D_DECAL, RTG3D_BLEND };
enum Rtg3dFilter { RTG3D_NEAREST, RTG3D_BILINEAR };
// Legacy 0/1 select both filters. Extended: bit4, mag-linear bit0, min-linear bit1, mip 0/1/2 in bits2..3.
static inline unsigned rtg3dFilterValid(unsigned f) { return f < 2 || (f >= 16 && f <= 27); }
static inline unsigned rtg3dMinLinear(unsigned f) { return f < 2 ? f : (f >> 1) & 1; }
static inline unsigned rtg3dMagLinear(unsigned f) { return f & 1; }
static inline unsigned rtg3dMipFilter(unsigned f) { return f < 2 ? 0 : (f >> 2) & 3; }
enum Rtg3dWrap { RTG3D_CLAMP, RTG3D_REPEAT };
enum Rtg3dFlags {
    RTG3D_GOURAUD = 1, RTG3D_TEXTURE = 2, RTG3D_PERSPECTIVE = 4,
    RTG3D_DEPTH_TEST = 8, RTG3D_DEPTH_WRITE = 16, RTG3D_ALPHA_TEST = 32,
    RTG3D_BLEND_ENABLE = 64, RTG3D_FOG = 128,
    RTG3D_COMBINE = 256, RTG3D_TEXTURE1 = 512
};
enum Rtg3dClearFlags { RTG3D_CLEAR_COLOR = 1, RTG3D_CLEAR_DEPTH = 2 };
enum Rtg3dColorMask { RTG3D_MASK_R = 1, RTG3D_MASK_G = 2, RTG3D_MASK_B = 4, RTG3D_MASK_A = 8 };
enum Rtg3dStateWord {
    RTG3D_S_FLAGS, RTG3D_S_TEXTURE, RTG3D_S_ENV, RTG3D_S_ENV_COLOR,
    RTG3D_S_FILTER, RTG3D_S_WRAP_U, RTG3D_S_WRAP_V,
    RTG3D_S_DEPTH_FUNC, RTG3D_S_ALPHA_FUNC, RTG3D_S_ALPHA_REF,
    RTG3D_S_SRC_FACTOR, RTG3D_S_DST_FACTOR, RTG3D_S_COLOR_MASK,
    RTG3D_S_SCISSOR_X, RTG3D_S_SCISSOR_Y, RTG3D_S_SCISSOR_W, RTG3D_S_SCISSOR_H,
    RTG3D_STATE_WORDS
};

static inline unsigned rtg3dFogValid(const uint32_t* f)
{
    return f[0] >= 1 && f[0] <= 4 && (f[1] & 0x7fffffffu) <= 0x49742400u &&
           (f[2] & 0x7fffffffu) <= 0x49742400u && f[3] <= 0x49742400u;
}
