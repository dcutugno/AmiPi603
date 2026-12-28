/* SPDX-License-Identifier: MPL-2.0 */
#include <dos/dos.h>
#include <exec/interfaces.h>
#include <exec/resident.h>
#include <exec/exectags.h>
#include <utility/tagitem.h>
#include <exec/memory.h>
#include <interfaces/exec.h>
#include <interfaces/graphics.h>
#include <stdint.h>
#include "card-base.h"

#define NAME "AmigaPPCRTG.card"
#define ID NAME " 53.5"

/*
 * HDMI port of the Blizzard PPC model of the AmigaPPC fork of Emu68
 * (src/boards/rtg.c). The card has no memory of its own: 16 MiB are taken
 * from the system and reported to the ARM side page by page, which copies
 * the visible part to the HDMI output.
 */
#define PORT ((volatile uint32_t *)0x00f70100)
enum { PORT_ID, PORT_PAGE_INDEX, PORT_PAGE, PORT_SIZE, PORT_DEPTH, PORT_PITCH,
       PORT_OFFSET, PORT_ENABLE,
       /* drawing by the ARM side, offsets into the video memory */
       PORT_SRC, PORT_DST, PORT_SRC_PITCH, PORT_DST_PITCH, PORT_BYTES, PORT_ROWS, PORT_VALUE, PORT_DRAW };
/* 8-bit screens: palette index and colour (0x00RRGGBB, the index steps on); the firmware that shows them says CLUT */
enum { PORT_PALETTE_INDEX = 0x80 / 4, PORT_PALETTE_COLOUR = 0x84 / 4, PORT_CLUT_ID = 0x88 / 4, CLUT_ID = 0x434c5554 };
enum { DRAW_COPY = 1, DRAW_FILL16, DRAW_FILL32, DRAW_INVERT };
/* Below this many bytes the trip to the ARM side costs more than the loop of Picasso96 */
enum { DRAW_MIN = 1024 };
enum { PORT_MAGIC = 0x41505247, VRAM = 16 * 1024 * 1024, CLOCKS = 250 };
#define FORMATS (RGBFF_R5G6B5PC | RGBFF_B8G8R8A8)

/* One physical HDMI port. The library accepts a single BoardInfo owner. */
static struct {
    uint8_t *vram;
    uint32_t offset, pitch, width, height, depth;
    BOOL selected, enabled, mode_ok, pan_ok;
} port;

static BOOL clut_ok;    /* the firmware converts 8-bit screens through the palette (older firmware and Pi 5: no) */
static uint32_t bytes_per_pixel(RGBFTYPE fmt)
{
    return fmt == RGBFB_R5G6B5PC ? 2 : fmt == RGBFB_B8G8R8A8 ? 4 : fmt == RGBFB_CLUT && clut_ok ? 1 : 0;
}
static void update(void)
{
    BOOL on = port.selected && port.enabled && port.mode_ok && port.pan_ok && port.depth;
    if (on) {
        PORT[PORT_SIZE] = port.width << 16 | port.height;
        PORT[PORT_DEPTH] = port.depth;
        PORT[PORT_PITCH] = port.pitch;
        PORT[PORT_OFFSET] = port.offset;
    }
    PORT[PORT_ENABLE] = on;
}
static BOOL select_output(struct BoardInfo *b, BOOL on)
{
    (void)b;
    BOOL old = port.selected;
    port.selected = !!on;
    update();
    return old;
}
static BOOL display(struct BoardInfo *b, BOOL on)
{
    (void)b;
    BOOL old = port.enabled;
    port.enabled = !!on;
    update();
    return old;
}
static void dac(struct BoardInfo *b, RGBFTYPE fmt)
{
    b->RGBFormat = fmt;
    port.depth = bytes_per_pixel(fmt) * 8;
    update();
}
static void mode(struct BoardInfo *b, struct ModeInfo *m, BOOL border)
{
    b->ModeInfo = m;
    b->Border = border;
    port.mode_ok = m && m->Width >= 320 && m->Width <= 1920 && m->Height >= 200 && m->Height <= 1200;
    if (port.mode_ok) {
        port.width = m->Width;
        port.height = m->Height;
    }
    update();
}
/*
 * Picasso96 asks for the row length of every bitmap it makes, off-screen
 * ones in formats the display never shows included (ARGB images, 8-bit
 * alpha rows), and allocates by the answer: 0 for an "unsupported" format
 * made it allocate nothing and write the row over other memory.
 */
