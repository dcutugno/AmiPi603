/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
/* Private to CT0. The first MiB at TSDA remains entirely off limits.
 * The last 256 KiB below stencil is never handed out, even on a fault.
 * No general heap or guest pages can be consumed by an overflow. */
enum { V71_BLOCK = 256u * 1024, V71_RESERVE = V71_BLOCK,
       V71_SPILL = G_TSDA + 1024u * 1024,
       V71_DRAINED = 0x71000001u };
_Static_assert(G_POOL + 2u*1024*1024 == G_TSDA, "tile pool layout");
_Static_assert(30u * 17 * 256 <= V71_SPILL-G_TSDA, "tile state storage");
_Static_assert(V71_SPILL + 4*V71_BLOCK <= G_STENCIL, "overflow layout");
enum BinAction { BIN_WAIT, BIN_FEED, BIN_RENDER, BIN_DROP, BIN_FAULT };
struct BinState { unsigned used, oom; };

static inline enum BinAction binStep(struct BinState *s, unsigned irq,
                                     unsigned prev, unsigned count, unsigned *va)
{
    /* SPILLUSE (bit 3) is expected only after we issued a block.
     * With FLDONE this is 0x0a on a real 7.1. Never downgrade TRFB or
     * an unexpected spill, even when the completion counter advanced. */
    if ((irq & 0x30) || ((irq & 8) && !s->used)) return BIN_FAULT;
    if (irq & 4) s->oom = 1;
    /* OOM may be raised shortly before FLDONE. Do not feed a finished job. */
    if (irq & 2) {
        if (count != ((prev+1)&255)) return BIN_FAULT;
        return s->oom ? BIN_DROP : BIN_RENDER;
    }
    if (!(irq & 4)) return BIN_WAIT;
    if (s->used > G_STENCIL - V71_SPILL - V71_RESERVE - V71_BLOCK)
        return BIN_FAULT;
    *va = V3D_GUEST_VA + V71_SPILL + s->used;
    s->used += V71_BLOCK;
    return BIN_FEED;
}

#if PI5_TEST_BIN_LIMIT
/* Isolated diagnostic image only. Shrink the valid arena for one large
 * geometry job, never a desktop clear or a normal production submit. */
static inline unsigned testBinBytes(unsigned vertices, unsigned *used)
{
    if (!*used && vertices >= 1024) {
        *used = 1;
        /* Full HD has 510 tiles with 128 bytes of initial storage each.
         * Limiting the pool below the initial list is not a valid test. */
        return 65536;
    }
    return G_TSDA - G_POOL;
}
#endif

/* Fixed firmware-generated command buffer, never a guest address. */
static inline unsigned v71TileHead(const volatile uint8_t *arena)
{
    return ((unsigned)arena[G_TILE]<<8) | arena[G_TILE+1];
}
