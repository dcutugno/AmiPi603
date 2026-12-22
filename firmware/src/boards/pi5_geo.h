/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include "../../include/pi5_geo.h"

/* Synchronous PPC port. Preflight every page, including write permission,
 * before changing the first output. Never follow pointers from host space. */
struct GeoSpan {
    uint8_t *page[1 + GEO_LIMIT * 16 / 4096];
    uint32_t start;
};
typedef void *(*GeoMap)(uint32_t, int);

static int geoSpan(struct GeoSpan *s, GeoMap map, uint32_t ea, unsigned bytes, int write)
{
    if (!ea || (ea & 3) || ea > UINT32_MAX - (bytes - 1)) return GEO_INVALID;
    s->start = ea & 4095;
    for (unsigned i = 0; i * 4096 < s->start + bytes; i++) {
        s->page[i] = map((ea & ~4095u) + i * 4096, write);
        if (!s->page[i]) return GEO_MISSING;
    }
    return GEO_OK;
}

static uint8_t *geoWord(struct GeoSpan *s, unsigned index)
{
    unsigned offset = s->start + index * 4;
    return s->page[offset >> 12] + (offset & 4095);
}

static uint32_t geoLoad(struct GeoSpan *s, unsigned index)
{
    const uint8_t *p = geoWord(s, index);
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

static float geoFloat(struct GeoSpan *s, unsigned index)
{
    uint32_t word = geoLoad(s, index);
    float v;
    __builtin_memcpy(&v, &word, 4);
    return v;
}

static void geoStore(struct GeoSpan *s, unsigned index, float v)
{
    uint32_t word;
    __builtin_memcpy(&word, &v, 4);
    uint8_t *p = geoWord(s, index);
    p[0] = word >> 24;
    p[1] = word >> 16;
    p[2] = word >> 8;
    p[3] = word;
}

static __attribute__((noinline)) unsigned geoRun(uint32_t addr, GeoMap map)
{
    struct GeoPacket p;
    struct GeoSpan data, xyz, eye, normal, rgba;
    int rc = geoSpan(&data, map, addr, sizeof p, 0);
    if (rc != GEO_OK) return rc;
    for (unsigned i = 0; i < sizeof p / 4; i++) {
        uint32_t word = geoLoad(&data, i);
        __builtin_memcpy((uint8_t *)&p + i * 4, &word, 4);
    }
    if (p.version != GEO_ID || !p.count || p.count > GEO_LIMIT || p.lights > 4)
        return GEO_INVALID;
    struct GeoSpan *spans[] = {&xyz, &eye, &normal, &rgba};
    uint32_t base[] = {p.xyz, p.eye, p.normal, p.rgba};
    for (unsigned i = 0; i < (p.lights ? 4u : 2u); i++) {
        unsigned n = p.count * (i == 3 ? 16 : 12);
        rc = geoSpan(spans[i], map, base[i], n, i & 1);
        if (rc != GEO_OK) return rc;
        for (unsigned j = 0; j < i; j++)
            if ((uint64_t)base[i] < (uint64_t)base[j] + p.count * 12 &&
                (uint64_t)base[j] < (uint64_t)base[i] + n) return GEO_INVALID;
    }
    for (unsigned i = 0; i < p.count; i++) {
        float x = geoFloat(&xyz, 3*i), y = geoFloat(&xyz, 3*i+1), z = geoFloat(&xyz, 3*i+2);
        for (unsigned k = 0; k < 3; k++) {
            const float *m = p.affine[k];
            geoStore(&eye, 3*i+k, x*m[0] + y*m[1] + z*m[2] + m[3]);
        }
        if (!p.lights) continue;
        x = geoFloat(&normal, 3*i);
        y = geoFloat(&normal, 3*i+1);
        z = geoFloat(&normal, 3*i+2);
        float c[] = {p.ambient[0], p.ambient[1], p.ambient[2]};
        for (unsigned j = 0; j < p.lights; j++) {
            const float *l = p.light[j].direction;
            float dot = x*l[0] + y*l[1] + z*l[2];
            if (dot > 0)
                for (unsigned k = 0; k < 3; k++) c[k] += dot * p.light[j].rgb[k];
        }
        for (unsigned k = 0; k < 3; k++)
            geoStore(&rgba, 4*i+k, c[k] > 1 ? 1 : c[k] < 0 ? 0 : c[k]);
        geoStore(&rgba, 4*i+3, 1);
    }
    return GEO_OK;
}
