/* SPDX-License-Identifier: MPL-2.0 */
/*
    MGLTest: AmigaOS 4. The library with MiniGL's interfaces, used the way a program built for MiniGL uses it: opens
    minigl.library, creates a windowed context, clears, draws a triangle, shows it, and compares a pixel inside and
    one outside the triangle, both as OpenGL reads them back and as they are in the window. Prints PASS or FAIL.
    The functions are called by their place in the interfaces (minigl_index.h, made at build time).
    MGLTest F n / MGLTest N n: afterwards n more frames that are never shown or read back, with glFlush after each
    (F) or without (N): what a program does that draws and never asks for the picture.
    MGLTest D: the context is not windowed, and the pixels are looked at where they are seen: in the HDMI surface,
    through the firmware's register for that. Says whether the picture got there past the Amiga's window.
    MGLTest S: as D at 640 by 480, a size the graphics card has a screen mode for: the library opens a screen of
    its own and the picture fills HDMI; the pixels are looked for where that puts them.
*/
#include <exec/execbase.h>
#include <exec/libraries.h>
#include <exec/interfaces.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfx.h>
#include <graphics/modeid.h>
#include <utility/tagitem.h>
#include <interfaces/exec.h>
#include <interfaces/dos.h>
#include <interfaces/graphics.h>
#include <interfaces/intuition.h>
#include <stdint.h>
#include "minigl_index.h"

#define F(iface, index) (((APTR *)((char *)(iface) + sizeof(struct InterfaceData)))[index])
#define CALL(result, index, types) ((result (*)types)F(gl, CTX_##index))

static void number(struct DOSIFace *d, uint32_t v)
{
    char text[12]; int n = 11;
    text[n] = 0;
    do text[--n] = '0' + v % 10, v /= 10; while (v);
    d->PutStr(d, text + n); d->PutStr(d, " ");
}

/* What the tessellator of GLU hands back is drawn as it comes */
static struct Interface *tess_gl;
static void tess_begin(uint32_t mode) { struct Interface *gl = tess_gl; CALL(void, GLBegin, (struct Interface *, uint32_t))(gl, mode); }
static void tess_vertex(void *data)
{
    struct Interface *gl = tess_gl;
    const double *v = data;

    CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, v[0], v[1], 0.0f, 1.0f);
}
static void tess_end(void) { struct Interface *gl = tess_gl; CALL(void, GLEnd, (struct Interface *))(gl); }