static uint32_t pixel_bytes(RGBFTYPE fmt)
{
    switch (fmt) {
    case RGBFB_CLUT: case RGBFB_ALPHA8: case RGBFB_YUV411: return 1;
    case RGBFB_R8G8B8: case RGBFB_B8G8R8: return 3;
    case RGBFB_R5G6B5PC: case RGBFB_R5G5B5PC: case RGBFB_R5G6B5: case RGBFB_R5G5B5:
    case RGBFB_B5G6R5PC: case RGBFB_B5G5R5PC:
    case RGBFB_YUV422CGX: case RGBFB_YUV422PA: case RGBFB_YUV422: case RGBFB_YUV422PC: return 2;
    default: return 4; /* the 32-bit formats; never less than a format needs */
    }
}
static UWORD stride(struct BoardInfo *b, UWORD width, RGBFTYPE fmt)
{
    (void)b;
    uint32_t bytes = ((width + 31u) & ~31u) * pixel_bytes(fmt);
    return bytes <= 0xffff ? bytes : 0;
}
static void pan(struct BoardInfo *b, UBYTE *addr, UWORD width, WORD x, WORD y, RGBFTYPE fmt)
{
    uintptr_t base = (uintptr_t)b->MemoryBase, start = (uintptr_t)addr;
    uint32_t pitch = stride(b, width, fmt), size = bytes_per_pixel(fmt);
    port.pan_ok = 0;
    if (start >= base && start - base < VRAM && x >= 0 && y >= 0 && pitch) {
        port.offset = start - base + (unsigned)y * pitch + (unsigned)x * size;
        port.pitch = pitch;
        port.depth = size * 8;
        port.pan_ok = 1;
        b->XOffset = x;
        b->YOffset = y;
    }
    update();
}
/*
 * Rectangles in the video memory are filled, copied and inverted by native
 * code of the ARM side (src/boards/rtg.c). Everything else, small ones and
 * what the port refuses go to the software of Picasso96.
 */
static struct ExecIFace *sys;
static BOOL draw(uint32_t op, uint32_t src, uint32_t dst, uint32_t src_pitch, uint32_t dst_pitch,
                 uint32_t bytes, uint32_t rows, uint32_t value)
{
    BOOL done;
    /* The registers are one transaction; a hook may come from an interrupt (pointer). A whole screen is a few ms. */
    sys->Disable(sys);
    PORT[PORT_SRC] = src; PORT[PORT_DST] = dst;
    PORT[PORT_SRC_PITCH] = src_pitch; PORT[PORT_DST_PITCH] = dst_pitch;
    PORT[PORT_BYTES] = bytes; PORT[PORT_ROWS] = rows; PORT[PORT_VALUE] = value;
    PORT[PORT_DRAW] = op;
    done = PORT[PORT_DRAW] == 1;
    sys->Enable(sys);
    return done;
}
/* The same four operations here, for what is too small for the trip to the ARM side or refused by it */
static void draw_here(uint32_t op, uint8_t *src, uint8_t *dst, uint32_t src_pitch, uint32_t dst_pitch,
                      uint32_t bytes, uint32_t rows, uint32_t value)
{
    BOOL back = op == DRAW_COPY && dst > src;
    for (uint32_t i = 0; i < rows; i++) {
        uint32_t y = back ? rows - 1 - i : i;
        uint8_t *d = dst + y * dst_pitch, *s = src + y * src_pitch;
        if (op == DRAW_FILL16) for (uint32_t k = 0; k < bytes; k += 2) *(uint16_t *)(d + k) = value;
        else if (op == DRAW_FILL32) for (uint32_t k = 0; k < bytes; k += 4) *(uint32_t *)(d + k) = value;
        else if (op == DRAW_INVERT) for (uint32_t k = 0; k < bytes; k++) d[k] = ~d[k];
        else if (back) for (uint32_t k = bytes; k--;) d[k] = s[k];
        else for (uint32_t k = 0; k < bytes; k++) d[k] = s[k];
    }
}
static void draw_any(uint32_t op, int32_t src, int32_t dst, uint32_t src_pitch, uint32_t dst_pitch,
                     uint32_t bytes, uint32_t rows, uint32_t value)
{
    if (bytes * rows < DRAW_MIN || !draw(op, src, dst, src_pitch, dst_pitch, bytes, rows, value))
        draw_here(op, port.vram + src, port.vram + dst, src_pitch, dst_pitch, bytes, rows, value);
}
/* Offset of pixel (x, y) of a bitmap in the video memory, -1 if the rectangle is not one for this file */
static int32_t place(struct RenderInfo *r, WORD x, WORD y, WORD w, WORD h, RGBFTYPE fmt)
{
    uintptr_t start = r ? (uintptr_t)r->Memory - (uintptr_t)port.vram : VRAM;
    uint32_t size = bytes_per_pixel(fmt), pitch = r ? (uint32_t)r->BytesPerRow : 0;
    if (!port.vram || start >= VRAM || !size || x < 0 || y < 0 || w <= 0 || h <= 0 || (uint32_t)(x + w) * size > pitch ||
        start + (uint64_t)(y + h) * pitch > VRAM || ((start | pitch) & (size - 1)))
        return -1;
    return start + (uint32_t)y * pitch + (uint32_t)x * size;
}
/*
 * The software of Picasso96 for everything else. On AmigaOS 4.1 FE the
 * ...Default pointers are 68k entries (4ef8 0000, type, stub); the stub takes
 * the 68k registers and calls the native function, which has the parameters
 * of the hook. Calling the entry from here, or through EmulateTags(), ended
 * in a crash of Workbench, so the native function is taken out of the stub.
 */
