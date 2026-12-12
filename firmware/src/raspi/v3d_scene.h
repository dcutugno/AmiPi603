/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include "v3d_encode.h"

#define V3D_SCENE_WIDTH 640u
#define V3D_SCENE_HEIGHT 480u
#define V3D_SCENE_BYTES 73728u
#define V3D_SCENE_POOL_BYTES (2u * 1024u * 1024u)
#define V3D_SCENE_STATE_BYTES 20480u
#define V3D_SCENE_IMAGE_BYTES (640u * 512u * 4u)
#define V3D_TEXTURE_BYTES 16384u
#define V3D_SCENE_RECORD 0x2000u
#define V3D_SCENE_CS 0x3000u
#define V3D_SCENE_VS 0x3400u
#define V3D_SCENE_FS 0x3800u
#define V3D_SCENE_UNIF 0x3c00u
#define V3D_SCENE_TEX 0x3d00u
#define V3D_SCENE_SAMPLER 0x3d40u
#define V3D_SCENE_DEFAULT 0x3d80u
#define V3D_SCENE_VERTEX 0x4000u

enum V3dSceneKind { V3D_SCENE_DEPTH, V3D_SCENE_TEXTURE, V3D_SCENE_BLEND, V3D_SCENE_BENCH };
enum V3dSceneFormat { V3D_SCENE_RGBA, V3D_SCENE_BGRA, V3D_SCENE_RGB565, V3D_SCENE_ARGB };
struct V3dScene {
    unsigned kind, format, reverse, lequal, equal_depth, linear, clamp, perspective;
};
struct V3dSceneAddress { uint32_t draw, tile, pool, target, texture; };
// Integer-only construction of IEEE binary32; finite ratios used by this experiment only.
uint32_t v3dFloatRatio(int numerator, unsigned denominator);
unsigned v3dScenePixelsBytes(const struct V3dScene* scene);
unsigned v3dSceneTriangles(const struct V3dScene* scene);
unsigned v3dUif64Offset(unsigned x, unsigned y);
uint32_t v3dTexturePattern(unsigned x, unsigned y);
void v3dTexture64(uint8_t* output);
int v3dEncodeScene(uint8_t* draw, size_t draw_size, uint8_t* rcl, size_t rcl_size,
                   uint8_t* tile, size_t tile_size, const struct V3dSceneAddress* address,
                   const struct V3dScene* scene, struct V3dTriangleLists* lists);
// Independent pixel-centre barycentric/reference sampling, RGBA channels 0..255.
// Returns 0 for an ambiguous edge pixel; the caller must select another probe.
int v3dSceneReference(const struct V3dScene* scene, unsigned x, unsigned y, uint8_t rgba[4]);
void v3dSceneReadPixel(const struct V3dScene* scene, const uint8_t* pixel, uint8_t rgba[4]);
