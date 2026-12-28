/* SPDX-License-Identifier: MPL-2.0 */
/*
    minigl.library for AmigaOS 4 with the interfaces of MiniGL 2.x, so that programs built for MiniGL run unchanged:
    the OpenGL calls go into a ring (client.h) and Mesa draws them on the ARM with the Pi's GPU (server.c under the
    firmware's user host). None of MiniGL's code or headers is in here; the order of the functions comes from the
    MiniGL development files on the build machine (gen_minigl.py).

    Limit: one context at a time (one ring, one server), used by the task that made it (the timer it waits with
    answers to that task).
    Limit: the picture comes back as pixels (Present, in the screen's own format on the Pi's 16-bit screens) and
    goes into the window with WritePixelArray.
    Limit: a context that is not windowed gets a window without borders on the Workbench screen, not a screen of its
    own; a window is not resized. A context on a bitmap gets the picture copied into the bitmap when the program
    unlocks the display, flushes or finishes.
    Limit: a function that is not there reports its name once through IExec->DebugPrintF and returns 0.
*/
#include <exec/exec.h>
#include <exec/interfaces.h>
#include <exec/resident.h>
#include <exec/exectags.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <graphics/modeid.h>
#include <graphics/gfx.h>
#include <utility/tagitem.h>
#include <interfaces/exec.h>
#include <interfaces/dos.h>
#include <interfaces/intuition.h>
#include <interfaces/graphics.h>
#include <interfaces/layers.h>
#include <graphics/layers.h>
#include <graphics/clip.h>
#include <devices/timer.h>
#include <stdint.h>

void *memcpy(void *to, const void *from, unsigned long n) { char *t = to; const char *f = from; while (n--) *t++ = *f++; return to; }
void *memset(void *to, int c, unsigned long n) { char *t = to; while (n--) *t++ = c; return to; }

/* While the library waits for the server: it gives the processor to other tasks, and stops waiting for a server
   that is gone (wait_a_little() below). */
static void wait_a_little(void);
static int server_gone;
#define gw_pause() wait_a_little()
#define gw_gone() server_gone
static void *some_memory(uint32_t bytes);
static void no_memory(void *memory);
#define gw_alloc(bytes) some_memory(bytes)
#define gw_free(memory) no_memory(memory)
#include "client.h"

#define NAME "minigl.library"
#define ID   "minigl.library 2.24 (26.12.2026) AmiPi603 GL: OpenGL through Mesa on the ARM\r\n"
#define RING_BYTES 0x200000u

struct base { struct Library library; };

static struct ExecIFace *sys;
static struct Library *library;
static struct DOSIFace *dos;
static struct IntuitionIFace *intuition;
static struct GraphicsIFace *graphics;
static struct LayersIFace *layers;
static volatile uint32_t *const port = (volatile uint32_t *)0x00f70400;     /* the firmware's monitor port */

/* For the buffer objects a program makes: the Amiga's own memory */
static void *some_memory(uint32_t bytes)
{
    static const struct TagItem any[] = { { AVT_Type, MEMF_SHARED }, { TAG_END, 0 } };

    return sys->AllocVecTagList(sys, bytes, any);
}
static void no_memory(void *memory) { sys->FreeVec(sys, memory); }

/* The one context */
static struct {
    struct gw g;
    struct Interface *interface;
    struct Window *window;      /* the picture goes here, */
    struct Screen *screen;      /* a screen of the library's own, for a context that is not windowed: the picture fills HDMI */
    struct RastPort bitmap;     /* or, without a window, into the program's bitmap */
    uint8_t *memory;
    uint32_t width, height;
    int open, front;            /* front: the program draws into the front buffer, so a flush has to show it */
    /* can: the firmware puts pictures on the screen itself (Show) and the Amiga copies nothing, as far as is known;
       proved: one such picture was taken; showing: the last picture went that way, its place is the firmware's */
    int can, proved, showing;
    uint32_t shows;             /* Show calls sent */
    uint32_t waited;            /* how many of them found the picture before not yet shown: the server was the slower one */
} cx;

/* A wait that lasts: a few hundred turns of the loop cost nothing, then the task sleeps 200 microseconds at a time,
   so that a program which draws faster than the GPU does not take the processor from everything else. Once the
   server is gone (it ended, or the firmware stopped it) nothing waits any more: the program goes on without a
   picture instead of standing still for ever. */
static struct MsgPort *timer_port;
static struct TimeRequest *timer;
static uint32_t runs;       /* the firmware's count of ended runs when ours began */

static void wait_a_little(void)
{
    static uint32_t turns;

    if (++turns & 511)
        return;
    if ((port[62] >> 8 & 255) != runs) {    /* the firmware counts the runs that have ended: ours has */
        server_gone = 1;
        return;
    }
    if (timer) {
        timer->Request.io_Command = TR_ADDREQUEST;
        timer->Time.Seconds = 0;
        timer->Time.Microseconds = 200;
        sys->DoIO(sys, &timer->Request);
    }
}

