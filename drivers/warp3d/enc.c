/* SPDX-License-Identifier: MPL-2.0 */
/* See enc.h. Wire format: ../PROTOCOL.md, firmware/include/rtg3d_protocol.h. */
#include "enc.h"
#include "rtg3d_combine.h"

/* Guest address -> something the CPU can read. On the guest they are the same thing. */
#ifndef RTG3D_GUEST_PTR
#define RTG3D_GUEST_PTR(ea) ((volatile uint8_t *)(uintptr_t)(ea))
#endif

static void batch_guard(struct enc* e, int enter)
{
    if (e->batch && e->batch->guard) { e->batch->guard(enter); }
}

/* serialize pending arenas instead of tracking references per texture.
 * Only a context switch or a texture mutation pays this fence, not each Draw. */
static uint32_t batch_before(struct enc* e)
{
    struct enc* pending = e->batch ? e->batch->pending : 0;
    return pending && pending != e ? enc_flush(pending) : 0;
}

void enc_init(struct enc *e, void *arena, uint32_t arena_ea, uint32_t (*submit)(uint32_t, uint32_t))
{
    for (uint32_t i = 0; i < sizeof(*e); i++) ((uint8_t *)e)[i] = 0;
    e->cmd = arena; e->cmd_ea = arena_ea;
    e->vtx = e->cmd + ENC_CMD_WORDS; e->vtx_ea = arena_ea + ENC_CMD_WORDS * 4;
    e->submit = submit;
    rtg3dCombineDefault(e->combine);
    e->fog[0] = 1; e->fog[2] = 0x3f800000;
    /* the reset state of the rasterizer */
    e->state[RTG3D_S_FLAGS] = RTG3D_GOURAUD;
    e->state[RTG3D_S_DEPTH_FUNC] = RTG3D_LESS; e->state[RTG3D_S_ALPHA_FUNC] = RTG3D_ALWAYS;
    e->state[RTG3D_S_SRC_FACTOR] = RTG3D_ONE; e->state[RTG3D_S_COLOR_MASK] = 15;
    e->state[RTG3D_S_SCISSOR_W] = RTG3D_MAX_WIDTH; e->state[RTG3D_S_SCISSOR_H] = RTG3D_MAX_HEIGHT;
}

static void emit(struct enc *e, uint32_t op, const uint32_t *payload, uint32_t n)
{
    uint32_t *c = e->cmd + e->words;
    c[0] = enc_be(op); c[1] = enc_be(n + 2);
    for (uint32_t i = 0; i < n; i++) c[2 + i] = enc_be(payload[i]);
    e->words += n + 2;
    e->open = 0;
}

static void touch(uint32_t ea, uint32_t bytes)
{
    volatile uint8_t sink;
    uint32_t last = ea + bytes - 1;
    if (!bytes) return;
    /* one byte of every 4K page */
    for (uint32_t a = ea; ; a = (a | 4095u) + 1) {
        sink = *RTG3D_GUEST_PTR(a);
        if ((a | 4095u) >= last) break;
    }
    (void)sink;
}

// A write mapping also requires the PPC page's changed bit; a read touch alone cannot provide it.
static void touchWrite(uint32_t ea, uint32_t bytes)
{
    if (!bytes) return;
    uint32_t last = ea + bytes - 1;
    for (uint32_t a = ea; ; a = (a | 4095u) + 1) {
        volatile uint8_t* p = RTG3D_GUEST_PTR(a);
        uint8_t value = *p; *p = value;
        if ((a | 4095u) >= last) break;
    }
}

static uint32_t tex_bytes(uint32_t format)
{
    return format <= RTG3D_RGBA8 ? 4 : format == RTG3D_L8 || format == RTG3D_A8 ? 1 : 2;
}

/* Everything the command at word p needs mapped at the moment of the submission */
static void touch_for(struct enc *e, uint32_t p)
{
    uint32_t op = enc_be(e->cmd[p]);
    touch(e->cmd_ea, e->words * 4);
    touch(e->vtx_ea, e->vertex_words * 4);
    if (op == RTG3D_STENCIL_IO && enc_be(e->cmd[p+2])) {
        unsigned n = enc_be(e->cmd[p+5]) * enc_be(e->cmd[p+6]);
        if (enc_be(e->cmd[p+2]) == 2) touchWrite(enc_be(e->cmd[p+8]), n * 4);
        else touch(enc_be(e->cmd[p+8]), n * (enc_be(e->cmd[p+7])/8));
        if (enc_be(e->cmd[p+9])) touch(enc_be(e->cmd[p+9]), n);
    }
    if (op == RTG3D_TEXTURE_CREATE || op == RTG3D_TEXTURE_UPDATE) {
        const uint32_t *d = e->cmd + p + (op == RTG3D_TEXTURE_UPDATE ? 6 : 4); /* w, h, format, EA, pitch */
        touch(enc_be(d[3]), (enc_be(d[1]) - 1) * enc_be(d[4]) + enc_be(d[0]) * tex_bytes(enc_be(d[2])));
    }
}

