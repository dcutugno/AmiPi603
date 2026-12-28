/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    The server: reads OpenGL calls from the ring it shares with the library on the PPC and makes them on Mesa's V3D
    driver. It runs on the ARM (little-endian), as a program of the Linux kind: on Linux for the tests, in the
    firmware's user-level host on the Amiga. Everything in the ring is big-endian and is converted here: words of a
    record as they are read, vertex data while it is copied, pixels by OpenGL itself (SWAP_BYTES).

    What comes from the ring is not trusted. Nothing in it is an address; record lengths and counts are checked
    against each other, a draw may only name vertices that were sent, and a call that does not pass is dropped and
    its number left in the ring's "bad" field.

    Usage: server [file that holds the shared memory, the ring at its start]
    Without the file it is the firmware's /dev/amipi603-gl, and the server waits there for the library's ring.
*/

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <gbm.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ring.h"
#include "calls_ops.h"

/* OpenGL calls the server makes on its own account, beside those of calls.def */
#define OWN_NAMES(X) X(GenFramebuffers) X(BindFramebuffer) X(FramebufferTexture2D) X(FramebufferRenderbuffer) \
    X(GenRenderbuffers) X(BindRenderbuffer) X(RenderbufferStorage) X(CheckFramebufferStatus) X(GetString) X(PixelStorei) \
    X(GenTextures) X(TexImage2D) X(TexSubImage2D) X(ReadPixels) X(GetIntegerv) X(GetFloatv) X(GetBooleanv) X(GetDoublev) \
    X(EnableClientState) X(DisableClientState) X(ClientActiveTexture) X(VertexPointer) X(NormalPointer) X(ColorPointer) \
    X(TexCoordPointer) X(DrawArrays) X(DrawElements) X(DebugMessageCallback) X(Begin) X(BlitFramebuffer) \
    X(DeleteFramebuffers) X(DeleteRenderbuffers) X(TexImage1D) X(TexSubImage1D) X(CallLists) X(Map1f) X(Map2f) \
    X(SelectBuffer) X(RenderMode) X(GetTexEnviv) X(GetLightfv) X(GetLightiv) X(GetTexLevelParameterfv) \
    X(GetTexLevelParameteriv) X(GetMaterialfv) X(GetMaterialiv) X(GetTexParameterfv) X(GetTexParameteriv) X(GetClipPlane) \
    X(GetMapfv) X(GetMapiv) X(GetTexImage) X(DrawPixels) X(Bitmap)

/* No libGL in this build of Mesa and none needed: every call goes through a pointer asked from EGL by name */
static struct {
#define X(name) __typeof__(gl##name) *name;
    GW_GL_NAMES(X) OWN_NAMES(X)
#undef X
} gl;

static struct gw_ring *ring;

/* What Mesa has to say about the calls (a wrong enum, a draw it refuses): the first of each run, for the log */
static void said(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar *text, const void *user)
{
    static unsigned count;

    (void)source; (void)id; (void)severity; (void)length; (void)user;
    if (type == GL_DEBUG_TYPE_ERROR && count++ < 12)
        fprintf(stderr, "gl server: OpenGL: %s\n", text);
}
static const uint32_t *data;
static uint8_t *answer;         /* pixels that were read back go here */
static uint32_t answer_size;
static unsigned long records, refused;
static uint32_t current;        /* number of the call being done */

static void refuse(void) { refused++; ring->bad = __builtin_bswap32(current); }

#define R(i)    __builtin_bswap32(p[i])
#define RF(i)   ({ union { uint32_t u; float f; } v_ = { R(i) }; v_.f; })
#define RD(i)   ({ union { uint64_t u; double d; } v_ = { (uint64_t)R(i) << 32 | R((i) + 1) }; v_.d; })

static void reply(unsigned i, uint32_t value) { ring->reply[i] = __builtin_bswap32(value); }

/* ---- byte order of data ---- */

/* count values of that many bytes each, from the Amiga's order to this machine's */
static void swap_copy(void *to, const void *from, size_t count, int bytes)
{
    if (bytes == 4) {
        const uint32_t *f = from; uint32_t *t = to;
        for (size_t i = 0; i < count; i++) t[i] = __builtin_bswap32(f[i]);     /* unaligned loads are fine on ARMv8 */
    }
    else if (bytes == 2) {
        const uint16_t *f = from; uint16_t *t = to;
        for (size_t i = 0; i < count; i++) t[i] = __builtin_bswap16(f[i]);
    }
    else if (bytes == 8) {
        const uint64_t *f = from; uint64_t *t = to;
        for (size_t i = 0; i < count; i++) t[i] = __builtin_bswap64(f[i]);
    }
    else
        memcpy(to, from, count);
}

static void *room(void **buffer, size_t *have, size_t need)
{
    if (need > *have) {
        free(*buffer);
        *buffer = malloc(*have = need + need / 2 + 4096);
        if (!*buffer) { fprintf(stderr, "gl server: out of memory\n"); exit(1); }
    }
    return *buffer;
}