static void timer_close(void)
{
    if (timer) {
        sys->CloseDevice(sys, &timer->Request);
        sys->FreeSysObject(sys, ASOT_IOREQUEST, timer);
    }
    if (timer_port)
        sys->FreeSysObject(sys, ASOT_PORT, timer_port);
    timer = 0, timer_port = 0;
}

static void timer_open(void)
{
    struct TagItem tags[3] = { { ASOIOR_Size, sizeof(struct TimeRequest) }, { ASOIOR_ReplyPort, 0 }, { TAG_END, 0 } };

    timer_port = sys->AllocSysObject(sys, ASOT_PORT, 0);
    tags[1].ti_Data = (ULONG)timer_port;
    timer = timer_port ? sys->AllocSysObject(sys, ASOT_IOREQUEST, tags) : 0;
    if (timer && sys->OpenDevice(sys, "timer.device", UNIT_MICROHZ, &timer->Request, 0)) {
        sys->FreeSysObject(sys, ASOT_IOREQUEST, timer);
        timer = 0;
    }
    if (!timer)
        timer_close();      /* without it the waits spin, as before */
}

/* What went wrong or is not there: to the system's debug output, and with -DMINIGL_LOG=1 (minigl-log.library) to
   RAM:minigl.log as well, with the tags of every context asked for. */
static void say(const char *text)
{
    sys->DebugPrintF(sys, text);        /* as the format: the texts hold no %, and variable arguments would not arrive (see below) */
#if MINIGL_LOG
    if (dos) {
        const BPTR file = dos->Open(dos, "RAM:minigl.log", MODE_READWRITE);
        unsigned n = 0;

        while (text[n]) n++;
        if (file) { dos->ChangeFilePosition(dos, file, 0, OFFSET_END); dos->Write(dos, file, (APTR)text, n); dos->Close(dos, file); }
    }
#endif
}

#if MINIGL_LOG
static void say_tag(uint32_t tag, uint32_t data)
{
    char line[40] = "minigl: tag ";
    unsigned n = 12;

    for (int i = 28; i >= 0; i -= 4) line[n++] = "0123456789abcdef"[tag >> i & 15];
    line[n++] = ' ';
    for (int i = 28; i >= 0; i -= 4) line[n++] = "0123456789abcdef"[data >> i & 15];
    line[n++] = '\n', line[n] = 0;
    say(line);
}
#else
#define say_tag(tag, data) ((void)0)
#endif

/* ---- the context: a window, the ring, the server ---- */

static const struct TagItem *next_tag(const struct TagItem **at)
{
    for (const struct TagItem *t = *at; t; ) {
        switch (t->ti_Tag) {
        case TAG_END:    *at = 0; return 0;
        case TAG_IGNORE: t++; break;
        case TAG_MORE:   t = (const struct TagItem *)t->ti_Data; break;
        case TAG_SKIP:   t += 1 + t->ti_Data; break;
        default:         *at = t + 1; return t;
        }
    }
    return 0;
}

static void *interface_of(const char *name, uint32_t version, struct Library **base)
{
    *base = sys->OpenLibrary(sys, name, version);
    return *base ? sys->GetInterface(sys, *base, "main", 1, 0) : 0;
}

static void say_counts(void);

static void close_context(void)
{
    say_counts();
    if (server_gone)
        say("minigl (AmiPi603 GL): the server on the ARM was gone before the program ended\n");
    if (cx.open) {
        gw_Exit(&cx.g);
        for (int i = 0; i < 250 && (port[62] & 6); i++)     /* five seconds for the server to leave (or to start and leave) */
            dos->Delay(dos, 1);
    }
    for (unsigned i = 0; i < GW_BUFFERS; i++)       /* the program's buffer objects it did not delete */
        if (cx.g.buffer[i].data) {
            no_memory(cx.g.buffer[i].data);
            cx.g.buffer[i].data = 0;
        }
    if (cx.window)
        intuition->CloseWindow(intuition, cx.window);
    if (cx.screen)
        intuition->CloseScreen(intuition, cx.screen);
    if (cx.memory && !(port[62] & 6)) {     /* a server that stayed, or is still to start, writes there: then the memory stays too */
        sys->EndDMA(sys, cx.memory, RING_BYTES, 0);
        sys->FreeVec(sys, cx.memory);
    }
    timer_close();
    cx.window = 0, cx.screen = 0, cx.memory = 0, cx.open = 0, cx.front = 0, cx.bitmap.BitMap = 0, cx.can = 0, cx.proved = 0, cx.showing = 0;
}

#ifndef MINIGL_SCREEN
#define MINIGL_SCREEN 1 /* for comparing: 0 never a screen of the library's own; 2 one, but the picture is not made larger */
#endif
#ifndef MINIGL_SHOW
#define MINIGL_SHOW 3   /* 3: the picture goes to the screen the best way there is; 2: always copied by the Amiga;
                           0 and 1 leave steps of that way out, to measure them */
#endif

#if MINIGL_NULL
__asm__(".text\n.globl mgl_nothing\n.type mgl_nothing,@function\nmgl_nothing:\n    li 3,0\n    blr\n");
#endif

