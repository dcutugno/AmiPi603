/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include <stdint.h>
struct vx { float x, y, z, q, u, v; uint32_t argb; float u1, v1, q1, fog_factor; };

// Guest PowerPC code only. Firmware sees ordinary triangles and stays GPR-only on core 3.
static int primitiveQuad(const struct vx* a, const struct vx* b, float width, struct vx* out)
{
    if (!(width > 0 && width <= 64 && a->x >= -32768 && a->x <= 32768 &&
          a->y >= -32768 && a->y <= 32768)) { return 0; }
    float dx = b ? b->x - a->x : 0, dy = b ? b->y - a->y : 0;
    if (!(dx >= -65536 && dx <= 65536 && dy >= -65536 && dy <= 65536)) { return 0; }
    struct vx p[4];
    if (!b || (!dx && !dy)) {
        int ix = (int)a->x, iy = (int)a->y;
        if (a->x < ix) { ix--; }
        if (a->y < iy) { iy--; }
        float x = ix + .5f, y = iy + .5f, half = width * .5f;
        for (unsigned i = 0; i < 4; i++) {
            p[i] = *a; p[i].x = x + (i & 1 ? half : -half); p[i].y = y + (i & 2 ? half : -half);
        }
    } else {
        float ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, scale = ax > ay ? ax : ay;
        dx /= scale; dy /= scale;
        float length = 1, square = dx * dx + dy * dy;
        // Normalized square is [1,2]; six Newton iterations bound work and avoid a libc sqrt.
        for (unsigned i = 0; i < 6; i++) { length = (length + square / length) * .5f; }
        float nx = -dy * width / (2 * length), ny = dx * width / (2 * length);
        // independent butt-capped segments, pixel-centred endpoints (+0.5), no AA/join/stipple.
        p[0] = p[2] = *a; p[1] = p[3] = *b;
        for (unsigned i = 0; i < 4; i++) {
            p[i].x += .5f + (i & 2 ? nx : -nx); p[i].y += .5f + (i & 2 ? ny : -ny);
        }
    }
    const unsigned corners[6] = { 0, 1, 2, 2, 1, 3 };
    for (unsigned i = 0; i < 6; i++) { out[i] = p[corners[i]]; }
    return 1;
}