/*
 * A draw that alone exceeds the work budget of a submission: submit it in
 * pieces of whole primitives. A piece either ran completely or not at all
 * (the rasterizer preflights the cost), so nothing is drawn twice.
 */
static uint32_t draw_pieces(struct enc *e, uint32_t p, int *tries)
{
    uint32_t *c = e->cmd + p;
    uint32_t type = enc_be(c[2]), n = enc_be(c[3]), ea = enc_be(c[4]);
    uint32_t unit = type == RTG3D_TRIANGLES ? 3 : type == RTG3D_LINES ? 2 : 1, piece = n;
    while (n) {
        if (piece > n) piece = n;
        c[3] = enc_be(piece); c[4] = enc_be(ea);
        uint32_t st = e->submit(e->cmd_ea + p * 4, 7 * 4);
        e->submits++;
        if (!st) { n -= piece; ea += piece * (enc_be(c[0]) == RTG3D_DRAW_DUAL ? 44 : 32); }
        else if (RTG3D_STATUS_REASON(st) == RTG3D_WORK_EXCEEDED && piece > unit) piece = piece >= 2 * unit ? piece / 2 / unit * unit : unit;
        else if (RTG3D_STATUS_REASON(st) == RTG3D_UNMAPPED && (*tries)++ < ENC_TRIES) touch_for(e, p);
        else return st;
    }
    return 0;
}

uint32_t enc_flush(struct enc *e)
{
    batch_guard(e, 1);
    // Any buffer can leave work on the GPU, including a capacity split or a
    // handoff from another context. Only an explicit successful fence clears it.
    if (e->batch && e->words) e->batch->finished = 0;
    uint32_t at = 0, result = 0;
    int tries = 0;
    while (at < e->words) {
        uint32_t st = e->submit(e->cmd_ea + at * 4, (e->words - at) * 4);
        e->submits++;
        if (!st) break;
        /* Commands before the failing one are done and must not run again (blending) */
        uint32_t p = at, reason = RTG3D_STATUS_REASON(st);
        for (uint32_t i = RTG3D_STATUS_INDEX(st); i && p < e->words; i--) p += enc_be(e->cmd[p + 1]);
        if (p >= e->words) p = at;
        uint32_t op = enc_be(e->cmd[p]), len = enc_be(e->cmd[p + 1]);
        if (reason == RTG3D_UNMAPPED && tries++ < ENC_TRIES) { touch_for(e, p); at = p; continue; }
        if (reason == RTG3D_WORK_EXCEEDED && p > at) { at = p; continue; } /* a new submission has a new budget */
        if (reason == RTG3D_WORK_EXCEEDED && (op == RTG3D_DRAW || op == RTG3D_DRAW_DUAL)) st = draw_pieces(e, p, &tries);
        if (st) {
            if (!(e->retry_texture_memory && op == RTG3D_TEXTURE_CREATE && reason == RTG3D_NO_MEMORY)) {
                if (!e->first_error) { e->first_error = st; e->first_error_op = op; }
                e->errors++;
            }
            if (!result) result = st;
        }
        at = p + (len ? len : e->words); /* skip it, go on with the rest */
    }
    e->words = e->vertices = e->vertex_words = e->open = 0;
    e->target_sent = e->state_sent = e->fog_sent = e->combine_sent = e->stencil_sent = 0;
    if (e->batch && e->batch->pending == e) { e->batch->pending = 0; }
    batch_guard(e, 0);
    return result;
}

/* Submission boundaries recycle the guest arena; only finish makes GPU pixels visible. */
uint32_t enc_finish(struct enc *e)
{
    batch_guard(e, 1);
    uint32_t first = batch_before(e);
    if (e->batch && e->batch->skip_empty && e->batch->finished && !first &&
        !e->words && e->errors == e->reported_errors) {
        batch_guard(e, 0);
        return 0;
    }
    if (e->words + 2 > ENC_CMD_WORDS) {
        uint32_t status = enc_flush(e);
        if (!first) { first = status; }
    }
    emit(e, RTG3D_FLUSH, 0, 0);
    uint32_t last = enc_flush(e);
    if (!last && e->errors != e->reported_errors) last = e->first_error;
    if (e->batch) e->batch->finished = !first && !last;
    e->reported_errors = e->errors;
    batch_guard(e, 0);
    return first ? first : last;
}

void enc_target(struct enc *e, int ok, uint32_t offset, uint32_t width, uint32_t height, uint32_t pitch, uint32_t format)
{
    uint32_t t[5] = { offset, width, height, pitch, format };
    int same = e->target_ok == !!ok;
    for (int i = 0; i < 5; i++) same &= e->target[i] == t[i];
    if (same) return;
    enc_finish(e); /* make the old target visible before changing its binding */
    for (int i = 0; i < 5; i++) e->target[i] = t[i];
    e->target_ok = !!ok;
}