/* The tags of MGLCC_* as their numbers: TAG_USER + n */
enum { CC_WIDTH = 1, CC_HEIGHT, CC_OFFSET_X, CC_OFFSET_Y, CC_WINDOWED, CC_BITMAP, CC_CLOSE_GADGET = 14, CC_SIZE_GADGET = 16, CC_WINDOW_LEFT = 19, CC_WINDOW_TOP };

static __attribute__((used, noinline)) void *mgl_CreateContext(struct Interface *self, const struct TagItem *tags)
{
    static struct Library *b[4];
    uint32_t width = 640, height = 480, windowed = 0, close = 0, sizing = 0, left = 0, top = 0, placed = 0;
    struct BitMap *bitmap = 0;
    struct DMAEntry where[2];
    struct TagItem w[22], m[6], sc[10];
    int n = 0;

    (void)self;
    if (cx.open || cx.memory)
        return 0;
    if (port[0] != 0x41504d4e || (port[62] >> 24) != 'G' || !(port[62] & 1) || (port[62] & 6)) {
        say("minigl (AmiPi603 GL): no user-level host with a program in this firmware, or its program runs already\n");
        return 0;
    }
    if (!dos) dos = interface_of("dos.library", 50, &b[0]);
    if (!intuition) intuition = interface_of("intuition.library", 50, &b[1]);
    if (!graphics) graphics = interface_of("graphics.library", 54, &b[2]);
    if (!layers) layers = interface_of("layers.library", 50, &b[3]);
    if (!dos || !intuition || !graphics || !layers)
        return 0;
    for (const struct TagItem *t; (t = next_tag(&tags)); ) {
        say_tag(t->ti_Tag, t->ti_Data);
        switch (t->ti_Tag - TAG_USER) {
        case CC_WIDTH:        width = t->ti_Data; break;
        case CC_HEIGHT:       height = t->ti_Data; break;
        case CC_WINDOWED:     windowed = t->ti_Data; break;
        case CC_BITMAP:       bitmap = (struct BitMap *)t->ti_Data; break;
        case CC_CLOSE_GADGET: close = t->ti_Data; break;
        case CC_SIZE_GADGET:  sizing = t->ti_Data; break;
        case CC_OFFSET_X: case CC_WINDOW_LEFT: left = t->ti_Data, placed = 1; break;
        case CC_OFFSET_Y: case CC_WINDOW_TOP:  top = t->ti_Data, placed = 1; break;
        }
    }
    if (bitmap)
        width = graphics->GetBitMapAttr(graphics, bitmap, BMA_WIDTH), height = graphics->GetBitMapAttr(graphics, bitmap, BMA_HEIGHT);
    if (!width || !height || width > 4096 || height > 4096)
        return 0;

#define TAG(tag, data) (w[n].ti_Tag = (tag), w[n++].ti_Data = (ULONG)(data))
    TAG(WA_InnerWidth, width); TAG(WA_InnerHeight, height);
    TAG(WA_Activate, TRUE); TAG(WA_RMBTrap, TRUE); TAG(WA_ReportMouse, TRUE);
    TAG(WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_NEWSIZE);
    if (windowed) {
        TAG(WA_Title, "MiniGL"); TAG(WA_DragBar, TRUE); TAG(WA_DepthGadget, TRUE); TAG(WA_CloseGadget, close);
        TAG(WA_PubScreenName, 0);       /* the default public screen, said outright: without it the Workbench is taken */
        if (placed) { TAG(WA_Left, left); TAG(WA_Top, top); }
        if (sizing) { TAG(WA_SizeGadget, TRUE); TAG(WA_MinWidth, 64); TAG(WA_MinHeight, 64); TAG(WA_MaxWidth, ~0); TAG(WA_MaxHeight, ~0); }
    } else {
        /* Not windowed: a screen of the picture's size, if the graphics card has such a mode. The firmware then
           shows the picture as large as HDMI takes; what the Amiga has on that screen is never seen. Without such
           a mode: a window without a border on the Workbench, the picture as it is. */
        if (MINIGL_SHOW == 3 && MINIGL_SCREEN && !bitmap) {
            uint32_t mode;

            sc[0] = (struct TagItem){ BIDTAG_NominalWidth, width }; sc[1] = (struct TagItem){ BIDTAG_NominalHeight, height };
            sc[2] = (struct TagItem){ BIDTAG_Depth, 16 };           sc[3] = (struct TagItem){ TAG_END, 0 };
            mode = graphics->BestModeIDA(graphics, sc);
            sc[0] = (struct TagItem){ SA_DisplayID, mode };  sc[1] = (struct TagItem){ SA_Width, width };
            sc[2] = (struct TagItem){ SA_Height, height };   sc[3] = (struct TagItem){ SA_Depth, 16 };
            sc[4] = (struct TagItem){ SA_Quiet, TRUE };      sc[5] = (struct TagItem){ SA_ShowTitle, FALSE };
            sc[6] = (struct TagItem){ SA_Type, CUSTOMSCREEN }; sc[7] = (struct TagItem){ SA_Title, (ULONG)"MiniGL" };
            sc[8] = (struct TagItem){ TAG_END, 0 };
            if (mode != INVALID_ID)
                cx.screen = intuition->OpenScreenTagList(intuition, 0, sc);
            if (cx.screen && (cx.screen->Width != (int32_t)width || cx.screen->Height != (int32_t)height)) {
                intuition->CloseScreen(intuition, cx.screen);
                cx.screen = 0;
            }
        }
        TAG(WA_Borderless, TRUE); TAG(WA_Left, 0); TAG(WA_Top, 0);
        if (cx.screen) { TAG(WA_CustomScreen, cx.screen); TAG(WA_Backdrop, TRUE); }
    }
    TAG(TAG_END, 0);
#undef TAG
    if (bitmap) {
        graphics->InitRastPort(graphics, &cx.bitmap);
        cx.bitmap.BitMap = bitmap;
    } else
        cx.window = intuition->OpenWindowTagList(intuition, 0, w);

    m[0] = (struct TagItem){ AVT_Type, MEMF_SHARED }; m[1] = (struct TagItem){ AVT_Contiguous, TRUE };
    m[2] = (struct TagItem){ AVT_Lock, TRUE };        m[3] = (struct TagItem){ AVT_Alignment, 4096 };
    m[4] = (struct TagItem){ AVT_ClearWithValue, 0 }; m[5] = (struct TagItem){ TAG_END, 0 };
    cx.memory = cx.window || bitmap ? sys->AllocVecTagList(sys, RING_BYTES, m) : 0;
    if (cx.memory && sys->StartDMA(sys, cx.memory, RING_BYTES, 0) != 1) {       /* in one piece or not at all */
        sys->EndDMA(sys, cx.memory, RING_BYTES, 0);
        sys->FreeVec(sys, cx.memory);
        cx.memory = 0;
    }
    if (cx.memory) {
        sys->GetDMAList(sys, cx.memory, RING_BYTES, 0, where);
        port[61] = (uint32_t)where[0].PhysicalAddress;
        if (port[61] == (uint32_t)where[0].PhysicalAddress) {
            gw_open(&cx.g, cx.memory, RING_BYTES);
            runs = port[62] >> 8 & 255;
            port[62] = 0x474c524e;      /* "GLRN": the server starts and finds the ring */
            server_gone = 0;
            timer_open();
            cx.open = 1;
            if (gw_Init(&cx.g, width, height, cx.screen != 0 && MINIGL_SCREEN == 1) == 0) {
                cx.width = width, cx.height = height;
                cx.shows = 0, cx.waited = 0;
                cx.can = MINIGL_SHOW == 3 && cx.window != 0;    /* the first SwitchDisplay finds out */
                return cx.interface;
            }
        }
    }
    say("minigl (AmiPi603 GL): no window, no memory in one piece, or the server did not start\n");
    close_context();
    return 0;
}