/* ---- vertex arrays ----
   An Arrays record brings the vertices a draw uses; they are kept here, converted, until the next one, and OpenGL
   is pointed at them. A draw may only name vertices that were brought. */

enum { MOST = 1 << 22 /* vertices or indices of one draw */ };
static struct { void *copy; size_t have; int on; } array[GW_ARRAYS];
static uint32_t base, vertices;     /* what the last Arrays record brought: numbers base to base + vertices - 1 */

static void client_state(unsigned which, int on)
{
    static const GLenum cap[] = { GL_VERTEX_ARRAY, GL_NORMAL_ARRAY, GL_COLOR_ARRAY };

    if (array[which].on == on)
        return;
    array[which].on = on;
    if (which >= GW_TEXCOORD) gl.ClientActiveTexture(GL_TEXTURE0 + which - GW_TEXCOORD);
    (on ? gl.EnableClientState : gl.DisableClientState)(which < GW_TEXCOORD ? cap[which] : GL_TEXTURE_COORD_ARRAY);
}

static void op_Arrays(const uint32_t *p, unsigned words)
{
    const uint32_t first = words >= 4 ? R(1) : 0, count = words >= 4 ? R(2) : 0, n = words >= 4 ? R(3) : ~0u;
    uint64_t k = 4 + (uint64_t)n;
    unsigned seen = 0;

    vertices = 0;
    if (n > GW_ARRAYS || !count || count > MOST || first > MOST || words < k) { refuse(); return; }
    for (unsigned i = 0; i < n; i++) {      /* all of it is checked before any of it is used */
        const uint32_t which = R(4 + i) >> 24, size = R(4 + i) >> 16 & 0xff, bytes = gw_type_bytes(R(4 + i) & 0xffff);

        if (which >= GW_ARRAYS || (seen & 1u << which) || !bytes || size < 1 || size > 4 || (which == GW_NORMAL && size != 3)) { refuse(); return; }
        seen |= 1u << which;
        k += ((uint64_t)count * size * bytes + 3) / 4;
    }
    if (k != words) { refuse(); return; }
    k = 4 + n;
    for (unsigned i = 0; i < n; i++) {
        const uint32_t which = R(4 + i) >> 24, size = R(4 + i) >> 16 & 0xff;
        const GLenum type = R(4 + i) & 0xffff;
        const uint32_t bytes = gw_type_bytes(type), element = size * bytes;
        uint8_t *to = room(&array[which].copy, &array[which].have, (size_t)count * element);

        swap_copy(to, p + k, (size_t)count * size, bytes);
        to -= (size_t)first * element;      /* so that OpenGL finds vertex number "first" at the copy's start */
        if (which == GW_VERTEX) gl.VertexPointer(size, type, element, to);
        else if (which == GW_NORMAL) gl.NormalPointer(type, element, to);
        else if (which == GW_COLOR) gl.ColorPointer(size, type, element, to);
        else {
            gl.ClientActiveTexture(GL_TEXTURE0 + which - GW_TEXCOORD);
            gl.TexCoordPointer(size, type, element, to);
        }
        k += ((size_t)count * element + 3) / 4;
    }
    for (unsigned which = 0; which < GW_ARRAYS; which++)
        client_state(which, seen >> which & 1);
    base = first, vertices = count;
}

static void op_Draw(const uint32_t *p, unsigned words)
{
    static void *copy;
    static size_t have;
    const uint32_t mode = words >= 5 ? R(1) : 0, count = words >= 5 ? R(2) : ~0u, first = words >= 5 ? R(4) : 0;
    const GLenum type = words >= 5 ? R(3) : 0;
    const unsigned bytes = type == GL_UNSIGNED_BYTE ? 1 : type == GL_UNSIGNED_SHORT ? 2 : type == GL_UNSIGNED_INT ? 4 : 0;
    void *to;

    if (!vertices || !count || count > MOST) { refuse(); return; }
    if (!type) {
        if (words != 5 || first < base || first - base >= vertices || count > vertices - (first - base)) { refuse(); return; }
        gl.DrawArrays(mode, first, count);
        return;
    }
    if (!bytes || words != 5 + ((uint64_t)count * bytes + 3) / 4) { refuse(); return; }
    to = room(&copy, &have, (size_t)count * bytes);
    swap_copy(to, p + 5, count, bytes);
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t v = bytes == 1 ? ((uint8_t *)to)[i] : bytes == 2 ? ((uint16_t *)to)[i] : ((uint32_t *)to)[i];

        if (v - base >= vertices) { refuse(); return; }
    }
    gl.DrawElements(mode, count, type, to);
}

/* ---- pixels ----
   They come tightly packed in the records and go tightly packed into the answer, in the Amiga's byte order;
   OpenGL converts values of more than one byte itself: SWAP_BYTES is kept the opposite of what the program asked. */

static void op_SwapBytes(const uint32_t *p, unsigned words)
{
    if (R(1) == GL_UNPACK_SWAP_BYTES || R(1) == GL_PACK_SWAP_BYTES)
        gl.PixelStorei(R(1), !R(2));
    else
        refuse();
}

