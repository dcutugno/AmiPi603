/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>
#define GEO_ID 0x47454f31u /* GEO1, big-endian words */
#define GEO_DRAW_ID 0x47454f32u /* GEO2, private RTG3D_DRAW primitive */
#define GEO_DRAW_QUERY 0x714eu
#define GEO_OVERLAP_QUERY 0x714fu /* completed concurrent colour imports */
#define GEO_OVERLAP_CAP 0x714du
#define GEO_CAP 0x1d4u
#define GEO_EXEC 0x1d8u
#define GEO_LIMIT 4096u
/* Guest effective addresses. Non-overlapping packed float arrays.
 * Matrix rows are object to eye, directions already in object space
 * (transpose of the normal matrix applied to each eye-space direction).
 * RGB contains material * light diffuse. Ambient includes emission. */
struct GeoPacket {
    uint32_t version, count, lights, xyz, normal, eye, rgba;
    float affine[3][4], ambient[3];
    struct { float direction[3], rgb[3]; } light[4];
};
enum { GEO_NONE, GEO_OK, GEO_INVALID, GEO_MISSING };
