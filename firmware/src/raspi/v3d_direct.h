/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include "v3d_job.h"
#define V3D_DIRECT_VA 0x4000000u

static inline unsigned v3dDirectEligible(unsigned offset, unsigned width, unsigned height,
                                         unsigned pitch, unsigned format, unsigned clear,
                                         unsigned x0, unsigned y0, unsigned x1, unsigned y1)
{
    // complete 64x64 tiles only until partial raster stores have been verified on hardware.
    // A full colour clear proves this job owns the entire bitmap, rather than a window rectangle.
    return (clear & 1) && width && height && !((width | height | pitch | offset) & 63) &&
        format <= RTG3D_BGRA8 && !x0 && !y0 && x1 == width && y1 == height &&
        pitch >= width * (format == RTG3D_BGRA8 ? 4u : 2u);
}
static inline int v3dDirectPtes(uint8_t* table, const struct V3dGuestIo* io,
                               uint64_t (*physical)(uintptr_t), int map)
{
    if (map) {
        // Preflight every page before changing any entry. Pointers come solely from pinned card VRAM pages.
        for (unsigned i = 0; i < io->direct_count; i++) {
            uint64_t pa = physical((uintptr_t)io->direct_pages[i]);
            if (!io->direct_pages[i] || (pa & 4095) || pa >= (UINT64_C(1) << 36)) { return -1; }
        }
    }
    for (unsigned i = 0; i < io->direct_count; i++) {
        uint8_t* p = table + (V3D_DIRECT_VA / 4096 + i) * 4;
        if (map) { v3dEncodePte(p, physical((uintptr_t)io->direct_pages[i]), 1); }
        else { v3dStoreLe32(p, 0); }
    }
    return 0;
}
static inline void v3dDirectCache(const struct V3dGuestIo* io, void (*cache)(uintptr_t, unsigned, int), int clean)
{
    unsigned bytes = io->width * io->color_bpp;
    for (unsigned y = 0; y < io->height; y++) {
        unsigned offset = io->direct_offset + y * io->color_pitch;
        for (unsigned done = 0; done < bytes;) {
            unsigned at = offset + done, n = 4096 - (at & 4095);
            if (n > bytes - done) { n = bytes - done; }
            cache((uintptr_t)io->direct_pages[at / 4096] + (at & 4095), n, clean);
            done += n;
        }
    }
}
