/* MPL-2.0. Driver-owned texture residency; no pointers to abandoned guest objects are dereferenced. */
#pragma once
#include "enc.h"

/* Small state survives eviction; allocated per texture and freed by FreeTexObj.
 * A dead application's CPU allocations require OS cleanup, independently of this GPU cache. */
struct slot {
    uint8_t used, resident, filter, wrap_u, wrap_v, env;
    uint32_t envcolor, levels, handle;
};
struct texture_cache_entry { const struct slot* owner; uint64_t age; unsigned allocated; };
static struct texture_cache_entry texture_cache[RTG3D_HANDLES];
static uint64_t texture_clock;

static int textureResident(struct slot* s)
{
    if (!s) { return 0; }
    if (!s->handle || texture_cache[s->handle-1].owner != s) {
        s->resident = 0; s->levels = 0; s->handle = 0;
        return 0;
    }
    texture_cache[s->handle-1].age = ++texture_clock;
    return s->resident;
}

static uint32_t textureEvict(struct enc* e, const struct slot* keep, const struct slot* keep2)
{
    unsigned oldest = RTG3D_HANDLES;
    for (unsigned i = 0; i < RTG3D_HANDLES; i++) {
        const struct texture_cache_entry* p = &texture_cache[i];
        if (p->owner && p->owner != keep && p->owner != keep2 &&
            (oldest == RTG3D_HANDLES || p->age < texture_cache[oldest].age)) { oldest = i; }
    }
    if (oldest == RTG3D_HANDLES) { return RTG3D_NO_MEMORY; }
    uint32_t error = texture_cache[oldest].allocated ? enc_tex_release(e, oldest+1) : 0;
    if (!error) {
        // Never write victim->resident: the original W3D_Texture may no longer exist.
        texture_cache[oldest].owner = 0; texture_cache[oldest].allocated = 0;
    }
    return error;
}

static uint32_t textureAcquire(struct enc* e, struct slot* s, const struct slot* keep)
{
    (void)textureResident(s);
    if (s->handle) { return 0; }
    unsigned free_slot;
    for (free_slot = 0; free_slot < RTG3D_HANDLES; free_slot++) {
        if (!texture_cache[free_slot].owner) { break; }
    }
    if (free_slot == RTG3D_HANDLES) {
        uint32_t error = textureEvict(e, s, keep);
        if (error) { return error; }
        for (free_slot = 0; free_slot < RTG3D_HANDLES && texture_cache[free_slot].owner; free_slot++) {}
        if (free_slot == RTG3D_HANDLES) { return RTG3D_NO_MEMORY; }
    }
    texture_cache[free_slot].owner = s;
    texture_cache[free_slot].allocated = 0;
    texture_cache[free_slot].age = ++texture_clock;
    s->handle = free_slot+1;
    return 0;
}

static uint32_t textureCreateLevel(struct enc* e, struct slot* s, const struct slot* keep,
                                   unsigned level, unsigned w, unsigned h, uint32_t image)
{
    uint32_t error = textureAcquire(e, s, keep);
    if (error) { return error; }
    for (unsigned tries = 0; tries <= RTG3D_HANDLES; tries++) {
        error = enc_tex_try_create_level(e, s->handle, level, w, h, image);
        if (!error) { texture_cache[s->handle-1].allocated = 1; }
        if (RTG3D_STATUS_REASON(error) != RTG3D_NO_MEMORY) { return error; }
        if (tries == RTG3D_HANDLES) { break; }
        error = textureEvict(e, s, keep);
        if (error) { return error; }
    }
    return RTG3D_NO_MEMORY;
}

static uint32_t textureRelease(struct enc* e, struct slot* s)
{
    if (!s) { return 0; }
    (void)textureResident(s);
    if (!s->handle) { return 0; }
    uint32_t error = texture_cache[s->handle-1].allocated ? enc_tex_release(e, s->handle) : 0;
    if (!error) {
        texture_cache[s->handle-1].owner = 0;
        texture_cache[s->handle-1].allocated = 0;
        s->handle = s->resident = s->levels = 0;
    }
    return error;
}