/* Words of pixels a record must have for an image of that size, 0 if the image is not one that is carried */
static uint64_t image_words(uint32_t width, uint32_t height, GLenum format, GLenum type)
{
    const uint64_t pixel = gw_pixel_bytes(format, type);

    return pixel && width && height && width <= 16384 && height <= 16384 ? (width * height * pixel + 3) / 4 : 0;
}

static void op_TexImage(const uint32_t *p, unsigned words)
{
    const uint64_t need = words >= 10 && !R(9) ? image_words(R(4), R(5), R(7), R(8)) : 0;

    if (words < 10 || words != 10 + need || (!R(9) && !need)) { refuse(); return; }
    if (R(1) == GL_TEXTURE_1D || R(1) == GL_PROXY_TEXTURE_1D)       /* one row: the library sends these the same way */
        gl.TexImage1D(R(1), R(2), R(3), R(4), R(6), R(7), R(8), need ? p + 10 : NULL);
    else
        gl.TexImage2D(R(1), R(2), R(3), R(4), R(5), R(6), R(7), R(8), need ? p + 10 : NULL);
}

static void op_TexSubImage(const uint32_t *p, unsigned words)
{
    const uint64_t need = words >= 9 ? image_words(R(5), R(6), R(7), R(8)) : 0;

    if (!need || words != 9 + need) { refuse(); return; }
    if (R(1) == GL_TEXTURE_1D)
        gl.TexSubImage1D(R(1), R(2), R(3), R(5), R(7), R(8), p + 9);
    else
        gl.TexSubImage2D(R(1), R(2), R(3), R(4), R(5), R(6), R(7), R(8), p + 9);
}

/* glDrawPixels in strips from the lowest row up: the raster position is moved along by a bitmap of nothing, and back
   after the last strip. Head: width, rows, format, type, first row, rows of the whole image. */
static void op_Pixels(const uint32_t *p, unsigned words)
{
    const uint64_t need = words >= 9 ? image_words(R(1), R(2), R(3), R(4)) : 0;
    GLfloat zoom = 1;

    if (!need || words != 9 + need || R(5) > R(6) || R(2) > R(6) - R(5)) { refuse(); return; }
    gl.GetFloatv(GL_ZOOM_Y, &zoom);
    gl.DrawPixels(R(1), R(2), R(3), R(4), p + 9);
    gl.Bitmap(0, 0, 0, 0, 0, R(5) + R(2) == R(6) ? -(GLfloat)R(5) * zoom : (GLfloat)R(2) * zoom, NULL);
}

/* glBitmap: width, height, origin and move, rows of (width + 7) / 8 bytes */
static void op_Bits(const uint32_t *p, unsigned words)
{
    const uint64_t bytes = words >= 7 ? (uint64_t)((R(1) + 7) / 8) * R(2) : 0;

    if (words < 7 || R(1) > 4096 || R(2) > 4096 || words != 7 + (bytes + 3) / 4) { refuse(); return; }
    gl.Bitmap(R(1), R(2), RF(3), RF(4), RF(5), RF(6), bytes ? (const GLubyte *)(p + 7) : NULL);
}

/* rows row to row + rows - 1 of a texture's image into the answer; the reply: its width and height */
static void op_TexRead(const uint32_t *p, unsigned words)
{
    static void *image; static size_t have;
    const uint64_t pixel = gw_pixel_bytes(R(3), R(4));
    GLint width = 0, height = 0;

    gl.GetTexLevelParameteriv(R(1), R(2), GL_TEXTURE_WIDTH, &width);
    gl.GetTexLevelParameteriv(R(1), R(2), GL_TEXTURE_HEIGHT, &height);
    reply(0, width), reply(1, height);
    if (!R(6))
        return;
    if (!pixel || width <= 0 || height <= 0 || R(5) >= (uint32_t)height || R(6) > (uint32_t)height - R(5) ||
        (uint64_t)R(6) * width * pixel > answer_size) { refuse(); return; }
    gl.GetTexImage(R(1), R(2), R(3), R(4), room(&image, &have, (size_t)width * height * pixel));
    memcpy(answer, (uint8_t *)image + (size_t)R(5) * width * pixel, (size_t)R(6) * width * pixel);
}

/* ---- by name, evaluators, selection, values ---- */

static void op_PolygonStipple(const uint32_t *p, unsigned words) { gl.PolygonStipple((const GLubyte *)(p + 1)); }

static void op_Lists(const uint32_t *p, unsigned words)
{
    const uint32_t n = R(1) < words - 2 ? R(1) : words - 2;
    GLuint name[n + 1];

    for (uint32_t i = 0; i < n; i++) name[i] = R(2 + i);
    gl.CallLists(n, GL_UNSIGNED_INT, name);
}

static void op_Curve(const uint32_t *p, unsigned words)
{
    const uint32_t each = gw_n_map(R(1)), order = R(4);
    GLfloat point[4 * GW_ORDER];

    if (!each || !order || order > GW_ORDER || words != 5 + each * order) { refuse(); return; }
    for (uint32_t i = 0; i < each * order; i++) point[i] = RF(5 + i);
    gl.Map1f(R(1), RF(2), RF(3), each, order, point);
}

