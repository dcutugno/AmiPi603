/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    GLU beyond the matrices of minigl.c: its errors and texts, points through the matrices and back, images made
    larger or smaller, quadrics. Part of minigl.c (included there): everything ends in calls of the ring client.

    The tessellator is SGI's, unchanged, in files of its own (libtess, with the headers of libtess-os4).

    Limit: no NURBS (the functions report their name once and do nothing). Images are scaled only as bytes.
    Quadrics: flat normals are the smooth ones; eight quadrics at a time. A tessellator that a program does not
    delete keeps its memory.
*/

#include <stddef.h>

#define M_PI_ 3.14159265358979323846

/* sine and cosine of any angle: brought to -pi..pi, the series of a quarter of it, doubled twice */
static void m_sincos(double a, double *s, double *c)
{
    double q, q2, si, co;

    a -= 2 * M_PI_ * (double)(int32_t)(a / (2 * M_PI_));
    if (a > M_PI_) a -= 2 * M_PI_;
    if (a < -M_PI_) a += 2 * M_PI_;
    q = a / 4, q2 = q * q;
    si = q * (1 - q2 / 6 * (1 - q2 / 20 * (1 - q2 / 42 * (1 - q2 / 72 * (1 - q2 / 110)))));
    co = 1 - q2 / 2 * (1 - q2 / 12 * (1 - q2 / 30 * (1 - q2 / 56 * (1 - q2 / 90))));
    for (int i = 0; i < 2; i++) { const double s2 = 2 * si * co; co = co * co - si * si; si = s2; }
    *s = si, *c = co;
}

/* ---- errors and texts ---- */

static const uint8_t *mgl_GLUErrorString(struct Interface *self, uint32_t error)
{
    static const struct { uint32_t code; const char *text; } known[] = {
        { 0, "no error" }, { 0x0500, "invalid enumerant" }, { 0x0501, "invalid value" }, { 0x0502, "invalid operation" },
        { 0x0503, "stack overflow" }, { 0x0504, "stack underflow" }, { 0x0505, "out of memory" },
        { 100900, "invalid enumerant" }, { 100901, "invalid value" }, { 100902, "out of memory" },
        { 100903, "incompatible gl version" }, { 100904, "invalid operation" } };

    (void)self;
    for (unsigned i = 0; i < sizeof(known) / sizeof(*known); i++)
        if (known[i].code == error) return (const uint8_t *)known[i].text;
    return 0;
}

static const uint8_t *mgl_GLUGetString(struct Interface *self, uint32_t name)
{
    (void)self;
    return (const uint8_t *)(name == 100800 ? "1.3" : name == 100801 ? "" : 0);     /* GLU_VERSION, GLU_EXTENSIONS */
}

/* Is the name one of the words of the list? */
static uint32_t mgl_GLUCheckExtension(struct Interface *self, const uint8_t *name, const uint8_t *all)
{
    (void)self;
    while (name && all && *all) {
        const uint8_t *n = name;

        while (*all == ' ') all++;
        while (*n && *all == *n) all++, n++;
        if (!*n && (*all == ' ' || !*all)) return 1;
        while (*all && *all != ' ') all++;
    }
    return 0;
}

/* ---- points through the matrices and back (matrices as OpenGL gives them: sixteen numbers, columns first) ---- */

static void m_point(const double m[16], const double in[4], double out[4])
{
    for (int i = 0; i < 4; i++) out[i] = in[0] * m[i] + in[1] * m[4 + i] + in[2] * m[8 + i] + in[3] * m[12 + i];
}

/* r: first a, then b */
static void m_both(const double a[16], const double b[16], double r[16])
{
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
}