static APTR native(APTR fn)
{
    const uint32_t *stub;
    if (!fn || sys->IsNative(sys, fn)) return fn;
    if (*(uint16_t *)fn != 0x4ef8) return NULL;
    stub = *(const uint32_t **)((uint8_t *)fn + 6);
    for (int i = 0; i < 24; i++)
        if ((stub[i] & 0xfc000003) == 0x48000001)   /* bl */
            return (uint8_t *)&stub[i] + ((int32_t)(stub[i] << 6) >> 6 & ~3);
    return NULL;
}
static struct {
    void (*fill)(struct BoardInfo *, struct RenderInfo *, WORD, WORD, WORD, WORD, ULONG, UBYTE, RGBFTYPE);
    void (*invert)(struct BoardInfo *, struct RenderInfo *, WORD, WORD, WORD, WORD, UBYTE, RGBFTYPE);
    void (*blit)(struct BoardInfo *, struct RenderInfo *, WORD, WORD, WORD, WORD, WORD, WORD, UBYTE, RGBFTYPE);
    void (*complete)(struct BoardInfo *, struct RenderInfo *, struct RenderInfo *, WORD, WORD, WORD, WORD, WORD, WORD, UBYTE, RGBFTYPE);
} soft;
#ifdef DRAW_STATS
/* Diagnostics: what went to the software of Picasso96. hook, in video memory, raster operation, format */
static void stat(int hook, struct RenderInfo *r, int minterm, RGBFTYPE fmt)
{
    BOOL in = r && (uintptr_t)r->Memory - (uintptr_t)port.vram < VRAM;
    PORT[PORT_DRAW + 1] = hook << 28 | in << 27 | minterm << 16 | fmt;
}
#else
#define stat(...)
#endif
static void fill_rect(struct BoardInfo *b, struct RenderInfo *r, WORD x, WORD y, WORD w, WORD h, ULONG pen, UBYTE mask, RGBFTYPE fmt)
{
    int32_t at = place(r, x, y, w, h, fmt);
    uint32_t size = bytes_per_pixel(fmt);
    if (at >= 0 && size > 1) draw_any(size == 2 ? DRAW_FILL16 : DRAW_FILL32, 0, at, 0, r->BytesPerRow, w * size, h, pen);
    else { stat(1, r, 0, fmt); soft.fill(b, r, x, y, w, h, pen, mask, fmt); }
}
static void invert_rect(struct BoardInfo *b, struct RenderInfo *r, WORD x, WORD y, WORD w, WORD h, UBYTE mask, RGBFTYPE fmt)
{
    int32_t at = place(r, x, y, w, h, fmt);
    if (at >= 0) draw_any(DRAW_INVERT, 0, at, 0, r->BytesPerRow, w * bytes_per_pixel(fmt), h, 0);
    else { stat(2, r, 0, fmt); soft.invert(b, r, x, y, w, h, mask, fmt); }
}
static void blit_rect(struct BoardInfo *b, struct RenderInfo *r, WORD sx, WORD sy, WORD dx, WORD dy, WORD w, WORD h, UBYTE mask, RGBFTYPE fmt)
{
    int32_t from = place(r, sx, sy, w, h, fmt), to = place(r, dx, dy, w, h, fmt);
    if (from >= 0 && to >= 0) draw_any(DRAW_COPY, from, to, r->BytesPerRow, r->BytesPerRow, w * bytes_per_pixel(fmt), h, 0);
    else { stat(3, r, 0, fmt); soft.blit(b, r, sx, sy, dx, dy, w, h, mask, fmt); }
}
static void blit_rect_complete(struct BoardInfo *b, struct RenderInfo *s, struct RenderInfo *d, WORD sx, WORD sy, WORD dx, WORD dy,
                               WORD w, WORD h, UBYTE minterm, RGBFTYPE fmt)
{
    /* 0xc: plain copy; the other raster operations are rare. Areas of two bitmaps do not overlap. */
    int32_t from = minterm == 0xc ? place(s, sx, sy, w, h, fmt) : -1, to = place(d, dx, dy, w, h, fmt);
    if (from >= 0 && to >= 0 && (s->Memory == d->Memory ? s->BytesPerRow == d->BytesPerRow : 1))
        draw_any(DRAW_COPY, from, to, s->BytesPerRow, d->BytesPerRow, w * bytes_per_pixel(fmt), h, 0);
    else {
        stat(4 + (s && (uintptr_t)s->Memory - (uintptr_t)port.vram < VRAM), d, minterm, fmt);
        soft.complete(b, s, d, sx, sy, dx, dy, w, h, minterm, fmt);
    }
}
static APTR memory(struct BoardInfo *b, APTR p, RGBFTYPE f) { (void)b; (void)f; return p; }
static ULONG formats(struct BoardInfo *b, RGBFTYPE f) { (void)b; return bytes_per_pixel(f) ? 1u << f : 0; }
/* Any pixel clock goes, in steps of 1 MHz: the timing is made by the firmware of the Pi */
static LONG resolve(struct BoardInfo *b, struct ModeInfo *m, ULONG freq, RGBFTYPE f)
{
    (void)b; (void)f;
    ULONG index = (freq + 500000) / 1000000;
    index = index < 1 ? 0 : index > CLOCKS ? CLOCKS - 1 : index - 1;
    if (m) {
        m->pll1.Clock = index;
        m->pll2.ClockDivide = 1;
        m->PixelClock = (index + 1) * 1000000;
    }
    return index;
}
static ULONG clock_hz(struct BoardInfo *b, struct ModeInfo *m, ULONG index, RGBFTYPE f)
{
    (void)b; (void)m; (void)f;
    return index < CLOCKS ? (index + 1) * 1000000 : 0;
}
static void noop(struct BoardInfo *b) { (void)b; }
static void mask(struct BoardInfo *b, UBYTE value) { (void)b; (void)value; }
static void mem_mode(struct BoardInfo *b, RGBFTYPE value) { (void)b; (void)value; }
/* The palette of 8-bit screens, entries first .. first + count - 1, to the firmware */
static void colors(struct BoardInfo *b, UWORD first, UWORD count)
{
    if (!clut_ok || first > 255) return;
    if (count > 256 - first) count = 256 - first;
    sys->Disable(sys);                  /* index and colours are one transaction */
    PORT[PORT_PALETTE_INDEX] = first;
    for (UWORD i = first; i < first + count; i++)
        PORT[PORT_PALETTE_COLOUR] = (uint32_t)b->CLUT[i].Red << 16 | (uint32_t)b->CLUT[i].Green << 8 | b->CLUT[i].Blue;
    sys->Enable(sys);
}
/*
 * The card has no vertical blank interrupt and the firmware copies the picture to HDMI on its own schedule, so
 * waiting for "the" vertical sync is waiting for the next vertical blank of the Amiga (WaitTOF, 50 Hz PAL or 60 Hz NTSC):
 * programs that pace themselves with WaitBOVP get a frame rate instead of none, and the task sleeps meanwhile.
 */