static void op_Surface(const uint32_t *p, unsigned words)
{
    static GLfloat point[4 * GW_ORDER * GW_ORDER];
    const uint32_t each = gw_n_map(R(1)), across = R(4), down = R(7);

    if (!each || !across || across > GW_ORDER || !down || down > GW_ORDER || words != 8 + each * across * down) { refuse(); return; }
    for (uint32_t i = 0; i < each * across * down; i++) point[i] = RF(8 + i);
    gl.Map2f(R(1), RF(2), RF(3), each * down, across, RF(5), RF(6), each, down, point);
}

static GLuint *selected;
static uint32_t selected_size, mode_now = GL_RENDER;

static void op_Select(const uint32_t *p, unsigned words)
{
    if (R(1) > (1u << 22)) { refuse(); return; }
    free(selected);
    selected = R(1) ? calloc(R(1), sizeof(*selected)) : NULL;
    selected_size = selected ? R(1) : 0;
    gl.SelectBuffer(selected_size, selected);
}

static void op_Mode(const uint32_t *p, unsigned words)
{
    const GLint hits = gl.RenderMode(R(1));
    uint32_t used = 0;

    if (mode_now == GL_SELECT && selected) {
        used = selected_size;           /* an overflow: all of it */
        if (hits >= 0)                  /* each hit: how many names, the nearest and farthest depth, the names */
            for (GLint h = used = 0; h < hits && used < selected_size; h++) used += 3 + selected[used];
        if (used > selected_size) used = selected_size;
        if (used > answer_size / 4) used = answer_size / 4;
        for (uint32_t i = 0; i < used; i++) ((uint32_t *)answer)[i] = __builtin_bswap32(selected[i]);
    }
    mode_now = R(1);
    reply(0, hits), reply(1, used);
}

/* Values OpenGL gives through a pointer, into the answer area; the first reply word: how many (client.h: GW_Q_...) */
static void op_Query(const uint32_t *p, unsigned words)
{
    union { GLint i[1024]; GLfloat f[1024]; GLdouble d[4]; uint32_t u[1024]; uint64_t q[4]; } v;
    const GLenum a = R(2), b = R(3), c = R(4);
    uint32_t n = 0;

    memset(&v, 0, sizeof(v));
    switch (R(1)) {
        case GW_Q_TEXENV_I:   gl.GetTexEnviv(a, b, v.i); n = gw_n_texenv(b); break;
        case GW_Q_LIGHT_F:    gl.GetLightfv(a, b, v.f); n = gw_n_light(b); break;
        case GW_Q_LIGHT_I:    gl.GetLightiv(a, b, v.i); n = gw_n_light(b); break;
        case GW_Q_LEVEL_F:    gl.GetTexLevelParameterfv(a, b, c, v.f); n = 1; break;
        case GW_Q_LEVEL_I:    gl.GetTexLevelParameteriv(a, b, c, v.i); n = 1; break;
        case GW_Q_MATERIAL_F: gl.GetMaterialfv(a, b, v.f); n = gw_n_material(b); break;
        case GW_Q_MATERIAL_I: gl.GetMaterialiv(a, b, v.i); n = gw_n_material(b); break;
        case GW_Q_TEXTURE_F:  gl.GetTexParameterfv(a, b, v.f); n = b == GL_TEXTURE_BORDER_COLOR ? 4 : 1; break;
        case GW_Q_TEXTURE_I:  gl.GetTexParameteriv(a, b, v.i); n = b == GL_TEXTURE_BORDER_COLOR ? 4 : 1; break;
        case GW_Q_PLANE:
            gl.GetClipPlane(a, v.d);
            for (int i = 0; i < 4; i++) { const uint64_t q = v.q[i]; ((uint32_t *)answer)[2 * i] = __builtin_bswap32(q >> 32); ((uint32_t *)answer)[2 * i + 1] = __builtin_bswap32(q); }
            reply(0, 4);
            return;
        case GW_Q_MAP_F: {      /* the control points, the order or the domain of an evaluator */
            const int surface = (a & 0x20) != 0;
            GLint order[2] = { 0, 0 };

            if (!gw_n_map(a)) { refuse(); return; }
            gl.GetMapiv(a, GL_ORDER, order);
            n = b == GL_COEFF ? gw_n_map(a) * order[0] * (surface ? order[1] : 1) : b == GL_ORDER ? 1 + surface : b == GL_DOMAIN ? 2 + 2 * surface : 0;
            if (!n || n > 1024) { refuse(); return; }
            gl.GetMapfv(a, b, v.f);
            break;
        }
        default: refuse(); return;
    }
    for (uint32_t i = 0; i < n; i++) ((uint32_t *)answer)[i] = __builtin_bswap32(v.u[i]);
    reply(0, n);
}

