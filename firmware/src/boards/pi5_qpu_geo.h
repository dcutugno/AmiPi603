/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include "../../include/pi5_geo.h"

/* Opaque triangles with affine coordinates in the clip cube. Only the QPU
 * produces raster positions and colours. Integer bounds here protect the
 * tile pool and limit the guest memory transferred at a visibility fence. */
static int geoFixed(unsigned bits)
{
    unsigned exp = (bits >> 23) & 255;
    if (exp < 107) return 0;
    int x = (int)(((bits & 0x7fffff) | 0x800000) >> (130 - exp));
    return (bits >> 31) ? -x : x;
}

static unsigned geoBounds(const int *m, const uint8_t *xyz, struct GpuBox *b)
{
    unsigned w = target.width, h = target.height;
    *b = (struct GpuBox){w,h,0,0};
    for (unsigned i = 0; i < 3; i++, xyz += 12) {
        int p[3], v[3];
        for (unsigned k = 0; k < 3; k++) v[k] = geoFixed(word(xyz+4*k));
        for (unsigned k = 0; k < 3; k++) {
            const int *row = m + 4*k;
            int64_t sum = (int64_t)row[3] * 1048576;
            for (unsigned t = 0; t < 3; t++) sum += (int64_t)v[t] * row[t];
            p[k] = (int)(sum / 1048576);
            /* Inputs <= 2. Q20 truncation plus shader rounding is below
             * 32 units here. Defer clipped/edge geometry to the caller. */
            if (p[k] < -1048544 || p[k] > 1048544) return RTG3D_UNSUPPORTED;
        }
        unsigned x = ((1048576u + p[0]) * w) >> 21;
        unsigned y = ((1048576u - p[1]) * h) >> 21;
        b->x0 = min(b->x0, x ? x-1 : 0);
        b->y0 = min(b->y0, y ? y-1 : 0);
        if (x+2 > b->x1) b->x1 = min(w,x+2);
        if (y+2 > b->y1) b->y1 = min(h,y+2);
    }
    return 0;
}

/* Validate all pages, bounds and budgets before recording any triangle.
 * Reuse the regular DRAW scratch area. Never expose a PPC pointer to V3D. */