/* A caller built for AmigaOS 4 puts the variable arguments in a row on its stack, from 8 above its stack pointer
   (linear varargs); the compiler this is built with does not know that convention, so: by hand. */
void *mgl_CreateContextTags(struct Interface *self, ...);
__asm__(".text\n.globl mgl_CreateContextTags\n.type mgl_CreateContextTags,@function\nmgl_CreateContextTags:\n"
        "    addi 4,1,8\n    b mgl_CreateContext\n");

static uint32_t mgl_GetSupportedScreenModes(struct Interface *self, void *callback) { (void)self; (void)callback; return 0; }
static uint32_t mgl_ScreenModeIsSupported(struct Interface *self, uint32_t width, uint32_t height, uint32_t depth)
{
    (void)self; (void)depth;
    return width && height && width <= 4096 && height <= 4096;
}

static void mgl_DeleteContext(struct Interface *self) { (void)self; close_context(); }

/* The program's window has another size (the program says so, after Intuition told it): the server makes its
   buffers anew, what the program made there stays. A screen of the library's own and a bitmap keep their size. */
static void mgl_ResizeContext(struct Interface *self, int32_t width, int32_t height)
{
    (void)self;
    if (!cx.open || !cx.window || cx.screen || width <= 0 || height <= 0 || width > 4096 || height > 4096 ||
        ((uint32_t)width == cx.width && (uint32_t)height == cx.height))
        return;
    if (gw_Init(&cx.g, width, height, 0) == 0)
        cx.width = width, cx.height = height;
}
static void *mgl_GetWindowHandle(struct Interface *self) { (void)self; return cx.window; }
static uint32_t mgl_LockDisplay(struct Interface *self) { (void)self; return 1; }
static void mgl_LockMode(struct Interface *self, uint32_t mode) { (void)self; (void)mode; }
static void mgl_EnableSync(struct Interface *self, uint32_t enable) { (void)self; (void)enable; }
static void mgl_MinTriArea(struct Interface *self, float area) { (void)self; (void)area; }
static void mgl_SetZOffset(struct Interface *self, float offset) { (void)self; (void)offset; }
static void mgl_GrabFocus(struct Interface *self, uint32_t grab) { (void)self; (void)grab; }
static void mgl_PinTexture(struct Interface *self, uint32_t texture) { (void)self; (void)texture; }
static void mgl_UnpinTexture(struct Interface *self, uint32_t texture) { (void)self; (void)texture; }
static void mgl_SetState(struct Interface *self, uint32_t cap, uint32_t state)
{
    (void)self;
    if (state) gw_Enable(&cx.g, cap); else gw_Disable(&cx.g, cap);
}