static uint32_t shown_width, shown_height;      /* the picture's size, from Init */
static GLuint drawn_fbo, screen_fbo;            /* what the program draws into; the screen's picture, if that is another */
static void (*discard)(GLenum, GLsizei, const GLenum *);     /* glInvalidateFramebuffer, where Mesa has it */
struct surface { uint32_t width, height; };
#define SURFACE _IOR('d', 0x7e, struct surface)

/* Where it can be, the colour buffer is rows of pixels in a buffer of the GPU's device (GBM, linear) and not in the
   GPU's own order of tiles: the GPU draws into it all the same, and the firmware that hosts this program copies such
   a picture to the screen itself (its call below; Linux has none of that number and refuses it). */
static struct gbm_device *gbm;
static EGLDisplay display;
static int card = -1;
static struct gbm_bo *picture;
static EGLImage picture_image = EGL_NO_IMAGE;
static GLuint own_rb[3];                        /* colour, depth, the screen's picture */
/* One picture, not two taken in turn: with two the GPU drew the next while the firmware copied the last, and both
   were slower for it (Quake II on its own screen 147.9 and 130.5 fps against 156.4 and 141.8, cm5gl24). */
static uint32_t shows;
struct show { uint32_t handle, stride, width, height, x, y, bits; };     /* bits: 1 rows from the bottom, 2 once it is drawn */
#define SHOW _IOW('d', 0x7f, struct show)

#ifndef GL_TIMES
#define GL_TIMES 1      /* says where the time went every 200 pictures; 0 for a release */
#endif
static void say_times(void);

/* MiniGL's flat fans. A program draws its text with one for every letter: the matrices of the picture's pixels
   stay until a call comes that is not part of such a fan, so that a row of letters is one batch for Mesa.
   Limit: lighting, fog and generated texture coordinates still apply if the program left them on. */
static int flat;

static void flat_off(void)
{
    if (flat) {
        gl.PopMatrix(); gl.MatrixMode(GL_PROJECTION); gl.PopMatrix(); gl.MatrixMode(flat);
        flat = 0;
    }
}

static void op_Begin(const uint32_t *p, unsigned words)
{
    (void)words;
    if (R(1) != 0x10003) {
        flat_off();
        gl.Begin(R(1));
        return;
    }
    if (!flat) {
        GLint mode = GL_MODELVIEW;

        gl.GetIntegerv(GL_MATRIX_MODE, &mode);
        gl.MatrixMode(GL_PROJECTION); gl.PushMatrix(); gl.LoadIdentity(); gl.Ortho(0, shown_width, shown_height, 0, -1, 1);
        gl.MatrixMode(GL_MODELVIEW); gl.PushMatrix(); gl.LoadIdentity();
        flat = mode;
    }
    gl.Begin(GL_TRIANGLE_FAN);
}

/* how: 0 at x, y of the Amiga's screen as it is; 1 in the middle of the whole screen, made as large as that takes
   if Init was told so; 2 nothing is shown and the Amiga has its screen back. */
static void op_Show(const uint32_t *p, unsigned words)
{
    const uint32_t how = R(3);
    uint32_t there = 0;

    (void)words;

    if (picture && how == 2) {
        struct show show = { 0, 0, 0, 0, 0, 0, 8 };

        ioctl(card, SHOW, &show);
    } else if (picture) {
        struct show show = { gbm_bo_get_handle(picture).u32, gbm_bo_get_stride(picture), gbm_bo_get_width(picture),
                             gbm_bo_get_height(picture), R(1), R(2), 3 | (how == 1 ? 4 : 0) };

        if (screen_fbo) {   /* the picture is the screen's size: what was drawn goes there, made larger */
            const GLboolean scissor = gl.IsEnabled(GL_SCISSOR_TEST);

            if (scissor) gl.Disable(GL_SCISSOR_TEST);
            gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, screen_fbo);
            if (discard) {      /* every pixel there is written anew: the GPU need not read what was there */
                static const GLenum colour = GL_COLOR_ATTACHMENT0;

                discard(GL_DRAW_FRAMEBUFFER, 1, &colour);
            }
            gl.BlitFramebuffer(0, 0, shown_width, shown_height, 0, 0, show.width, show.height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            gl.BindFramebuffer(GL_FRAMEBUFFER, drawn_fbo);
            if (scissor) gl.Enable(GL_SCISSOR_TEST);
        }
        gl.Flush();     /* on its way to the GPU; the firmware copies it when it is drawn, and this goes on meanwhile */
        there = !ioctl(card, SHOW, &show);
    }
    ring->direct = __builtin_bswap32(there);
    __atomic_store_n(&ring->shown, __builtin_bswap32(++shows), __ATOMIC_RELEASE);
#if GL_TIMES
    if (!(shows % 200))
        say_times();
#endif
}