static __attribute__((noinline)) unsigned geoDraw(const uint32_t *a)
{
    enum { HEADER = 7, WORDS = 46 };
    _Static_assert(sizeof(struct GeoPacket) == WORDS*4, "GEO wire size");
    if (!target.width) return RTG3D_NO_TARGET;
    if (target.format != RTG3D_RGB565_LE || job.stencil[0]) return RTG3D_UNSUPPORTED;
    if (!a[2] || (a[2] & 3) || a[3] || a[4] > 1) return RTG3D_BAD_VALUE;
    uint8_t bytes[WORDS*4];
    unsigned err = copyGuest(bytes,a[2],sizeof bytes);
    if (err) return err;
    unsigned n = word(bytes+4), lights = word(bytes+8);
    unsigned pos = word(bytes+12), norm = word(bytes+16);
    if (word(bytes) != GEO_DRAW_ID || !n || n != a[1] || n % 3 || n > G_MAX_VERTICES ||
        lights > 4 || !pos || (pos & 3) || (lights && (!norm || (norm & 3))) ||
        word(bytes+20) || word(bytes+24)) return RTG3D_BAD_VALUE;
    unsigned u[42] = {0};
    int m[12];
    for (unsigned i = 0; i < 12 + (lights ? 3 + 6*lights : 0); i++) {
        unsigned bits = word(bytes+4*(HEADER+i));
        if ((bits & 0x7fffffff) > 0x40000000) return RTG3D_BAD_VALUE;
        if (i < 12) { m[i] = geoFixed(bits); u[i] = bits; }
        else u[i+3] = bits;
    }
    u[12] = v3dFloatRatio(target.width * 32,1);
    u[13] = v3dFloatRatio(-(int)target.height * 32,1);
    u[14] = 0x3f000000;
    if (!lights) u[15] = u[16] = u[17] = 0x3f800000;
    uint8_t *xyz = cpu->vertices, *normal = xyz + n*12;
    err = copyGuest(xyz,pos,n*12);
    if (!err && lights) err = copyGuest(normal,norm,n*12);
    if (err) return err;
    for (unsigned i = 0; i < n*(lights ? 6 : 3); i++)
        if ((word(xyz+4*i) & 0x7fffffff) > 0x40000000) return RTG3D_BAD_VALUE;
    unsigned work = 0, pressure = 0;
    for (unsigned t = 0; t < n/3; t++) {
        struct GpuBox box;
        err = geoBounds(m,xyz+t*36,&box);
        if (err) return err;
        work += boxArea(box);
        pressure += ((box.x1-1)/64 - box.x0/64 + 1) * ((box.y1-1)/64 - box.y0/64 + 1) * 256;
        if (work > work_left || pressure > 1408*1024) return RTG3D_WORK_EXCEEDED;
        uint8_t *p = cpu->indices + t*8;
        v3dStoreLe32(p,box.x0 | (box.x1<<16));
        v3dStoreLe32(p+4,box.y0 | (box.y1<<16));
    }
    _Static_assert(sizeof(cpu->indices) >= G_MAX_VERTICES/3*8, "bounds scratch");
    _Static_assert(sizeof(cpu->vertices) >= G_MAX_VERTICES*24, "input scratch");
    if (pending && (job.draws == G_MAX_DRAWS || job.vertices+n > G_MAX_VERTICES ||
                    job.pressure + pressure > 1536*1024)) return RTG3D_BUSY;
    err = pinVideo(pending);
    if (!err) err = beginJob();
    if (err) return err;
    uint64_t start = gpuTicks();
    for (unsigned t = 0; t < n/3; t++) {
        const uint8_t *p = cpu->indices + t*8;
        unsigned x = v3dLoadLe32(p), y = v3dLoadLe32(p+4);
        dirtyBox((struct GpuBox){x&65535,y&65535,x>>16,y>>16});
    }
    uint8_t *arena = v3d_guest_io.arena;
    for (unsigned i = 0; i < n; i++) {
        uint8_t *out = arena + G_VERTEX + (job.vertices+i)*40;
        for (unsigned k = 0; k < 3; k++) {
            v3dStoreLe32(out+4*k, word(xyz+12*i+4*k));
            v3dStoreLe32(out+16+4*k, lights ? word(normal+12*i+4*k) : 0);
        }
        v3dStoreLe32(out+12,0x3f800000);
        for (unsigned k = 28; k < 40; k += 4) v3dStoreLe32(out+k,0);
    }
    unsigned s[RTG3D_STATE_WORDS] = {0};
    s[RTG3D_S_COLOR_MASK] = 15;
    s[RTG3D_S_SCISSOR_W] = target.width;
    s[RTG3D_S_SCISSOR_H] = target.height;
    unsigned off = G_RECORD + job.draws * 256;
    v3dJobDraw(arena,&job,s,(struct V3dJobTexture){0},job.vertices,n);
    /* Preserve the VC VII attribute layout. Reuse unused texture records
     * for the shared CS/VS uniforms and move the single FS word past them. */
    uint8_t *r = arena + off;
    v3dStoreLe32(r+12,V3D_GUEST_VA+off+248);
    v3dStoreLe32(r+16,V3D_GUEST_VA+G_GEO_VS+7);
    v3dStoreLe32(r+20,V3D_GUEST_VA+off+80);
    v3dStoreLe32(r+24,V3D_GUEST_VA+G_GEO_CS+7);
    v3dStoreLe32(r+28,V3D_GUEST_VA+off+80);
    for (unsigned i = 0; i < 42; i++) v3dStoreLe32(r+80+i*4,u[i]);
    v3dStoreLe32(r+248,UINT32_MAX);
    job.vertices += n;
    job.pressure += pressure;
    bin_overlap |= a[4];
    guest_draws = color_touched = 1;
    last_clear = 0;
    work_left -= work;
    count(1,1); count(2,n/3); count(5,gpuTicks()-start);
    return 0;
}