/* The matrix that undoes m, by elimination with the largest number of each column first. 0: there is none. */
static int m_undo(const double m[16], double out[16])
{
    double a[4][8];

    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) a[i][j] = m[j * 4 + i], a[i][4 + j] = i == j;
    for (int c = 0; c < 4; c++) {
        int best = c;
        double top;

        for (int r = c + 1; r < 4; r++)
            if ((a[r][c] < 0 ? -a[r][c] : a[r][c]) > (a[best][c] < 0 ? -a[best][c] : a[best][c])) best = r;
        if (a[best][c] == 0) return 0;
        for (int k = 0; k < 8; k++) { const double t = a[c][k]; a[c][k] = a[best][k]; a[best][k] = t; }
        top = a[c][c];
        for (int k = 0; k < 8; k++) a[c][k] /= top;
        for (int r = 0; r < 4; r++) {
            const double f = a[r][c];

            if (r == c || f == 0) continue;
            for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k];
        }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) out[j * 4 + i] = a[i][4 + j];
    return 1;
}

static uint32_t mgl_GLUProject(struct Interface *self, double x, double y, double z, const double *model, const double *projection,
                               const int32_t *view, double *wx, double *wy, double *wz)
{
    const double in[4] = { x, y, z, 1 };
    double eye[4], clip[4];

    (void)self;
    m_point(model, in, eye);
    m_point(projection, eye, clip);
    if (clip[3] == 0) return 0;
    *wx = view[0] + view[2] * (clip[0] / clip[3] * 0.5 + 0.5);
    *wy = view[1] + view[3] * (clip[1] / clip[3] * 0.5 + 0.5);
    *wz = clip[2] / clip[3] * 0.5 + 0.5;
    return 1;
}

static uint32_t mgl_GLUUnProject4(struct Interface *self, double wx, double wy, double wz, double clipw, const double *model,
                                  const double *projection, const int32_t *view, double near, double far,
                                  double *x, double *y, double *z, double *w)
{
    const double in[4] = { (wx - view[0]) / view[2] * 2 - 1, (wy - view[1]) / view[3] * 2 - 1, (wz - near) / (far - near) * 2 - 1, clipw };
    double both[16], back[16], out[4];

    (void)self;
    m_both(model, projection, both);
    if (!m_undo(both, back)) return 0;
    m_point(back, in, out);
    if (out[3] == 0) return 0;
    *x = out[0], *y = out[1], *z = out[2], *w = out[3];
    return 1;
}

static uint32_t mgl_GLUUnProject(struct Interface *self, double wx, double wy, double wz, const double *model, const double *projection,
                                 const int32_t *view, double *x, double *y, double *z)
{
    double w;

    if (!mgl_GLUUnProject4(self, wx, wy, wz, 1, model, projection, view, 0, 1, x, y, z, &w)) return 0;
    *x /= w, *y /= w, *z /= w;
    return 1;
}

/* The view narrowed to a small area around a point of the window (for picking) */
static void mgl_GLUPickMatrix(struct Interface *self, double x, double y, double wide, double high, const int32_t *view)
{
    (void)self;
    if (wide <= 0 || high <= 0) return;
    gw_Translatef(&cx.g, (view[2] - 2 * (x - view[0])) / wide, (view[3] - 2 * (y - view[1])) / high, 0);
    gw_Scalef(&cx.g, view[2] / wide, view[3] / high, 1);
}

/* ---- images ---- */

/* Each pixel of the result is the one of the source that lies under its middle.
   Limit: bytes only (GL_UNSIGNED_BYTE); not the mean of the pixels it covers. */
static uint32_t mgl_GLUScaleImage(struct Interface *self, uint32_t format, int32_t wide, int32_t high, uint32_t type, const void *in,
                                  int32_t wide_out, int32_t high_out, uint32_t type_out, void *out)
{
    const uint32_t pixel = gw_pixel_bytes(format, 0x1401);
    uint32_t skip_in, skip_out, row_in, row_out;

    (void)self;
    if (wide <= 0 || high <= 0 || wide_out <= 0 || high_out <= 0) return 100901;
    if (!pixel || type != 0x1401 || type_out != 0x1401) return 100900;
    row_in = gw_rows(&cx.g.unpack, wide, pixel, &skip_in), row_out = gw_rows(&cx.g.pack, wide_out, pixel, &skip_out);
    for (int32_t y = 0; y < high_out; y++) {
        const uint8_t *from = (const uint8_t *)in + skip_in + (uint32_t)((2 * y + 1) * high / (2 * high_out)) * row_in;
        uint8_t *to = (uint8_t *)out + skip_out + (uint32_t)y * row_out;

        for (int32_t x = 0; x < wide_out; x++)
            for (uint32_t k = 0; k < pixel; k++)
                to[x * pixel + k] = from[(uint32_t)((2 * x + 1) * wide / (2 * wide_out)) * pixel + k];
    }
    return 0;
}