static void op_Present(const uint32_t *p, unsigned words)
{
    const uint32_t top = R(1), rows = R(2), row = shown_width * (R(3) ? 2 : 4);
    uint8_t line[row ? row : 4];
    GLint pack_swap = 0;

    if (!rows || top >= shown_height || rows > shown_height - top || (uint64_t)rows * row > answer_size) { refuse(); return; }
    gl.PixelStorei(GL_PACK_ALIGNMENT, 1);       /* Limit: the program's pack settings are the library's business, not sent here */
    gl.GetIntegerv(GL_PACK_SWAP_BYTES, &pack_swap);
    gl.PixelStorei(GL_PACK_SWAP_BYTES, 0);      /* the screen's byte order, not the PPC's (put back below) */
    gl.ReadPixels(0, shown_height - top - rows, shown_width, rows, R(3) ? GL_RGB : GL_RGBA, R(3) ? GL_UNSIGNED_SHORT_5_6_5 : GL_UNSIGNED_BYTE, answer);
    for (uint32_t i = 0; i < rows / 2; i++) {   /* OpenGL counts rows from the bottom */
        memcpy(line, answer + i * row, row);
        memcpy(answer + i * row, answer + (rows - 1 - i) * row, row);
        memcpy(answer + (rows - 1 - i) * row, line, row);
    }
    gl.PixelStorei(GL_PACK_SWAP_BYTES, pack_swap);
}

/* The picture is a framebuffer object: its one colour buffer stands for the front and back buffers of a window */
static GLenum buffer(GLenum mode) { return mode == GL_NONE ? GL_NONE : GL_COLOR_ATTACHMENT0; }
static void op_DrawBuffer(const uint32_t *p, unsigned words) { gl.DrawBuffer(buffer(R(1))); }
static void op_ReadBuffer(const uint32_t *p, unsigned words) { gl.ReadBuffer(buffer(R(1))); }

static void op_Read(const uint32_t *p, unsigned words)
{
    const uint64_t need = image_words(R(3), R(4), R(5), R(6));

    if (!need || need * 4 > answer_size) { refuse(); return; }
    gl.ReadPixels(R(1), R(2), R(3), R(4), R(5), R(6), answer);
}

/* ---- names and values ---- */

static void op_GenTexture(const uint32_t *p, unsigned words) { GLuint name = 0; gl.GenTextures(1, &name); reply(0, name); }

static void op_DeleteTextures(const uint32_t *p, unsigned words)
{
    GLuint names[words];
    const uint32_t n = R(1) < words - 2 ? R(1) : words - 2;

    for (uint32_t i = 0; i < n; i++) names[i] = R(2 + i);
    gl.DeleteTextures(n, names);
}

/* Up to 16 values of a glGet into the reply words; kind: 0 integers, 1 floats, 2 booleans, 3 doubles (two words each) */
static void op_Get(const uint32_t *p, unsigned words)
{
    union { GLint i[16]; GLfloat f[16]; GLboolean b[16]; GLdouble d[16]; uint32_t u[32]; uint64_t q[16]; } v;

    memset(&v, 0, sizeof(v));
    switch (R(2)) {
        case 0: gl.GetIntegerv(R(1), v.i); break;
        case 1: gl.GetFloatv(R(1), v.f); break;
        case 2: gl.GetBooleanv(R(1), v.b); for (int i = 15; i >= 0; i--) v.u[i] = v.b[i]; break;
        case 3: gl.GetDoublev(R(1), v.d); for (int i = 0; i < 16; i++) { reply(2 * i, v.q[i] >> 32); reply(2 * i + 1, v.q[i]); } return;
        default: refuse(); return;
    }
    for (int i = 0; i < 16; i++) reply(i, v.u[i]);
}

/* ---- the server's own calls ---- */