/* These fixed-size comparisons run for every primitive group. Keep the
 * reduction in integer registers on 603e, without a boolean per word. */
static inline uint32_t changed(const uint32_t *a, const uint32_t *b, unsigned count)
{
    uint32_t bits = 0;
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 8
#pragma GCC unroll 17
#endif
    for (unsigned i = 0; i < count; ++i) bits |= a[i] ^ b[i];
    return bits;
}

void enc_state(struct enc *e, const uint32_t *state)
{
    if (!changed(e->state, state, RTG3D_STATE_WORDS)) return;
    for (int i = 0; i < RTG3D_STATE_WORDS; i++) e->state[i] = state[i];
    e->state_sent = 0;
    e->open = 0;
}

/*
 * Every submission starts with its own SET_TARGET and SET_STATE: selecting
 * the identical target keeps the depth buffer, and a second context (the
 * rasterizer has one state) cannot leave its state behind in ours.
 */
static int prologue(struct enc *e, uint32_t words, int state)
{
    if (!e->target_ok) return 0;
    (void)batch_before(e); /* failures remain recorded in the submitting context */
    if (e->words + words + 26 + RTG3D_COMBINE_WORDS + 2 + RTG3D_STATE_WORDS > ENC_CMD_WORDS) enc_flush(e);
    if (!e->target_sent) { emit(e, RTG3D_SET_TARGET, e->target, 5); e->target_sent = 1; }
    if (state && (e->state[0] & RTG3D_FOG) && !e->fog_sent) { emit(e, RTG3D_SET_FOG, e->fog, 5); e->fog_sent = 1; }
    if (state && (e->state[0] & RTG3D_COMBINE) && !e->combine_sent) { emit(e, RTG3D_SET_COMBINE, e->combine, RTG3D_COMBINE_WORDS); e->combine_sent = 1; }
    if (state && !e->stencil_sent) { emit(e, RTG3D_SET_STENCIL, e->stencil, 8); e->stencil_sent = 1; }
    if (state && !e->state_sent) { emit(e, RTG3D_SET_STATE, e->state, RTG3D_STATE_WORDS); e->state_sent = 1; }
    if (e->batch) { e->batch->pending = e; }
    return 1;
}

uint32_t *enc_vertices(struct enc *e, uint32_t type, uint32_t n)
{
    unsigned stride = e->state[0] & RTG3D_TEXTURE1 ? 11 : 8;
    if (!e->target_ok || n > ENC_VERTICES || n * stride > ENC_VERTICES * 8) return 0;
    if (e->vertices + n > ENC_VERTICES || e->vertex_words + n * stride > ENC_VERTICES * 8) enc_flush(e);
    /* A live DRAW has already emitted the complete prologue. Any following
     * command, state change or flush clears open. Appending consumes only
     * vertex space, even with no room for another command header. */
    if (!e->open || e->open_type != type) {
        prologue(e, 7, 1);
        uint32_t p[5] = { type, 0, e->vtx_ea + e->vertex_words * 4, 0, 0 };
        uint32_t at = e->words;
        emit(e, stride == 11 ? RTG3D_DRAW_DUAL : RTG3D_DRAW, p, 5);
        e->open = at; e->open_type = type; e->open_count = 0;
    }
    e->open_count += n;
    e->cmd[e->open + 3] = enc_be(e->open_count);
    uint32_t *v = e->vtx + e->vertex_words;
    e->vertices += n; e->vertex_words += n * stride;
    return v;
}

/* The rasterizer rejects a whole draw for one value out of range or not finite: clamp here */
static uint32_t real(float f, float low, float high)
{
    union { float f; uint32_t u; } v;
    v.f = !(f >= low) ? low : f > high ? high : f; /* a NaN becomes low */
    return enc_be(v.u);
}

void enc_vertex(uint32_t *p, float x, float y, float z, float q, float u, float v, uint32_t argb)
{
    p[0] = real(x, -32768, 32768); p[1] = real(y, -32768, 32768);
    p[2] = real(z, 0, 1);
    p[3] = real(q > 0 ? q : 1, 0.000002f, 1000000);
    p[4] = real(u, -16384, 16384); p[5] = real(v, -16384, 16384);
    p[6] = enc_be(argb); p[7] = 0;
}

void enc_clear(struct enc *e, uint32_t flags, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t argb, float depth)
{
    batch_guard(e, 1);
    union { float f; uint32_t u; } z = { .f = !(depth >= 0) ? 0 : depth > 1 ? 1 : depth };
    uint32_t p[7] = { flags, x, y, w, h, argb, z.u };
    if (prologue(e, 9, 0)) emit(e, RTG3D_CLEAR, p, 7);
    batch_guard(e, 0);
}