/* Limit: the image is taken as the level it is given for; the smaller ones are made by OpenGL only below level 0 */
static uint32_t mgl_GLUBuild2DMipmapLevels(struct Interface *self, uint32_t target, uint32_t components, uint32_t width, uint32_t height,
                                           uint32_t format, uint32_t type, int32_t level, int32_t base, int32_t max, const void *data)
{
    (void)self; (void)base; (void)max;
    if (level < 0) return 100901;
    gw_TexParameteri(&cx.g, target, 0x8191, level == 0);    /* GL_GENERATE_MIPMAP */
    gw_TexImage2D(&cx.g, target, level, components, width, height, 0, format, type, data);
    return 0;
}

/* ---- quadrics ---- */

struct quadric { uint32_t used, normals, style, inside, texture; void (*error)(uint32_t); };
static struct quadric quadrics[8];

static void *mgl_GLUNewQuadric(struct Interface *self)
{
    (void)self;
    for (unsigned i = 0; i < sizeof(quadrics) / sizeof(*quadrics); i++)
        if (!quadrics[i].used) {
            quadrics[i] = (struct quadric){ 1, 100000, 100012, 0, 0, 0 };   /* GLU_SMOOTH, GLU_FILL, outside, no texture */
            return &quadrics[i];
        }
    return 0;
}
static void mgl_GLUDeleteQuadric(struct Interface *self, struct quadric *q) { (void)self; if (q) q->used = 0; }
static void mgl_GLUQuadricCallback(struct Interface *self, struct quadric *q, uint32_t which, void *fn) { (void)self; if (q && which == 100103) q->error = fn; }
static void mgl_GLUQuadricNormals(struct Interface *self, struct quadric *q, uint32_t normals) { (void)self; if (q) q->normals = normals; }
static void mgl_GLUQuadricTexture(struct Interface *self, struct quadric *q, uint32_t texture) { (void)self; if (q) q->texture = texture; }
static void mgl_GLUQuadricOrientation(struct Interface *self, struct quadric *q, uint32_t way) { (void)self; if (q) q->inside = way == 100021; }
static void mgl_GLUQuadricDrawStyle(struct Interface *self, struct quadric *q, uint32_t style) { (void)self; if (q) q->style = style; }

/* One point of a quadric's surface, with what the quadric wants beside its place */
static void q_point(const struct quadric *q, double x, double y, double z, double nx, double ny, double nz, double s, double t)
{
    if (q->normals != 100002) gw_Normal3f(&cx.g, q->inside ? -nx : nx, q->inside ? -ny : ny, q->inside ? -nz : nz);
    if (q->texture) gw_TexCoord2f(&cx.g, s, t);
    gw_Vertex3f(&cx.g, x, y, z);
}

/* A surface of rows + 1 rings of columns + 1 points each, given by a function of (row, column): filled in strips
   of quads, or its lines, or its points. The inside is seen when the rings are taken the other way round. */