static double ms(clockid_t clock) { struct timespec t; clock_gettime(clock, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static double started;

/* Limit: what is drawn goes into a texture of this program and is seen only through glReadPixels; showing it on
   the Amiga's screen comes with the context calls of the library. */
static uint64_t since, waited;
static inline uint64_t ticks(void);
static void op_Init(const uint32_t *p, unsigned words)
{
    const uint32_t width = R(1), height = R(2);
    uint32_t wide = width, high = height;       /* of the picture that goes to the screen */
    struct surface surface = { 0, 0 };
    GLuint colour, depth, fbo, larger = 0;

    if (!width || !height || width > 4096 || height > 4096) { reply(0, 1); return; }
    if (drawn_fbo) {    /* again: the window has another size. What the program made stays, the buffers go. */
        gl.Finish();    /* and with it the last picture is on the screen: nothing names the old buffer after this */
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.DeleteFramebuffers(1, &drawn_fbo);
        if (screen_fbo) gl.DeleteFramebuffers(1, &screen_fbo);
        gl.DeleteRenderbuffers(3, own_rb);
        if (picture_image != EGL_NO_IMAGE) eglDestroyImage(display, picture_image);
        if (picture) gbm_bo_destroy(picture);
        picture = NULL, picture_image = EGL_NO_IMAGE, drawn_fbo = screen_fbo = 0;
    }
    /* Both buffers are renderbuffers: texture names are the program's (old programs bind 1, 2, 3 without asking
       for names), and a texture of the server's would sit on one of them. */
    void (*from_image)(GLenum, void *) = (void (*)(GLenum, void *))eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
    EGLImage image = EGL_NO_IMAGE;

    /* to fill the screen: as large as it takes with the shape kept */
    if (R(3) && !ioctl(card, SURFACE, &surface) && surface.width && surface.height) {
        if ((uint64_t)width * surface.height <= (uint64_t)height * surface.width)
            high = surface.height, wide = (uint64_t)width * surface.height / height;
        else
            wide = surface.width, high = (uint64_t)height * surface.width / width;
    }
    picture = gbm && from_image ? gbm_bo_create(gbm, wide, high, GBM_FORMAT_ARGB8888, GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR) : NULL;
    if (picture)
        image = eglCreateImage(display, EGL_NO_CONTEXT, EGL_NATIVE_PIXMAP_KHR, picture, NULL);
    if (image == EGL_NO_IMAGE) {
        fprintf(stderr, "gl server: no picture of rows (GBM %p, buffer %p, %s, EGL %x)\n", (void *)gbm, (void *)picture, strerror(errno), eglGetError());
        picture = NULL;
    }
    screen_fbo = 0;
    discard = (void (*)(GLenum, GLsizei, const GLenum *))eglGetProcAddress("glInvalidateFramebuffer");
    if (picture && (wide != width || high != height)) {     /* drawn into a buffer of the GPU's own, shown from another */
        gl.GenRenderbuffers(1, &larger);
        gl.BindRenderbuffer(GL_RENDERBUFFER, larger);
        from_image(GL_RENDERBUFFER, image);
        gl.GenFramebuffers(1, &screen_fbo);
        gl.BindFramebuffer(GL_FRAMEBUFFER, screen_fbo);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, larger);
        if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE || gl.GetError())
            screen_fbo = 0, picture = NULL;
    }
    gl.GenRenderbuffers(1, &colour);
    gl.BindRenderbuffer(GL_RENDERBUFFER, colour);
    if (picture && !screen_fbo)
        from_image(GL_RENDERBUFFER, image);
    else
        gl.RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    gl.GenRenderbuffers(1, &depth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, depth);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    drawn_fbo = fbo;
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
    gl.Viewport(0, 0, width, height);
    shown_width = width, shown_height = height;
    own_rb[0] = colour, own_rb[1] = depth, own_rb[2] = larger, picture_image = image;
    if (picture && !screen_fbo && (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE || gl.GetError())) {
        picture = NULL;     /* this driver does not draw into such a buffer: the usual kind */
        gl.BindRenderbuffer(GL_RENDERBUFFER, colour);
        gl.RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    }
    if (screen_fbo)
        fprintf(stderr, "gl server: %ux%u, shown as %ux%u on a screen of %ux%u\n", width, height, wide, high, surface.width, surface.height);
    else
        fprintf(stderr, "gl server: %ux%u, the colour buffer is %s\n", width, height, picture ? "rows of pixels (GBM)" : "the GPU's own");
    reply(0, gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE);
    started = ms(CLOCK_PROCESS_CPUTIME_ID);
    records = 0;
    since = ticks(), waited = 0;
}

static int leaving;
static void op_Exit(const uint32_t *p, unsigned words) { leaving = 1; }

/* One record. 0 if its number or length is wrong. */
static int execute(const uint32_t *p, unsigned words)
{
    switch (R(0) >> 16) {
#include "calls_server.h"
        default: goto bad;
    }
    return 1;
bad:
    return 0;
}

/* Where the time goes, by the processor's own counter (reading it is no system call): waiting for records, and each
   kind of call. Said when the program ends: the six kinds that took the most. */
#if defined(__aarch64__)
static inline uint64_t ticks(void) { uint64_t t; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(t)); return t; }
static inline uint64_t ticks_hz(void) { uint64_t t; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(t)); return t; }
#else
static inline uint64_t ticks(void) { return 0; }
static inline uint64_t ticks_hz(void) { return 1; }
#endif
static uint64_t spent[OP_COUNT], count[OP_COUNT];

static void say_times(void)
{
    const double per = 1e3 / ticks_hz();
    uint64_t sum = 0;

    for (unsigned i = 0; i < OP_COUNT; i++)
        sum += spent[i];
    fprintf(stderr, "gl server: %.0f ms since Init: %.0f waiting for calls, %.0f in calls;", (ticks() - since) * per, waited * per, sum * per);
    for (int n = 0; n < 6; n++) {
        unsigned most = 0;

        for (unsigned i = 1; i < OP_COUNT; i++)
            if (spent[i] > spent[most])
                most = i;
        if (!spent[most])
            break;
        fprintf(stderr, " call %u: %.0f ms in %lu;", most, spent[most] * per, (unsigned long)count[most]);
        spent[most] = 0;
    }
    fprintf(stderr, "\n");
    memset(spent, 0, sizeof spent), memset(count, 0, sizeof count);
    since = ticks(), waited = 0;
}