static uint32_t now(struct enc *e, uint32_t op, const uint32_t *p, uint32_t n)
{
    batch_guard(e, 1);
    uint32_t status = batch_before(e);
    if (!status) { status = enc_flush(e); }
    if (!status) {
        emit(e, op, p, n);
        status = enc_flush(e);
    }
    batch_guard(e, 0);
    return status;
}

/*
 * TEXTURE_CREATE wants the whole level readable at once, which the TLB of the
 * firmware may not allow for a large image. With create_pitch set, send the
 * native level in one operation. Otherwise create the level from the
 * first width*height bytes of the source read as L8 (a quarter of the pages
 * of an ARGB image, content irrelevant) and then filled by enc_tex_update()
 * in strips.
 */
uint32_t enc_tex_create_level(struct enc *e, uint32_t handle, uint32_t level, uint32_t w, uint32_t h, uint32_t src_ea)
{
    uint32_t p[7] = { handle, level, w, h, RTG3D_L8, src_ea, w };
    if (e->create_pitch) {
        p[4] = e->create_format;
        p[6] = e->create_pitch;
    }
    return now(e, RTG3D_TEXTURE_CREATE, p, 7);
}

uint32_t enc_tex_try_create_level(struct enc *e, uint32_t handle, uint32_t level, uint32_t w, uint32_t h, uint32_t ea)
{
    /* A cache miss can need several releases. Report the final failure to the caller,
     * but do not poison a later WaitIdle with a successfully recovered allocation attempt. */
    e->retry_texture_memory = 1;
    uint32_t status = enc_tex_create_level(e, handle, level, w, h, ea);
    e->retry_texture_memory = 0;
    return status;
}

uint32_t enc_tex_update_level(struct enc *e, uint32_t handle, uint32_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        uint32_t format, uint32_t src_ea, uint32_t pitch)
{
    uint32_t rows = ENC_STRIP_BYTES / (pitch ? pitch : 1), st = 0;
    if (!rows) rows = 1;
    for (uint32_t done = 0; done < h && !st; done += rows) {
        uint32_t p[9] = { handle, level, x, y + done, w, h - done < rows ? h - done : rows, format, src_ea + done * pitch, pitch };
        st = now(e, RTG3D_TEXTURE_UPDATE, p, 9);
    }
    return st;
}

uint32_t enc_tex_release(struct enc *e, uint32_t handle)
{
    return now(e, RTG3D_TEXTURE_RELEASE, &handle, 1);
}

uint32_t enc_tex_create(struct enc *e, uint32_t handle, uint32_t w, uint32_t h, uint32_t ea)
{
    return enc_tex_create_level(e, handle, 0, w, h, ea);
}
uint32_t enc_tex_update(struct enc *e, uint32_t handle, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                       uint32_t format, uint32_t ea, uint32_t pitch)
{
    return enc_tex_update_level(e, handle, 0, x, y, w, h, format, ea, pitch);
}

void enc_fog(struct enc *e, const uint32_t *fog)
{
    unsigned same = 1;
    for (unsigned i = 0; i < 5; i++) { same &= e->fog[i] == fog[i]; }
    if (!same) {
        e->open = 0; e->fog_sent = 0;
        for (unsigned i = 0; i < 5; i++) { e->fog[i] = fog[i]; }
    }
}

void enc_combine(struct enc *e, const uint32_t *c)
{
    unsigned same = 1;
    for (unsigned i = 0; i < RTG3D_COMBINE_WORDS; i++) { same &= e->combine[i] == c[i]; }
    if (!same) {
        e->open = e->combine_sent = 0;
        for (unsigned i = 0; i < RTG3D_COMBINE_WORDS; i++) { e->combine[i] = c[i]; }
    }
}
void enc_vertex_dual(uint32_t *p, float u, float v, float q)
{
    p[8] = real(u, -16384, 16384); p[9] = real(v, -16384, 16384);
    p[10] = real(q > 0 ? q : 1, .000002f, 1000000);
}

void enc_stencil(struct enc* e, const uint32_t* s)
{
    if (!changed(e->stencil, s, 8)) return;
    for (unsigned i = 0; i < 8; i++) e->stencil[i] = s[i];
    e->stencil_sent = e->open = 0;
}
uint32_t enc_stencil_io(struct enc* e, const uint32_t* a)
{
    batch_guard(e, 1);
    if (!prologue(e, 11, 0)) {
        batch_guard(e, 0);
        return RTG3D_NO_TARGET;
    }
    emit(e, RTG3D_STENCIL_IO, a, 9);
    // IO is a synchronous visibility boundary, including the caller's read destination.
    uint32_t status = enc_finish(e);
    batch_guard(e, 0);
    return status;
}