/* The finished picture into the window or the bitmap, as many rows at a time as the answer area holds */
/* Whether the picture's place on the screen is the program's alone, so that the firmware can show the picture there
   whatever the Amiga has in its own memory for it: the window's screen is the first one, and on a screen it shares
   the picture is within the screen and no other window lies over it. x, y: the place. */
static int place_free(int32_t *x, int32_t *y)
{
    struct Window *w = cx.window;
    struct Screen *s = w->WScreen;
    int free = 1;

    if (((struct IntuitionBase *)intuition->Data.LibBase)->FirstScreen != s)
        return 0;
    *x = w->LeftEdge + w->BorderLeft, *y = w->TopEdge + w->BorderTop;
    if (cx.screen)
        return 1;
    if (*x < 0 || *y < 0 || *x + (int32_t)cx.width > s->Width || *y + (int32_t)cx.height > s->Height)
        return 0;
    layers->LockLayerInfo(layers, &s->LayerInfo);
    for (struct Layer *l = s->LayerInfo.top_layer; l && l != w->WLayer; l = l->back)
        if (l->bounds.MinX < *x + (int32_t)cx.width && l->bounds.MaxX >= *x &&
            l->bounds.MinY < *y + (int32_t)cx.height && l->bounds.MaxY >= *y) {
            free = 0;
            break;
        }
    layers->UnlockLayerInfo(layers, &s->LayerInfo);
    return free;
}

static void mgl_SwitchDisplay(struct Interface *self)
{
    struct RastPort *to = cx.window ? cx.window->RPort : &cx.bitmap;
    /* a 16-bit screen of the Pi's kind gets its own pixels: half the bytes, and nothing to convert on the PPC */
    const uint32_t kind = graphics->GetBitMapAttr(graphics, to->BitMap, BMA_PIXELFORMAT) == PIXF_R5G6B5PC, pixel = kind ? 2 : 4;
    const uint32_t most = cx.g.answer_size / (cx.width * pixel);
    const uint32_t x = cx.window ? cx.window->BorderLeft : 0, y = cx.window ? cx.window->BorderTop : 0;

    (void)self;
    if (!cx.open || !most)
        return;
#if MINIGL_NULL
    /* For measuring what the calls cost on the PPC alone: once the file RAM:mglnull is there the server is sent
       away, and every call from then on is written into the ring for nobody (nothing waits, nothing is drawn). */
    {
        static uint32_t turns;

        if (!server_gone && !(++turns & 63)) {
            BPTR lock = dos->Lock(dos, "RAM:mglnull", SHARED_LOCK);

            if (lock) {
                dos->UnLock(dos, lock);
                gw_Exit(&cx.g);
                gw_wait(&cx.g);
                server_gone = 1;
                say("minigl: the server is sent away, calls go nowhere from here\n");
            }
        }
        /* and with RAM:mglnull2 the calls themselves do nothing: what is left is the program */
        if (server_gone && !(turns & 63)) {
            BPTR lock = dos->Lock(dos, "RAM:mglnull2", SHARED_LOCK);
            APTR *vector = (APTR *)((char *)cx.interface + sizeof(struct InterfaceData));
            extern void mgl_nothing(void);

            if (lock) {
                dos->UnLock(dos, lock);
                for (int i = 4; i < 263; i++)
                    if (i != 5 && i != 12)      /* DeleteContext and SwitchDisplay stay */
                        vector[i] = (APTR)mgl_nothing;
                say("minigl: the calls do nothing from here\n");
            }
        }
        turns += server_gone;
        if (server_gone)
            return;
    }
#endif
    if (cx.can) {
        int32_t px = 0, py = 0;
        const int free = place_free(&px, &py);

        if (cx.showing) {
            /* The Amiga goes on with the next picture while the server ends this one, and no further: one picture
               ahead, so that what is seen is never older than that. */
            if (GW_W(__atomic_load_n(&cx.g.ring->shown, __ATOMIC_ACQUIRE)) != cx.shows)
                cx.waited++;
            while (GW_W(__atomic_load_n(&cx.g.ring->shown, __ATOMIC_ACQUIRE)) != cx.shows && !gw_gone())
                gw_pause();
            if (GW_W(cx.g.ring->direct) != 1)   /* the firmware did not take the last one: the Amiga copies from here on */
                cx.can = cx.showing = 0;
        }
        if (cx.can && free) {
            gw_Show(&cx.g, px, py, cx.screen != 0);
            cx.shows++;
            cx.showing = 1;
            if (cx.proved)
                return;
            gw_wait(&cx.g);     /* the first one: did the firmware take it? */
            cx.proved = 1;
            if (GW_W(cx.g.ring->direct) == 1)
                return;
            cx.can = cx.showing = 0;
        } else if (cx.can) {
            if (cx.showing)     /* the place is no longer the picture's alone: the firmware lets go of it */
                gw_Show(&cx.g, 0, 0, 2), cx.shows++;
            cx.showing = 0;
            if (cx.screen) {    /* its own screen is behind another: nothing to show; held to the server's pace */
                gw_Finish(&cx.g);
                return;
            }
        }
    }
#if MINIGL_SHOW == 0    /* for measuring: the picture is drawn to the end and stays on the ARM */
    gw_Finish(&cx.g);
    return;
#endif
    for (uint32_t top = 0, rows; top < cx.height; top += rows) {
        rows = cx.height - top < most ? cx.height - top : most;
        gw_Present(&cx.g, top, rows, kind);
        if (MINIGL_SHOW == 1)   /* for measuring: it comes back and is not copied to the screen */
            continue;
        graphics->WritePixelArray(graphics, (uint8 *)cx.g.answer, 0, 0, cx.width * pixel, kind ? PIXF_R5G6B5PC : PIXF_R8G8B8A8, to, x, y + top, cx.width, rows);
    }
}