int main(int argc, char **argv)
{
    struct stat st;
    uint32_t size, read = 0;
    int fd;

    if (argc > 2 || (fd = open(argc == 2 ? argv[1] : "/dev/amipi603-gl", O_RDWR)) < 0 || fstat(fd, &st) || st.st_size < GW_DATA) {
        fprintf(stderr, "usage: server [file with the shared memory]\n");
        return 2;
    }
    ring = mmap(NULL, st.st_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (argc == 1 && ring != MAP_FAILED) {
        fprintf(stderr, "gl server: waiting for the library\n");
        while (__builtin_bswap32(__atomic_load_n(&ring->magic, __ATOMIC_ACQUIRE)) != GW_MAGIC) usleep(1000);
    }
    size = ring == MAP_FAILED ? 0 : __builtin_bswap32(ring->size);
    answer_size = size ? __builtin_bswap32(ring->answer) : 0;
    if (!size || __builtin_bswap32(ring->magic) != GW_MAGIC || __builtin_bswap32(ring->version) != GW_VERSION || size < 4096 ||
        (size & (size - 1)) || (uint64_t)GW_DATA + size + answer_size > (uint64_t)st.st_size) {
        fprintf(stderr, "gl server: no ring of this version (%08x) in that memory\n", GW_VERSION);
        return 2;
    }
    data = (const uint32_t *)((uint8_t *)ring + GW_DATA);
    answer = (uint8_t *)ring + GW_DATA + size;

    /* A classic OpenGL context without a window: the driver's fixed function, glBegin and all, do the old calls */
    {
        EGLContext context;

        gbm = gbm_create_device(card = open("/dev/dri/renderD128", O_RDWR));
        display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, gbm, NULL);

        if (!eglInitialize(display, NULL, NULL) || !eglBindAPI(EGL_OPENGL_API) ||
            !(context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, NULL)) ||
            !eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) {
            fprintf(stderr, "gl server: no OpenGL context (EGL error %x)\n", eglGetError());
            return 1;
        }
    }
#define X(name) if (!(gl.name = (__typeof__(gl.name))eglGetProcAddress("gl" #name))) { fprintf(stderr, "gl server: no gl" #name "\n"); return 1; }
    GW_GL_NAMES(X) OWN_NAMES(X)
#undef X
    gl.PixelStorei(GL_UNPACK_SWAP_BYTES, 1);
    gl.PixelStorei(GL_PACK_SWAP_BYTES, 1);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
    fprintf(stderr, "gl server: %s, OpenGL %s\n", gl.GetString(GL_RENDERER), gl.GetString(GL_VERSION));
    gl.Enable(GL_DEBUG_OUTPUT);
    gl.DebugMessageCallback(said, NULL);

    for (unsigned idle = 0; !leaving; ) {
        static uint64_t idle_from;

        const uint32_t write = __builtin_bswap32(__atomic_load_n(&ring->write, __ATOMIC_ACQUIRE));

        if (read == write) {    /* Limit: spins, then naps; the firmware's host will have a call to wait in */
            if (!idle)
                idle_from = ticks();
            if (++idle > 200000) usleep(50);
            continue;
        }
        if (idle)
            waited += ticks() - idle_from;
        idle = 0;
        while (read != write && !leaving) {
            const uint32_t *p = data + (read & (size - 1)) / 4;
            const uint32_t head = R(0);
            const unsigned words = head & GW_WORDS, left = (size - (read & (size - 1))) / 4;

            if (!words || words > left || write - read < words * 4u || write - read > size) {
                fprintf(stderr, "gl server: the ring is broken at %u, leaving\n", read);
                return 1;
            }
            if (head >> 16 != OP_PAD) {
                static uint32_t record[GW_WORDS];   /* a copy: what was checked is what is used, whatever the Amiga writes meanwhile */

                memcpy(record, p, words * 4);
                current = __builtin_bswap32(record[0]) >> 16;
                records++;
                if (flat)
                    switch (current) {  /* what a fan is made of */
                        case OP_Begin: case OP_End: case OP_Color4f: case OP_Normal3f: case OP_TexCoord2f: case OP_TexCoord4f:
                        case OP_MultiTexCoord2f: case OP_MultiTexCoord4f: case OP_Vertex4f: case OP_Vertex3f: case OP_Vertex2f:
                            break;
                        default:
                            flat_off();
                    }
                {
                    const uint64_t from = ticks();

                    if (!execute(record, words))
                        refuse();
                    if (current < OP_COUNT)
                        spent[current] += ticks() - from, count[current]++;
                }
                if (!(records & 1023))      /* the firmware that hosts this does its other work at system calls */
                    syscall(SYS_getpid);
            }
            read += words * 4;
            __atomic_store_n(&ring->read, __builtin_bswap32(read), __ATOMIC_RELEASE);
        }
    }
    fprintf(stderr, "gl server: %lu calls, %lu refused, %.1f ms of CPU since Init (%.3f us a call)\n", records, refused,
            ms(CLOCK_PROCESS_CPUTIME_ID) - started, (ms(CLOCK_PROCESS_CPUTIME_ID) - started) * 1e3 / (records ? records : 1));
    say_times();
    return 0;
}