struct q_shape { double a, b, c, d, e; int rows, columns; };
static void q_draw(const struct quadric *q, const struct q_shape *sh, void (*point)(const struct quadric *, const struct q_shape *, int, int))
{
    if (q->style == 100012) {               /* GLU_FILL */
        for (int i = 0; i < sh->rows; i++) {
            gw_Begin(&cx.g, 8);             /* GL_QUAD_STRIP */
            for (int j = 0; j <= sh->columns; j++) {
                const int column = q->inside ? sh->columns - j : j;

                point(q, sh, i, column);
                point(q, sh, i + 1, column);
            }
            gw_End(&cx.g);
        }
    } else if (q->style == 100010) {        /* GLU_POINT */
        gw_Begin(&cx.g, 0);
        for (int i = 0; i <= sh->rows; i++)
            for (int j = 0; j < sh->columns; j++) point(q, sh, i, j);
        gw_End(&cx.g);
    } else {                                /* GLU_LINE; GLU_SILHOUETTE leaves out the lines across the rings */
        for (int i = 0; i <= sh->rows; i++) {
            gw_Begin(&cx.g, 3);             /* GL_LINE_STRIP */
            for (int j = 0; j <= sh->columns; j++) point(q, sh, i, j);
            gw_End(&cx.g);
        }
        for (int j = 0; q->style == 100011 && j < sh->columns; j++) {
            gw_Begin(&cx.g, 3);
            for (int i = 0; i <= sh->rows; i++) point(q, sh, i, j);
            gw_End(&cx.g);
        }
    }
}

/* a: radius. Rows from the pole at +z down, columns around z. */
static void q_sphere(const struct quadric *q, const struct q_shape *sh, int i, int j)
{
    double sr, cr, st, ct;

    m_sincos(M_PI_ * i / sh->rows, &sr, &cr);
    m_sincos(j == sh->columns ? 0 : 2 * M_PI_ * j / sh->columns, &st, &ct);
    q_point(q, -st * sr * sh->a, ct * sr * sh->a, cr * sh->a, -st * sr, ct * sr, cr, (double)j / sh->columns, 1 - (double)i / sh->rows);
}

/* a: radius at z = 0, b: at z = c (the height), d: how far the normal leans along z */
static void q_cylinder(const struct quadric *q, const struct q_shape *sh, int i, int j)
{
    const double r = sh->a + (sh->b - sh->a) * i / sh->rows;
    double s, c;

    m_sincos(j == sh->columns ? 0 : 2 * M_PI_ * j / sh->columns, &s, &c);
    q_point(q, s * r, c * r, sh->c * i / sh->rows, s, c, sh->d, (double)j / sh->columns, (double)i / sh->rows);
}

/* a: outer radius, b: inner, c: first angle, d: the angle swept (both in radians; 0 is along +y, a quarter turn +x) */
static void q_disk(const struct quadric *q, const struct q_shape *sh, int i, int j)
{
    const double r = sh->a - (sh->a - sh->b) * i / sh->rows;
    double s, c;

    m_sincos(sh->e != 0 && j == sh->columns ? sh->c : sh->c + sh->d * j / sh->columns, &s, &c);
    q_point(q, s * r, c * r, 0, 0, 0, 1, 0.5 + s * r / (2 * sh->a), 0.5 + c * r / (2 * sh->a));
}

static void mgl_GLUSphere(struct Interface *self, struct quadric *q, double radius, int32_t slices, int32_t stacks)
{
    const struct q_shape sh = { .a = radius, .rows = stacks, .columns = slices };

    (void)self;
    if (q && slices > 0 && stacks > 0) q_draw(q, &sh, q_sphere);
}

static void mgl_GLUCylinder(struct Interface *self, struct quadric *q, double base, double top, double height, int32_t slices, int32_t stacks)
{
    const struct q_shape sh = { .a = base, .b = top, .c = height, .d = height != 0 ? (base - top) / height : 0, .rows = stacks, .columns = slices };

    (void)self;
    if (q && slices > 0 && stacks > 0) q_draw(q, &sh, q_cylinder);
}