static struct GraphicsIFace *vsync_gfx;
static void vsync(struct BoardInfo *b, BOOL end)
{
    (void)b; (void)end;
    if (!vsync_gfx) {
        struct Library *gl = sys->OpenLibrary(sys, "graphics.library", 54);   /* stays open: the card is never unloaded */
        if (gl) vsync_gfx = (struct GraphicsIFace *)sys->GetInterface(sys, gl, "main", 1, 0);
        if (!vsync_gfx) return;
    }
    vsync_gfx->WaitTOF(vsync_gfx);
}
static BOOL interrupt_stub(struct BoardInfo *b, BOOL on) { (void)b; (void)on; return 0; }

static BOOL find_card(struct Interface *self, struct BoardInfo *b)
{
    static const struct TagItem locked[] = {
        {AVT_Type,MEMF_SHARED},{AVT_ClearWithValue,0},{AVT_Alignment,4096},{AVT_Lock,1},{TAG_END,0}};
    struct card_base *base = (void *)self->Data.LibBase;
    struct ExecIFace *exec = base->exec;
    if (!b || (base->owner && base->owner != b) || PORT[PORT_ID] != PORT_MAGIC) return 0;
    if (!port.vram) {
        uint8_t *vram = exec->AllocVecTagList(exec, VRAM, locked);
        if (!vram) return 0;
        /* The ARM side follows the translation the CPU has for a page right
         * now: touch the page, report it, again if it was not there. */
        for (uint32_t page = 0; page < VRAM / 4096; ++page) {
            volatile uint8_t *p = vram + page * 4096;
            int tries = 0;
            do {
                (void)*p;
                PORT[PORT_PAGE_INDEX] = page;
                PORT[PORT_PAGE] = (uint32_t)p;
            } while (!PORT[PORT_PAGE] && ++tries < 1000);
            if (tries == 1000) return 0; /* the memory stays reserved, the card is not there */
        }
        port.vram = vram;
    }
    clut_ok = PORT[PORT_CLUT_ID] == CLUT_ID;
    b->MemoryBase = b->MemoryIOBase = port.vram;
    b->MemorySize = VRAM;
    return 1;
}
static BOOL init_card(struct Interface *self, struct BoardInfo *b, char **tooltypes)
{
    static const int types[] = {HICOLOR, TRUEALPHA, CHUNKY};
    (void)tooltypes;
    if (!find_card(self, b)) return 0;
    ((struct card_base *)self->Data.LibBase)->owner = b;
    b->CardBase = (struct CardBase *)self->Data.LibBase;
    register_chip(b, (struct card_base *)self->Data.LibBase);
    b->BoardName = "AmigaPPC HDMI";
    b->BoardType = BT_Prototype7;
    b->GraphicsControllerType = GCT_Unknown;
    b->PaletteChipType = PCT_Unknown;
    b->BitsPerCannon = 8;
    b->Flags |= BIF_GRANTDIRECTACCESS | BIF_BLITTER;   /* without BIF_BLITTER Picasso96 does not call the drawing hooks */
    b->SoftSpriteFlags = b->RGBFormats = FORMATS | (clut_ok ? RGBFF_CLUT : 0);
    for (unsigned i = 0; i < sizeof(types) / sizeof(types[0]) - !clut_ok; ++i) {
        b->MaxHorValue[types[i]] = 4095;
        b->MaxVerValue[types[i]] = 2047;
        b->MaxHorResolution[types[i]] = 1920;
        b->MaxVerResolution[types[i]] = 1200;
        b->PixelClockCount[types[i]] = CLOCKS;
    }
    b->SetSwitch = select_output; b->SetDisplay = display;
    b->SetDAC = dac; b->SetGC = mode; b->SetPanning = pan;
    b->CalculateBytesPerRow = stride; b->CalculateMemory = memory;
    b->GetCompatibleFormats = formats; b->ResolvePixelClock = resolve;
    b->GetPixelClock = clock_hz; b->SetClock = noop; b->SetColorArray = colors;
    b->SetMemoryMode = mem_mode; b->SetWriteMask = b->SetClearMask = b->SetReadPlane = mask;
    b->WaitVerticalSync = vsync; b->SetInterrupt = interrupt_stub; b->WaitBlitter = noop;
    /* P96 supplies the software implementations when initializing the board. */
#define USE_DEFAULT(op) do { if (b->op##Default) b->op = b->op##Default; } while (0)
    USE_DEFAULT(ScrollPlanar);
    USE_DEFAULT(UpdatePlanar);
    USE_DEFAULT(BlitPlanar2Chunky);
    if ((soft.fill = native(b->FillRectDefault))) b->FillRect = fill_rect; else USE_DEFAULT(FillRect);
    if ((soft.invert = native(b->InvertRectDefault))) b->InvertRect = invert_rect; else USE_DEFAULT(InvertRect);
    if ((soft.blit = native(b->BlitRectDefault))) b->BlitRect = blit_rect; else USE_DEFAULT(BlitRect);
    USE_DEFAULT(BlitTemplate);
    USE_DEFAULT(BlitPattern);
    USE_DEFAULT(DrawLine);
    if ((soft.complete = native(b->BlitRectNoMaskCompleteDefault))) b->BlitRectNoMaskComplete = blit_rect_complete;
    else USE_DEFAULT(BlitRectNoMaskComplete);
    USE_DEFAULT(BlitPlanar2Direct);
    USE_DEFAULT(EnableSoftSprite);
#undef USE_DEFAULT
    port.offset = port.depth = 0;
    port.selected = port.mode_ok = port.pan_ok = 0;
    port.enabled = 1;
    update();
    return 1;
}
static struct card_base *init(struct card_base *base, BPTR seg, struct ExecIFace *exec)
{
    sys = exec;
    (void)seg;
    struct Library *lib = &base->library;
    lib->lib_Node.ln_Type = NT_LIBRARY;
    lib->lib_Node.ln_Name = (STRPTR)NAME;
    lib->lib_Flags = LIBF_CHANGED | LIBF_SUMUSED;
    lib->lib_Version = 53; lib->lib_Revision = 5; lib->lib_IdString = (STRPTR)ID;
    base->exec = exec; base->owner = 0;
    return base;
}
static uint32 obtain(struct Interface *s) { return __sync_fetch_and_add(&s->Data.RefCount, 1); }
static uint32 release(struct Interface *s) { return __sync_fetch_and_sub(&s->Data.RefCount, 1); }
static struct Library *open_lib(struct Interface *s, ULONG ver)
{
    struct Library *lib = s->Data.LibBase;
    if (ver > lib->lib_Version) return 0;
    ++lib->lib_OpenCnt;
    return lib;
}
static APTR close_lib(struct Interface *s) { --s->Data.LibBase->lib_OpenCnt; return 0; }
static APTR expunge(struct Interface *s) { (void)s; return 0; } /* Boot-lifetime mapping. */
static const APTR manager_vectors[] = {(APTR)obtain,(APTR)release,0,0,(APTR)open_lib,
    (APTR)close_lib,(APTR)expunge,0,(APTR)-1};
static const APTR card_vectors[] = {(APTR)obtain,(APTR)release,0,0,(APTR)find_card,
    (APTR)init_card,(APTR)-1};
#define IF_TAGS(name, table) {{MIT_Name,(ULONG)(name)},{MIT_VectorTable,(ULONG)(table)}, \
                              {MIT_Version,1},{TAG_END,0}}
static const struct TagItem manager[] = IF_TAGS("__library",manager_vectors);
static const struct TagItem main_if[] = IF_TAGS("main",card_vectors);
static const struct TagItem *const interfaces[] = {manager,main_if,0};
static const struct TagItem tags[] = {{CLT_DataSize,sizeof(struct card_base)},
    {CLT_Interfaces,(ULONG)interfaces},{CLT_InitFunc,(ULONG)init},{TAG_END,0}};
const struct Resident resident __attribute__((used,section(".resident"))) = {RTC_MATCHWORD,(struct Resident *)&resident,(APTR)(&resident+1),
    RTF_NATIVE|RTF_AUTOINIT,53,NT_LIBRARY,0,(STRPTR)NAME,(STRPTR)ID,(APTR)tags};
int _start(void) { return 20; }