/* There is one picture on the ARM, not a front and a back one: what a program draws "into the front buffer" or into
   its bitmap is seen when it says it is done with it. */
static void shown(void) { if (cx.front || !cx.window) mgl_SwitchDisplay(0); }
static void mgl_UnlockDisplay(struct Interface *self) { (void)self; if (!cx.window) shown(); }
static void mgl_GLFlush(struct Interface *self) { (void)self; gw_Flush(&cx.g); shown(); }
static void mgl_GLFinish(struct Interface *self) { (void)self; gw_Finish(&cx.g); shown(); }
static void mgl_GLDrawBuffer(struct Interface *self, uint32_t mode)
{
    (void)self;
    cx.front = mode == 0x0404 || mode == 0x0408 || mode == 0x0400 || mode == 0x0401;   /* GL_FRONT, FRONT_AND_BACK, FRONT_LEFT, FRONT_RIGHT */
    gw_DrawBuffer(&cx.g, mode);
}
static void mgl_SetBitmap(struct Interface *self, struct BitMap *bitmap) { (void)self; if (!cx.window) cx.bitmap.BitMap = bitmap; }

/* ---- what only MiniGL has ---- */

/* MGL_FLATFAN (0x10003), a triangle fan whose vertices are places on the screen, is the server's to draw: glBegin
   passes the mode on as it is. */
/* MiniGL's own hints (from 0x10000) mean nothing to OpenGL */
static void mgl_GLHint(struct Interface *self, uint32_t target, uint32_t mode) { (void)self; if (target < 0x10000) gw_Hint(&cx.g, target, mode); }

/* ---- what the ring has under another shape ---- */

static const uint8_t *mgl_GLGetString(struct Interface *self, uint32_t name)
{
    (void)self;
    switch (name) {
    case 0x1F00: return (const uint8_t *)"AmiPi603";
    case 0x1F01: return (const uint8_t *)"Mesa V3D on the ARM (AmiPi603 GL)";
    case 0x1F02: return (const uint8_t *)"1.3 AmiPi603 GL";
    case 0x1F03: return (const uint8_t *)"GL_ARB_multitexture GL_MGL_ARB_multitexture GL_EXT_compiled_vertex_array GL_EXT_texture_env_combine "
                                         "GL_ARB_texture_env_combine GL_EXT_bgra GL_EXT_packed_pixels";
    }
    return 0;
}

static void mgl_GLDrawRangeElements(struct Interface *self, uint32_t mode, uint32_t start, uint32_t end, uint32_t count, uint32_t type, const void *indices)
{
    (void)self; (void)start; (void)end;
    gw_DrawElements(&cx.g, mode, count, type, indices);
}
static void mgl_GLVertex3fv(struct Interface *self, const float *v) { (void)self; gw_Vertex3f(&cx.g, v[0], v[1], v[2]); }
static void mgl_GLVertex4fv(struct Interface *self, const float *v) { (void)self; gw_Vertex4f(&cx.g, v[0], v[1], v[2], v[3]); }
static void mgl_GLNormal3fv(struct Interface *self, const float *v) { (void)self; gw_Normal3f(&cx.g, v[0], v[1], v[2]); }
/* Limit: the first value only (no border colour) */
static void mgl_GLTexParameterfv(struct Interface *self, uint32_t target, uint32_t pname, const float *v) { (void)self; gw_TexParameteri(&cx.g, target, pname, (int32_t)v[0]); }
static void mgl_GLTexParameteriv(struct Interface *self, uint32_t target, uint32_t pname, const int32_t *v) { (void)self; gw_TexParameteri(&cx.g, target, pname, v[0]); }
static void mgl_MGLWaitGL(struct Interface *self) { (void)self; gw_Finish(&cx.g); }

/* Texture data. The logging build notes each kind of data the program sends (internal format, format, type), how
   often, and how often the ring could not carry it (the texture then stays empty, and draws black). */