int _start(char *args, int length, struct ExecBase *sys)
{
    struct ExecIFace *e = (struct ExecIFace *)sys->MainInterface;
    struct Library *dos = e->OpenLibrary(e, "dos.library", 50), *gfx = e->OpenLibrary(e, "graphics.library", 54);
    struct Library *library = e->OpenLibrary(e, "minigl.library", 2);
    struct DOSIFace *d = dos ? (struct DOSIFace *)e->GetInterface(e, dos, "main", 1, 0) : 0;
    struct GraphicsIFace *g = gfx ? (struct GraphicsIFace *)e->GetInterface(e, gfx, "main", 1, 0) : 0;
    struct Interface *lib = library ? e->GetInterface(e, library, "main", 1, 0) : 0, *gl;
    const int whole = length > 0 && (args[0] == 'D' || args[0] == 'S');
    const int W = length > 0 && args[0] == 'S' ? 640 : 320, H = W * 3 / 4;
    /* R: the window is made half as large with a size gadget, shows one picture, and is then made W by H */
    const int resize = length > 0 && args[0] == 'R';
    /* P: the window is on a public screen of 640 by 480 in 32 bits made for it: another depth than the Workbench's,
       and a screen that HDMI shows in its middle, not from its corner */
    const int pub = length > 0 && args[0] == 'P';
    static struct TagItem best[] = { { BIDTAG_NominalWidth, 640 }, { BIDTAG_NominalHeight, 480 }, { BIDTAG_Depth, 32 }, { TAG_END, 0 } };
    static struct TagItem screen[] = { { SA_DisplayID, 0 }, { SA_Width, 640 }, { SA_Height, 480 }, { SA_Depth, 32 }, { SA_Type, PUBLICSCREEN },
                                       { SA_PubName, (ULONG)"MGLTEST" }, { SA_Title, (ULONG)"MGLTest" }, { TAG_END, 0 } };
    struct Library *in = e->OpenLibrary(e, "intuition.library", 50);
    struct IntuitionIFace *i = in ? (struct IntuitionIFace *)e->GetInterface(e, in, "main", 1, 0) : 0;
    struct Screen *own = 0;
    const struct TagItem tags[] = { { TAG_USER + 1, resize ? W / 2 : W }, { TAG_USER + 2, resize ? H / 2 : H }, { TAG_USER + 5, !whole },
                                    { TAG_USER + 16, resize }, { TAG_END, 0 } };
    volatile uint32_t *port = (volatile uint32_t *)0x00f70400;      /* the firmware's monitor port */
    uint8_t read[2][4] = { { 0 } }, seen[2][4] = { { 0 } };
    static uint8_t fan[4];
    uint32_t hdmi[2] = { 0, 0 };
    struct Window *w;
    int ok, second;
    (void)args; (void)length;

    if (!d || !g || !i) return 20;
    if (!lib) { d->PutStr(d, "MGLTest: no minigl.library\n"); return 20; }
    d->PutStr(d, (CONST_STRPTR)library->lib_IdString);
    if (pub) {
        static const uint16_t size[] = { 640, 480, 800, 600, 1024, 768, 1280, 720, 1920, 1080 };

        for (int k = 0; k < 10 && !own; k++) {      /* the smallest screen there is with 32 bits to a pixel */
            best[0].ti_Data = screen[1].ti_Data = size[k & ~1], best[1].ti_Data = screen[2].ti_Data = size[k | 1];
            best[2].ti_Data = screen[3].ti_Data = k & 1 ? 24 : 32;
            screen[0].ti_Data = g->BestModeIDA(g, best);
            own = screen[0].ti_Data != INVALID_ID ? i->OpenScreenTagList(i, 0, screen) : 0;
            if (own && g->GetBitMapAttr(g, own->RastPort.BitMap, BMA_DEPTH) < 24) {
                i->CloseScreen(i, own);
                own = 0;
            }
        }
        if (!own) { d->PutStr(d, "\nMGLTest: no screen with 32 bits to a pixel in the card's modes: nothing tested\n"); return 5; }
        i->PubScreenStatus(i, own, 0);
        i->SetDefaultPubScreen(i, "MGLTEST");
        d->PutStr(d, "\na public screen, its size and depth: "); number(d, own->Width); number(d, own->Height);
        number(d, g->GetBitMapAttr(g, own->RastPort.BitMap, BMA_DEPTH));
    }
    gl = ((struct Interface *(*)(struct Interface *, const struct TagItem *))F(lib, LIB_CreateContext))(lib, tags);
    /* one context at a time: a second one is refused, not half made */
    {
        struct Interface *other = gl ? ((struct Interface *(*)(struct Interface *, const struct TagItem *))F(lib, LIB_CreateContext))(lib, tags) : 0;

        second = other != 0;        /* the original MiniGL gives one: taken down again, or the program never ends */
        if (other) ((void (*)(struct Interface *))F(other, CTX_DeleteContext))(other);
    }
    if (own) i->SetDefaultPubScreen(i, 0);
    if (!gl) { if (own) i->CloseScreen(i, own); d->PutStr(d, "FAIL no context\n"); return 10; }
    w = CALL(struct Window *, GetWindowHandle, (struct Interface *))(gl);
    if (length > 0 && args[0] == 'A') {     /* A: what the library does itself for arrays, and the calls that came with them */
        static const float both[5][6] = { { 1, 0, 0, 9, 9, 9 },     /* GL_C3F_V3F; the first is not used */
            { 0, 1, 0, -1, -1, 0 }, { 0, 1, 0, 1, -1, 0 }, { 0, 1, 0, 1, 1, 0 }, { 0, 1, 0, -1, 1, 0 } };
        static const uint16_t quad[4] = { 1, 2, 3, 4 }, low[4] = { 0, 1, 2, 3 };
        static const int32_t most[4] = { 0x7fffffff, 0, 0, 0x7fffffff };
        static const double plane[4] = { 0, 1, 0, 0.5 };
        static uint8_t stipple[128], row[16], got[16], green[4 * 4 * 4], two[2];
        static uint32_t hits[16];
        uint8_t px[4] = { 0, 0, 0, 0 };
        uint32_t name[2] = { 0, 0 }, lists;
        int32_t size = 0, wide = 0;
        float f[4] = { 0, 0, 0, 0 };
        double back[4] = { 0, 0, 0, 0 };
        const void *where = 0;
        int all = 1, t, same = 1;
        typedef struct Interface *I;
#define SAY(what, cond) (t = (cond), all &= t, d->PutStr(d, "\n" what ": "), d->PutStr(d, t ? "ok" : "FAIL"))
#define GREEN (CALL(void, GLReadPixels, (I, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, void *))(gl, W / 2, H / 2, 1, 1, 0x1908, 0x1401, px), px[0] == 0 && px[1] == 255 && px[2] == 0)
#define CLEAR CALL(void, GLClear, (I, uint32_t))(gl, 0x4000)
#define QUAD do { CALL(void, GLBegin, (I, uint32_t))(gl, 7); \
        for (int k = 1; k <= 4; k++) CALL(void, GLVertex4f, (I, float, float, float, float))(gl, both[k][3], both[k][4], 0.0f, 1.0f); \
        CALL(void, GLEnd, (I))(gl); } while (0)

        CALL(void, GLClearColor, (I, float, float, float, float))(gl, 0.0f, 0.0f, 0.0f, 1.0f);
        CLEAR;
        CALL(void, GLInterleavedArrays, (I, uint32_t, int32_t, const void *))(gl, 0x2A24, 0, both);
        CALL(void, GLGetPointerv, (I, uint32_t, const void **))(gl, 0x808E, &where);
        SAY("glInterleavedArrays, glGetPointerv", where == (const void *)&both[0][3]);
        CALL(void, GLBegin, (I, uint32_t))(gl, 7);
        for (int k = 1; k <= 4; k++) CALL(void, GLArrayElement, (I, int32_t))(gl, k);
        CALL(void, GLEnd, (I))(gl);
        SAY("glArrayElement", GREEN);

        CLEAR;
        CALL(void, GLPushClientAttrib, (I, uint32_t))(gl, 2);
        CALL(void, GLDisableClientState, (I, uint32_t))(gl, 0x8074);
        CALL(void, GLPopClientAttrib, (I))(gl);
        CALL(void, GLDrawElementsBaseVertex, (I, uint32_t, int32_t, uint32_t, const void *, int32_t))(gl, 7, 4, 0x1403, low, 1);
        SAY("glPopClientAttrib, glDrawElementsBaseVertex", GREEN);

        CLEAR;
        CALL(void, GLGenBuffers, (I, int32_t, uint32_t *))(gl, 2, name);
        CALL(void, GLBindBuffer, (I, uint32_t, uint32_t))(gl, 0x8892, name[0]);
        CALL(void, GLBufferData, (I, uint32_t, int32_t, const void *, uint32_t))(gl, 0x8892, sizeof(both), 0, 0x88E4);
        CALL(void, GLBufferSubData, (I, uint32_t, int32_t, int32_t, const void *))(gl, 0x8892, 0, sizeof(both), both);
        CALL(void, GLInterleavedArrays, (I, uint32_t, int32_t, const void *))(gl, 0x2A24, 0, 0);
        CALL(void, GLBindBuffer, (I, uint32_t, uint32_t))(gl, 0x8892, 0);
        CALL(void, GLBindBuffer, (I, uint32_t, uint32_t))(gl, 0x8893, name[1]);
        CALL(void, GLBufferData, (I, uint32_t, int32_t, const void *, uint32_t))(gl, 0x8893, sizeof(quad), quad, 0x88E4);
        CALL(void, GLGetBufferParameteriv, (I, uint32_t, uint32_t, int32_t *))(gl, 0x8893, 0x8764, &size);
        CALL(void, GLDrawElements, (I, uint32_t, int32_t, uint32_t, const void *))(gl, 7, 4, 0x1403, 0);
        SAY("buffer objects", name[0] && name[1] && name[0] != name[1] && size == sizeof(quad) && GREEN);
        CALL(void, GLDeleteBuffers, (I, int32_t, const uint32_t *))(gl, 2, name);
        CALL(void, GLDisableClientState, (I, uint32_t))(gl, 0x8074);
        CALL(void, GLDisableClientState, (I, uint32_t))(gl, 0x8076);

        CLEAR;
        lists = CALL(uint32_t, GLGenLists, (I, int32_t))(gl, 2);
        CALL(void, GLNewList, (I, uint32_t, uint32_t))(gl, lists, 0x1300);
        CALL(void, GLColor4f, (I, float, float, float, float))(gl, 0.0f, 1.0f, 0.0f, 1.0f);
        CALL(void, GLEndList, (I))(gl);
        CALL(void, GLNewList, (I, uint32_t, uint32_t))(gl, lists + 1, 0x1300);
        QUAD;
        CALL(void, GLEndList, (I))(gl);
        CALL(void, GLColor4f, (I, float, float, float, float))(gl, 1.0f, 0.0f, 0.0f, 1.0f);
        two[0] = lists, two[1] = lists + 1;
        CALL(void, GLCallLists, (I, int32_t, uint32_t, const void *))(gl, 2, 0x1401, two);
        SAY("glCallLists", lists && GREEN);

        CALL(void, GLLightiv, (I, uint32_t, uint32_t, const int32_t *))(gl, 0x4000, 0x1201, most);
        CALL(void, GLGetLightfv, (I, uint32_t, uint32_t, float *))(gl, 0x4000, 0x1201, f);
        SAY("glLightiv, glGetLightfv", f[0] > 0.99f && f[1] < 0.01f && f[3] > 0.99f);
        CALL(void, GLClipPlane, (I, uint32_t, const double *))(gl, 0x3000, plane);
        CALL(void, GLGetClipPlane, (I, uint32_t, double *))(gl, 0x3000, back);
        SAY("glGetClipPlane", back[1] == 1 && back[3] == 0.5);

        for (int k = 0; k < 16; k++) row[k] = 16 * k + 3;
        CALL(void, GLTexImage1D, (I, uint32_t, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, const void *))(gl, 0x0DE0, 0, 0x1908, 4, 0, 0x1908, 0x1401, row);
        CALL(void, GLGetTexImage, (I, uint32_t, int32_t, uint32_t, uint32_t, void *))(gl, 0x0DE0, 0, 0x1908, 0x1401, got);
        CALL(void, GLGetTexLevelParameteriv, (I, uint32_t, int32_t, uint32_t, int32_t *))(gl, 0x0DE0, 0, 0x1000, &wide);
        for (int k = 0; k < 16; k++) same &= got[k] == row[k];
        SAY("glTexImage1D, glGetTexImage, glGetTexLevelParameteriv", same && wide == 4);

        CALL(void, GLSelectBuffer, (I, int32_t, uint32_t *))(gl, 16, hits);
        CALL(int32_t, GLRenderMode, (I, uint32_t))(gl, 0x1C02);
        CALL(void, GLInitNames, (I))(gl);
        CALL(void, GLPushName, (I, uint32_t))(gl, 7);
        QUAD;
        SAY("selection: one hit, with its name", CALL(int32_t, GLRenderMode, (I, uint32_t))(gl, 0x1C00) == 1 && hits[0] == 1 && hits[3] == 7);

        CLEAR;
        for (int k = 0; k < 64; k++) green[k] = k % 4 == 1 || k % 4 == 3 ? 255 : 0;
        CALL(void, GLRasterPos4f, (I, float, float, float, float))(gl, -1.0f, -1.0f, 0.0f, 1.0f);
        CALL(void, GLDrawPixels, (I, int32_t, int32_t, uint32_t, uint32_t, const void *))(gl, 4, 4, 0x1908, 0x1401, green);
        CALL(void, GLReadPixels, (I, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, void *))(gl, 1, 1, 1, 1, 0x1908, 0x1401, px);
        SAY("glRasterPos4f, glDrawPixels", px[0] == 0 && px[1] == 255 && px[2] == 0);

        CLEAR;
        for (int k = 0; k < 128; k++) stipple[k] = 0xff;
        CALL(void, GLPolygonStipple, (I, const uint8_t *))(gl, stipple);
        CALL(void, SetState, (I, uint32_t, uint32_t))(gl, 0x0B42, 1);
        CALL(void, GLColor4f, (I, float, float, float, float))(gl, 0.0f, 1.0f, 0.0f, 1.0f);
        QUAD;
        CALL(void, SetState, (I, uint32_t, uint32_t))(gl, 0x0B42, 0);
        SAY("glPolygonStipple", GREEN);
        CALL(void, GLBitmap, (I, int32_t, int32_t, float, float, float, float, const uint8_t *))(gl, 8, 2, 0.0f, 0.0f, 8.0f, 0.0f, stipple);
        {   /* GLU: a sphere and a disk in the middle of the picture, a point through the matrices and back */
            static const double one[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
            const int32_t view[4] = { 0, 0, W, H };
            double x = 0, y = 0, z = 0;
            void *q = CALL(void *, GLUNewQuadric, (I))(gl);
            const uint8_t *text = CALL(const uint8_t *, GLUErrorString, (I, uint32_t))(gl, 0x0501);

            CLEAR;
            CALL(void, GLUSphere, (I, void *, double, int32_t, int32_t))(gl, q, 0.5, 16, 8);
            SAY("gluSphere", q && GREEN);
            CLEAR;
            CALL(void, GLUQuadricOrientation, (I, void *, uint32_t))(gl, q, 100021);
            CALL(void, GLUDisk, (I, void *, double, double, int32_t, int32_t))(gl, q, 0.0, 0.5, 12, 2);
            SAY("gluDisk", GREEN);
            CALL(void, GLUDeleteQuadric, (I, void *))(gl, q);
            t = CALL(uint32_t, GLUProject, (I, double, double, double, const double *, const double *, const int32_t *, double *, double *, double *))(gl, 0.5, -0.5, 0.0, one, one, view, &x, &y, &z);
            SAY("gluProject", t && x == W * 0.75 && y == H * 0.25 && z == 0.5);
            t = CALL(uint32_t, GLUUnProject, (I, double, double, double, const double *, const double *, const int32_t *, double *, double *, double *))(gl, W * 0.75, H * 0.25, 0.5, one, one, view, &x, &y, &z);
            SAY("gluUnProject", t && x == 0.5 && y == -0.5 && z == 0.0);
            SAY("gluErrorString", text && text[0] == 'i');
            {   /* the tessellator: a square with a square hole; the hole stays as cleared, the rest is drawn */
                static double ring[8][3] = { { -0.8, -0.8, 0 }, { 0.8, -0.8, 0 }, { 0.8, 0.8, 0 }, { -0.8, 0.8, 0 },
                                             { -0.4, -0.4, 0 }, { -0.4, 0.4, 0 }, { 0.4, 0.4, 0 }, { 0.4, -0.4, 0 } };
                void *ts = CALL(void *, GLUNewTess, (I))(gl);
                int hole, rest;

                tess_gl = gl;
                CALL(void, GLUTessCallback, (I, void *, uint32_t, void *))(gl, ts, 100100, tess_begin);
                CALL(void, GLUTessCallback, (I, void *, uint32_t, void *))(gl, ts, 100101, tess_vertex);
                CALL(void, GLUTessCallback, (I, void *, uint32_t, void *))(gl, ts, 100102, tess_end);
                CLEAR;
                CALL(void, GLUTessBeginPolygon, (I, void *, void *))(gl, ts, 0);
                for (int k = 0; k < 8; k++) {
                    if (k % 4 == 0) CALL(void, GLUTessBeginContour, (I, void *))(gl, ts);
                    CALL(void, GLUTessVertex, (I, void *, double *, void *))(gl, ts, ring[k], ring[k]);
                    if (k % 4 == 3) CALL(void, GLUTessEndContour, (I, void *))(gl, ts);
                }
                CALL(void, GLUTessEndPolygon, (I, void *))(gl, ts);
                CALL(void, GLUDeleteTess, (I, void *))(gl, ts);
                hole = !GREEN;
                CALL(void, GLReadPixels, (I, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, void *))(gl, W / 2 + 3 * W / 10, H / 2, 1, 1, 0x1908, 0x1401, px);
                rest = px[0] == 0 && px[1] == 255 && px[2] == 0;
                SAY("gluTess: a square with a hole", ts && hole && rest);
            }
        }
        SAY("no OpenGL error", CALL(uint32_t, GLGetError, (I))(gl) == 0);
        CALL(void, SwitchDisplay, (I))(gl);
        d->Delay(d, 25);
        CALL(void, DeleteContext, (I))(gl);
        d->PutStr(d, all ? "\nPASS arrays and the calls that came with them\n" : "\nFAIL\n");
        return all ? 0 : 10;
    }
    if (resize) {
        CALL(void, GLClearColor, (struct Interface *, float, float, float, float))(gl, 1.0f, 0.0f, 0.0f, 1.0f);
        CALL(void, GLClear, (struct Interface *, uint32_t))(gl, 0x4100);
        CALL(void, SwitchDisplay, (struct Interface *))(gl);
        i->ChangeWindowBox(i, w, w->LeftEdge, w->TopEdge, W + w->BorderLeft + w->BorderRight, H + w->BorderTop + w->BorderBottom);
        for (int n = 0; n < 50 && w->Width != W + w->BorderLeft + w->BorderRight; n++)
            d->Delay(d, 2);
        CALL(void, ResizeContext, (struct Interface *, int32_t, int32_t))(gl, W, H);
        d->PutStr(d, "\nthe window after its resize: "); number(d, w->Width - w->BorderLeft - w->BorderRight); number(d, w->Height - w->BorderTop - w->BorderBottom);
    }

    CALL(void, GLClearColor, (struct Interface *, float, float, float, float))(gl, 0.0f, 0.0f, 0.25f, 1.0f);
    CALL(void, GLClear, (struct Interface *, uint32_t))(gl, 0x4100);
    /* two of MiniGL's flat fans (places in pixels from the upper left corner), then the triangle in the default view:
       the server has to put the program's matrices back in between */
    CALL(void, GLColor4f, (struct Interface *, float, float, float, float))(gl, 0.0f, 1.0f, 0.0f, 1.0f);
    for (int i = 0; i < 2; i++) {
        const float x = 2.0f + 12.0f * i;

        CALL(void, GLBegin, (struct Interface *, uint32_t))(gl, 0x10003);
        CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, x, 2.0f, 0.0f, 1.0f);
        CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, x + 10.0f, 2.0f, 0.0f, 1.0f);
        CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, x + 10.0f, 12.0f, 0.0f, 1.0f);
        CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, x, 12.0f, 0.0f, 1.0f);
        CALL(void, GLEnd, (struct Interface *))(gl);
    }
    CALL(void, GLBegin, (struct Interface *, uint32_t))(gl, 4);         /* GL_TRIANGLES; the default view is -1..1 */
    CALL(void, GLColor4f, (struct Interface *, float, float, float, float))(gl, 1.0f, 0.5f, 0.0f, 1.0f);
    CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, -0.5f, -0.9f, 0.0f, 1.0f);
    CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, 0.5f, -0.9f, 0.0f, 1.0f);
    CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, 0.0f, 0.1f, 0.0f, 1.0f);
    CALL(void, GLEnd, (struct Interface *))(gl);
    /* the triangle is in the lower half: inside at a quarter of the height from the bottom, outside near the top */
    CALL(void, GLReadPixels, (struct Interface *, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, void *))(gl, W / 2, H / 4, 1, 1, 0x1908, 0x1401, read[0]);
    CALL(void, GLReadPixels, (struct Interface *, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, void *))(gl, W / 2, H - 10, 1, 1, 0x1908, 0x1401, read[1]);
    CALL(void, GLReadPixels, (struct Interface *, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, void *))(gl, 19, H - 1 - 7, 1, 1, 0x1908, 0x1401, fan);
    CALL(void, SwitchDisplay, (struct Interface *))(gl);
    g->ReadPixelArray(g, w->RPort, w->BorderLeft + W / 2, w->BorderTop + H - H / 4, seen[0], 0, 0, 4, PIXF_R8G8B8A8, 1, 1);
    g->ReadPixelArray(g, w->RPort, w->BorderLeft + W / 2, w->BorderTop + 10, seen[1], 0, 0, 4, PIXF_R8G8B8A8, 1, 1);
    d->PutStr(d, "read back, inside and outside: "); for (int i = 0; i < 8; i++) number(d, read[i / 4][i % 4]);
    d->PutStr(d, "\nin the window, inside and outside: "); for (int i = 0; i < 8; i++) number(d, seen[i / 4][i % 4]);
    d->PutStr(d, "\nin the second flat fan: "); for (int i = 0; i < 3; i++) number(d, fan[i]);
    d->PutStr(d, "\nOpenGL error: "); number(d, CALL(uint32_t, GLGetError, (struct Interface *))(gl));
    if (port[59]) {     /* this firmware shows pictures itself: they are looked at where they are seen */
        /* glGetError above waited for the server, so the picture has been shown; a copied one is seen a refresh later */
        const int same = seen[0][0] >= 247 && seen[0][2] <= 8 && seen[1][0] <= 8 && seen[1][2] >= 56;

        d->Delay(d, 5);
        uint32_t x = w->LeftEdge + w->BorderLeft + W / 2, y[2] = { w->TopEdge + w->BorderTop + H - H / 4, w->TopEdge + w->BorderTop + 10 };
        const uint32_t wide = port[59] >> 16, high = port[59] & 0xffff;

        if (w->WScreen->Width == W && wide && high) {   /* a screen of the library's own: the picture fills HDMI */
            const uint32_t tall = wide * H <= high * W ? wide * H / W : high, broad = tall * W / H;

            d->PutStr(d, "\na screen of its own, the picture on HDMI is "); number(d, broad); number(d, tall);
            x = (wide - broad) / 2 + broad / 2;
            for (int k = 0; k < 2; k++)
                y[k] = (high - tall) / 2 + y[k] * tall / H;
        } else if (wide > (uint32_t)w->WScreen->Width && high > (uint32_t)w->WScreen->Height) {  /* a smaller screen is in HDMI's middle */
            x += (wide - w->WScreen->Width) / 2;
            y[0] += (high - w->WScreen->Height) / 2, y[1] += (high - w->WScreen->Height) / 2;
        }
        port[60] = x << 16 | y[0]; hdmi[0] = port[60];
        port[60] = x << 16 | y[1]; hdmi[1] = port[60];
        d->PutStr(d, "\nthe HDMI surface, and where it is looked at: "); number(d, wide); number(d, high); number(d, x); number(d, y[0]); number(d, y[1]);
        d->PutStr(d, "on a screen as wide as "); number(d, w->WScreen->Width);
        d->PutStr(d, "\non HDMI, inside and outside: ");
        for (int k = 0; k < 6; k++) number(d, hdmi[k / 3] >> (16 - 8 * (k % 3)) & 255);
        d->PutStr(d, same ? "\nthe Amiga copied the picture into its window" : "\nthe picture went to the screen past the Amiga's window");
        for (int k = 0; k < 2; k++)     /* judged below as the window's pixels are */
            seen[k][0] = hdmi[k] >> 16, seen[k][1] = hdmi[k] >> 8, seen[k][2] = hdmi[k];
    }
    if (length > 2 && args[0] == 'W') {     /* W n: the context stays for n seconds with nothing asked of it */
        uint32_t seconds = 0;
        for (int i = 2; i < length && args[i] >= '0' && args[i] <= '9'; i++) seconds = seconds * 10 + args[i] - '0';
        d->Delay(d, seconds * 50);
    }
    if (length > 2 && (args[0] == 'F' || args[0] == 'N')) {
        uint32_t frames = 0;
        for (int i = 2; i < length && args[i] >= '0' && args[i] <= '9'; i++) frames = frames * 10 + args[i] - '0';
        for (uint32_t f = 0; f < frames; f++) {
            CALL(void, GLClear, (struct Interface *, uint32_t))(gl, 0x4100);
            CALL(void, GLBegin, (struct Interface *, uint32_t))(gl, 4);
            CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, -0.5f, -0.9f, 0.0f, 1.0f);
            CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, 0.5f, -0.9f, 0.0f, 1.0f);
            CALL(void, GLVertex4f, (struct Interface *, float, float, float, float))(gl, 0.0f, 0.1f, 0.0f, 1.0f);
            CALL(void, GLEnd, (struct Interface *))(gl);
            if (args[0] == 'F') CALL(void, GLFlush, (struct Interface *))(gl);
        }
        d->PutStr(d, "\nframes not shown: "); number(d, frames);
    }
    d->Delay(d, 50);
    CALL(void, DeleteContext, (struct Interface *))(gl);
    if (own) i->CloseScreen(i, own);

    /* the window may hold 5-6-5 pixels: the low bits are not compared */
    if (second) d->PutStr(d, "\na second context was given");
    ok = !second && fan[0] == 0 && fan[1] == 255 && fan[2] == 0 && read[0][0] == 255 && read[0][1] >= 126 && read[0][1] <= 130 && read[0][2] == 0 && read[1][0] == 0 && read[1][2] >= 62 && read[1][2] <= 66
      && seen[0][0] >= 247 && seen[0][1] >= 122 && seen[0][1] <= 134 && seen[0][2] <= 8 && seen[1][0] <= 8 && seen[1][2] >= 56 && seen[1][2] <= 72;
    d->PutStr(d, ok ? "\nPASS a program drew through minigl.library\n" : "\nFAIL\n");
    return ok ? 0 : 10;
}
