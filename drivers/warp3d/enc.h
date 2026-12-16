/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Command-buffer encoder and batcher for the RTG3D protocol (../PROTOCOL.md).
 * No OS dependencies: the driver (driver.c) and the host test
 * (tests/rtg3d/enc-test.c) both build this file.
 *
 * Byte order: the protocol is big-endian words and so is the PowerPC guest,
 * so on the guest enc_be() is the identity and nothing is swapped. The swap
 * exists only for the little-endian host test.
 */
#pragma once
#include <stdint.h>
#include "rtg3d_protocol.h"

/*
 * Sizes. The ARM side reaches guest memory only through translations the
 * guest CPU has right now (BATs and the software TLB, 32 congruence classes
 * in the default firmware), and it needs the command buffer and every vertex
 * of a draw at the same moment. Command and vertex areas are therefore one
 * contiguous block of 26 pages: at most one page per class.
 * 1024 triangles per submission; grow ENC_VERTICES (up to 4096 per
 * draw, more with several draws) once the firmware TLB is known to be larger.
 */
#define ENC_CMD_WORDS 2048u                 /* 8 KiB */
#define ENC_VERTICES 3072u                  /* 96 KiB, a multiple of 6 */
#define ENC_ARENA_BYTES (ENC_CMD_WORDS * 4u + ENC_VERTICES * 32u)
#define ENC_STRIP_BYTES 65536u              /* texture source bytes per UPDATE */
#define ENC_TRIES 1000                      /* "unmapped, touch and retry" ceiling per flush */

/* Library-wide ordering of driver-owned arenas. No application texture/context pointers.
 * An attached encoder and its arena must live until enc_finish() before destruction.
 * The caller protects enc_vertices() AND filling the returned vertices with guard(1/0). */
struct enc_batch {
    struct enc* pending;
    void (*guard)(int enter);
    unsigned skip_empty, finished;
};

struct enc {
    struct enc_batch* batch;               /* optional, shared by all driver contexts */
    uint32_t create_format, create_pitch; /* nonzero pitch requests one native CREATE */
    uint32_t *cmd, *vtx;                    /* where the driver writes */
    uint32_t cmd_ea, vtx_ea;                /* the same places as the guest CPU addresses them */
    uint32_t (*submit)(uint32_t ea, uint32_t bytes); /* returns the status register */
    uint32_t words, vertices, vertex_words;               /* used so far */
    uint32_t open, open_type, open_count;   /* DRAW command still growing (word index), 0 = none */
    uint32_t target[5], state[RTG3D_STATE_WORDS];
    uint8_t target_ok, target_sent, state_sent, fog_sent, combine_sent, stencil_sent;
    uint8_t retry_texture_memory;
    uint32_t stencil[8];
    uint32_t fog[5], combine[RTG3D_COMBINE_WORDS];
    uint32_t first_error, first_error_op, errors, submits, reported_errors; /* for the log */
};

static inline uint32_t enc_be(uint32_t v)
{
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    return __builtin_bswap32(v);
#else
    return v;
#endif
}

void enc_init(struct enc *e, void *arena, uint32_t arena_ea, uint32_t (*submit)(uint32_t, uint32_t));
/* ok = 0: no usable target, draws and clears are dropped until the next call */
void enc_target(struct enc *e, int ok, uint32_t offset, uint32_t width, uint32_t height, uint32_t pitch, uint32_t format);
void enc_state(struct enc *e, const uint32_t *state);
/* Room for n vertices (a whole number of primitives, n <= ENC_VERTICES) of an RTG3D_TRIANGLES,
 * RTG3D_LINES or RTG3D_POINTS list; NULL without a target. Fill each with enc_vertex(). */
uint32_t *enc_vertices(struct enc *e, uint32_t type, uint32_t n);
void enc_vertex(uint32_t *p, float x, float y, float z, float q, float u, float v, uint32_t argb);
void enc_clear(struct enc *e, uint32_t flags, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t argb, float depth);
/* Submits what is pending; 0 or the first status that stayed an error */
uint32_t enc_flush(struct enc *e);
uint32_t enc_finish(struct enc *e);
/* Texture commands are not batched: pending work is flushed, the command runs, its status returns */
uint32_t enc_tex_create(struct enc *e, uint32_t handle, uint32_t w, uint32_t h, uint32_t src_ea);
uint32_t enc_tex_update(struct enc *e, uint32_t handle, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        uint32_t format, uint32_t src_ea, uint32_t pitch);
uint32_t enc_tex_release(struct enc *e, uint32_t handle);

uint32_t enc_tex_create_level(struct enc *e, uint32_t handle, uint32_t level, uint32_t w, uint32_t h, uint32_t ea);
uint32_t enc_tex_try_create_level(struct enc *e, uint32_t handle, uint32_t level, uint32_t w, uint32_t h, uint32_t ea);
uint32_t enc_tex_update_level(struct enc *e, uint32_t handle, uint32_t level, uint32_t x, uint32_t y,
                             uint32_t w, uint32_t h, uint32_t format, uint32_t ea, uint32_t pitch);

void enc_fog(struct enc *e, const uint32_t *fog);

void enc_combine(struct enc *e, const uint32_t *combine);
void enc_vertex_dual(uint32_t *p, float u, float v, float q);

void enc_stencil(struct enc* e, const uint32_t* s);
uint32_t enc_stencil_io(struct enc* e, const uint32_t* a);