#if MINIGL_LOG
static struct { uint32_t internal, format, type, count, dropped; } kinds[24];
static uint32_t dark, lit;      /* uploads whose first 256 bytes are all zero, and the others */
static void look(const void *pixels, uint32_t bytes)
{
    const uint8_t *b = pixels;
    uint32_t any = 0;

    if (!b) return;
    for (uint32_t i = 0; i < bytes && i < 256; i++) any |= b[i];
    if (any) lit++; else dark++;
}
static void kind(uint32_t internal, uint32_t format, uint32_t type, uint32_t dropped)
{
    for (unsigned i = 0; i < sizeof(kinds) / sizeof(*kinds); i++) {
        if (kinds[i].count && (kinds[i].internal != internal || kinds[i].format != format || kinds[i].type != type))
            continue;
        kinds[i].internal = internal, kinds[i].format = format, kinds[i].type = type;
        kinds[i].count++, kinds[i].dropped += dropped;
        return;
    }
}
#else
#define kind(internal, format, type, dropped) ((void)0)
#define look(pixels, bytes) ((void)0)
#endif

static void mgl_GLTexImage2D(struct Interface *self, uint32_t target, uint32_t level, uint32_t internal, uint32_t width, uint32_t height,
                             uint32_t border, uint32_t format, uint32_t type, const void *pixels)
{
    const uint32_t before = cx.g.dropped;

    (void)self; (void)before;
    gw_TexImage2D(&cx.g, target, level, internal, width, height, border, format, type, pixels);
    kind(internal, format, type, cx.g.dropped - before);
    look(pixels, width * height);
}
static void mgl_GLTexSubImage2D(struct Interface *self, uint32_t target, uint32_t level, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                                uint32_t format, uint32_t type, const void *pixels)
{
    const uint32_t before = cx.g.dropped;

    (void)self; (void)before;
    gw_TexSubImage2D(&cx.g, target, level, x, y, width, height, format, type, pixels);
    kind(0, format, type, cx.g.dropped - before);
    look(pixels, width * height);
}

/* ---- GLU: what goes into matrices and one texture call ---- */

static double m_sqrt(double x) { double r = x > 1 ? x : 1; if (x <= 0) return 0; for (int i = 0; i < 40; i++) r = 0.5 * (r + x / r); return r; }
/* the tangent of an angle between 0 and 90 degrees exclusive, by the series of sine and cosine of a quarter of it */
static double m_tan(double a)
{
    const double q = a / 4, q2 = q * q;
    double s = q * (1 - q2 / 6 * (1 - q2 / 20 * (1 - q2 / 42 * (1 - q2 / 72))));
    double c = 1 - q2 / 2 * (1 - q2 / 12 * (1 - q2 / 30 * (1 - q2 / 56)));

    for (int i = 0; i < 2; i++) { const double s2 = 2 * s * c; c = c * c - s * s; s = s2; }
    return s / c;
}

static void mgl_GLUPerspective(struct Interface *self, double fovy, double aspect, double near, double far)
{
    const double top = near * m_tan(fovy * 3.14159265358979323846 / 360);

    (void)self;
    gw_Frustum(&cx.g, -top * aspect, top * aspect, -top, top, near, far);
}
static void mgl_GLUOrtho2D(struct Interface *self, double left, double right, double bottom, double top) { (void)self; gw_Ortho(&cx.g, left, right, bottom, top, -1, 1); }
static void mgl_GLULookAt(struct Interface *self, double ex, double ey, double ez, double cx_, double cy, double cz, double ux, double uy, double uz)
{
    double f[3] = { cx_ - ex, cy - ey, cz - ez }, s[3], u[3], n;
    float m[16] = { 0 };

    (void)self;
    n = m_sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]); if (n) f[0] /= n, f[1] /= n, f[2] /= n;
    s[0] = f[1] * uz - f[2] * uy, s[1] = f[2] * ux - f[0] * uz, s[2] = f[0] * uy - f[1] * ux;
    n = m_sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]); if (n) s[0] /= n, s[1] /= n, s[2] /= n;
    u[0] = s[1] * f[2] - s[2] * f[1], u[1] = s[2] * f[0] - s[0] * f[2], u[2] = s[0] * f[1] - s[1] * f[0];
    for (int i = 0; i < 3; i++) m[i * 4] = s[i], m[i * 4 + 1] = u[i], m[i * 4 + 2] = -f[i];
    m[15] = 1;
    gw_MultMatrixf(&cx.g, m);
    gw_Translatef(&cx.g, -ex, -ey, -ez);
}
/* The smaller levels are made by OpenGL itself on the ARM */
static uint32_t mgl_GLUBuild2DMipmaps(struct Interface *self, uint32_t target, uint32_t components, uint32_t width, uint32_t height, uint32_t format, uint32_t type, const void *data)
{
    (void)self;
    gw_TexParameteri(&cx.g, target, 0x8191, 1);     /* GL_GENERATE_MIPMAP */
    gw_TexImage2D(&cx.g, target, 0, components, width, height, 0, format, type, data);
    return 0;
}