static void mgl_GLUPartialDisk(struct Interface *self, struct quadric *q, double inner, double outer, int32_t slices, int32_t loops, double start, double sweep)
{
    const struct q_shape sh = { .a = outer, .b = inner, .c = start * M_PI_ / 180, .d = sweep * M_PI_ / 180,
                                .e = sweep >= 360 || sweep <= -360, .rows = loops, .columns = slices };

    (void)self;
    if (q && slices > 0 && loops > 0 && outer > 0) q_draw(q, &sh, q_disk);
}

static void mgl_GLUDisk(struct Interface *self, struct quadric *q, double inner, double outer, int32_t slices, int32_t loops)
{
    mgl_GLUPartialDisk(self, q, inner, outer, slices, loops, 0, 360);
}

/* ---- the tessellator: what its files need of a C library, and the entries of the interface ---- */

void *malloc(size_t bytes)
{
    uint32_t *m = some_memory(bytes + 8);

    if (!m) return 0;
    m[0] = bytes;
    return m + 2;
}
void free(void *memory) { if (memory) no_memory((uint32_t *)memory - 2); }
void *realloc(void *memory, size_t bytes)
{
    uint8_t *to = malloc(bytes);
    const uint32_t had = memory ? ((uint32_t *)memory)[-2] : 0;

    if (!to) return 0;
    for (uint32_t i = 0; i < had && i < bytes; i++) to[i] = ((uint8_t *)memory)[i];
    free(memory);
    return to;
}
double sqrt(double x) { return m_sqrt(x); }

void *gluNewTess(void);
void gluDeleteTess(void *tess);
void gluTessProperty(void *tess, uint32_t which, double value);
void gluGetTessProperty(void *tess, uint32_t which, double *value);
void gluTessNormal(void *tess, double x, double y, double z);
void gluTessCallback(void *tess, uint32_t which, void (*fn)(void));
void gluTessVertex(void *tess, double *coords, void *data);
void gluTessBeginPolygon(void *tess, void *data);
void gluTessBeginContour(void *tess);
void gluTessEndContour(void *tess);
void gluTessEndPolygon(void *tess);
void gluBeginPolygon(void *tess);
void gluNextContour(void *tess, uint32_t type);
void gluEndPolygon(void *tess);

static void *mgl_GLUNewTess(struct Interface *self) { (void)self; return gluNewTess(); }
static void mgl_GLUDeleteTess(struct Interface *self, void *tess) { (void)self; if (tess) gluDeleteTess(tess); }
static void mgl_GLUTessProperty(struct Interface *self, void *tess, uint32_t which, double value) { (void)self; gluTessProperty(tess, which, value); }
static void mgl_GLUGetTessProperty(struct Interface *self, void *tess, uint32_t which, double *value) { (void)self; gluGetTessProperty(tess, which, value); }
static void mgl_GLUTessNormal(struct Interface *self, void *tess, double x, double y, double z) { (void)self; gluTessNormal(tess, x, y, z); }
static void mgl_GLUTessCallback(struct Interface *self, void *tess, uint32_t which, void *fn) { (void)self; gluTessCallback(tess, which, fn); }
static void mgl_GLUTessVertex(struct Interface *self, void *tess, double *coords, void *data) { (void)self; gluTessVertex(tess, coords, data); }
static void mgl_GLUTessBeginPolygon(struct Interface *self, void *tess, void *data) { (void)self; gluTessBeginPolygon(tess, data); }
static void mgl_GLUTessBeginContour(struct Interface *self, void *tess) { (void)self; gluTessBeginContour(tess); }
static void mgl_GLUTessEndContour(struct Interface *self, void *tess) { (void)self; gluTessEndContour(tess); }
static void mgl_GLUTessEndPolygon(struct Interface *self, void *tess) { (void)self; gluTessEndPolygon(tess); }
static void mgl_GLUBeginPolygon(struct Interface *self, void *tess) { (void)self; gluBeginPolygon(tess); }
static void mgl_GLUNextContour(struct Interface *self, void *tess, uint32_t type) { (void)self; gluNextContour(tess, type); }
static void mgl_GLUEndPolygon(struct Interface *self, void *tess) { (void)self; gluEndPolygon(tess); }