#include "glu.h"

static uint32 obtain(struct Interface *s) { return __sync_fetch_and_add(&s->Data.RefCount, 1); }
static uint32 release(struct Interface *s) { return __sync_fetch_and_sub(&s->Data.RefCount, 1); }

#include "minigl_gen.h"

static uint8_t reported[MISSING];
static void missing(unsigned index, const char *name)
{
    char line[96] = "minigl (AmiPi603 GL): not there: ";
    unsigned n = 0;

    if (reported[index])
        return;
    reported[index] = 1;
    while (line[n])
        n++;
    while (*name && n < sizeof(line) - 2)
        line[n++] = *name++;
    line[n] = '\n', line[n + 1] = 0;
    say(line);
}

/* The logging build: how often the program called each function of the context, when the context goes */
static void say_counts(void)
{
#if MINIGL_LOG
    if (cx.open) {      /* what OpenGL itself objected to, and what the ring did not carry */
        uint8_t middle[4] = { 0 };

        say_tag(0xe0000000, gw_GetError(&cx.g));
        say_tag(0xa0000000 | cx.can, cx.shows);
        say_tag(0xa1000000, cx.waited);
        say_tag(0xd0000000, cx.g.dropped);
        gw_ReadPixels(&cx.g, cx.width / 2, cx.height / 2, 1, 1, 0x1908, 0x1401, middle);     /* the last picture's middle */
        say_tag(0xc0000000, middle[0] << 24 | middle[1] << 16 | middle[2] << 8 | middle[3]);
        say_tag(0xb0000000 | dark, lit);     /* uploads that began with zeros, and the others */
        dark = lit = 0;
    }
    for (unsigned i = 0; i < sizeof(kinds) / sizeof(*kinds) && kinds[i].count; i++) {
        say("minigl: texture data, internal format and format, type and count, dropped:\n");
        say_tag(kinds[i].internal, kinds[i].format);
        say_tag(kinds[i].type, kinds[i].count);
        say_tag(0xd0000000, kinds[i].dropped);
        kinds[i].count = kinds[i].dropped = 0;
    }
    for (unsigned i = 0; i < COUNTED; i++) {
        char line[80] = "minigl: ";
        unsigned n = 8, digits = 0;
        const char *name = counted[i];

        if (!counts[i])
            continue;
        for (uint32_t v = counts[i]; v; v /= 10) digits++;
        for (uint32_t v = counts[i], k = digits; v; v /= 10) line[n + --k] = '0' + v % 10;
        n += digits;
        line[n++] = ' ';
        while (*name && n < sizeof(line) - 2) line[n++] = *name++;
        line[n++] = '\n', line[n] = 0;
        say(line);
        counts[i] = 0;
    }
#endif
}

/* ---- library ---- */


#define IF_TAGS(name, table) {{MIT_Name,(ULONG)(name)},{MIT_VectorTable,(ULONG)(table)},{MIT_Version,1},{TAG_END,0}}
static const struct TagItem context_if[] = IF_TAGS("glcontext", GLContextIFace_vectors);

static struct base *init(struct base *base, BPTR seg, struct ExecIFace *exec)
{
    (void)seg;
    sys = exec;
    library = &base->library;
    base->library.lib_Node.ln_Type = NT_LIBRARY;
    base->library.lib_Node.ln_Name = (STRPTR)NAME;
    base->library.lib_Flags = LIBF_CHANGED | LIBF_SUMUSED;
    base->library.lib_Version = 2; base->library.lib_Revision = 24; base->library.lib_IdString = (STRPTR)ID;
    cx.interface = sys->MakeInterface(sys, library, context_if);
    return cx.interface ? base : 0;
}
static struct Library *open_lib(struct Interface *s, ULONG version)
{
    (void)version;
    ++s->Data.LibBase->lib_OpenCnt;
    return s->Data.LibBase;
}
static APTR close_lib(struct Interface *s) { --s->Data.LibBase->lib_OpenCnt; return 0; }
static APTR expunge(struct Interface *s) { (void)s; return 0; }    /* stays loaded */
static const APTR manager_vectors[] = {(APTR)obtain,(APTR)release,0,0,(APTR)open_lib,(APTR)close_lib,(APTR)expunge,0,(APTR)-1};

static const struct TagItem manager[] = IF_TAGS("__library", manager_vectors);
static const struct TagItem main_if[] = IF_TAGS("main", MiniGLIFace_vectors);
static const struct TagItem *const interfaces[] = {manager, main_if, 0};
static const struct TagItem tags[] = {{CLT_DataSize,sizeof(struct base)},{CLT_Interfaces,(ULONG)interfaces},
    {CLT_InitFunc,(ULONG)init},{TAG_END,0}};
const struct Resident resident __attribute__((used,section(".resident"))) = {RTC_MATCHWORD,(struct Resident *)&resident,
    (APTR)(&resident+1),RTF_NATIVE|RTF_AUTOINIT,2,NT_LIBRARY,0,(STRPTR)NAME,(STRPTR)ID,(APTR)tags};
int _start(void) { return 20; }
