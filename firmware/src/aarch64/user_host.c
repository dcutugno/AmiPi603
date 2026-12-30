/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#include <stdint.h>
#include "config.h"
#include "support.h"
#include "mmu.h"
#include "tlsf.h"
#include "A64.h"
#include "user_host.h"
#include "libdeflate.h"
#ifdef BCM2712
#include "ppc_platform.h"
#endif

#if USER_HOST

/*
    One program at user level (EL0) with little-endian data under the big-endian firmware: the byte order of EL0 is
    a bit of its own in SCTLR_EL1, apart from the one of the firmware. The program is an ELF as built for Linux;
    its system calls arrive at the vector of the lower level and are answered here.

    What the firmware is given is either that ELF alone (static) or a tar archive: the program is its file "init",
    the rest are the files the program sees, read-only, at the paths they have in the archive. With an archive the
    program may be dynamic: its interpreter (ld.so) and libraries are loaded from the archive as on Linux.

    The program owns one block of memory (USER_HOST_MB megabytes, given by the caller, a multiple of 2 MiB in place and size), mapped at the address its kind is linked at. Inside a system call the
    firmware runs on its own tree again (its devices are mapped there) and reaches the program's memory through
    the firmware's view of that block.

    Limit: one program, one thread, no interrupts while it runs, the block is all the memory it gets and mmap does
    not take memory back.
*/

#define USER_BASE   0x00400000ull
#define USER_SIZE   ((uint64_t)USER_HOST_MB << 20)
#define USER_STACK  0x800000ull     /* the last 8 MiB of the block, as much as Linux gives by default */
#define PHYS_VIEW   0xffffff9000000000ull   /* where the firmware sees all physical memory */
#define USER_ASID   0x20            /* the PPC core has 1 to 4 */
#if PI5_WATCH_HOST && !PI5_V3D
/* The console over the network asks the firmware's own GPU driver for these two; a build with the host has none */
void pi5_watch_comp(uint32_t *out) { for (int i = 0; i < 7; i++) out[i] = 0; }
unsigned pi5_watch_gpu(void) { return 0; }
#endif
#define FILES       128
#define FDS         32
#define PATH        256
#define BUFFERS     4096

/* Memory the program shares with the PPC: the device node 240:0 of the archive looks like a file of this size, and
   mapping it gives this piece of physical memory, where the PPC side expects it.
   Limit: a trial with a fixed place; the board model will hand the place to both sides. */
#ifndef USER_SHARED_AT
#define USER_SHARED_AT  0x02000000ull
#endif
#define USER_SHARED_SIZE 0x200000ull
#define SHARED_DEVICE   (240 << 8)
#define ZONE_SIZE   ((uint64_t)USER_BO_MB << 20)
#define ZONE_BASE   (USER_BASE + USER_SIZE + USER_SHARED_SIZE)   /* where the program sees the zone */
#define ZONE_FIRST  0x600000ull     /* the zone starts with the GPU's page table (4 MiB) and its spare page */

#define ENOENT      2
#define EIO         5
#define EBADF       9
#define EAGAIN      11
#define ENOMEM      12
#define EFAULT      14
#define ENOTDIR     20
#define EINVAL      22
#define EMFILE      24
#define ENOTTY      25
#define ENOSYS      38
#define ENODEV      19
#define ETIME       62

volatile uint32_t user_host_mark;    /* diagnostics: the count of system calls << 12 | the number of the last one */
volatile uint32_t user_host_stage;   /* diagnostics: 0 the program runs, 1 in a system call, 2 the core's other work,
                                        3 waiting for the binner, 4 waiting for a picture, 5 a picture to the screen */
int (*user_host_tick)(void);        /* if set, called on every system call: the other duties of this core; not 0: the program has to end */
uint64_t user_save[18];             /* x19..x30, the stack and the state of the firmware when it entered the program, x12, x18, FPCR, FPSR */
uint64_t user_save_vectors[48];     /* q8..q31: the firmware keeps registers of its guests in some of them */
int user_enter(uint64_t entry, uint64_t stack);
void user_back(void);

__asm__(
"       .text\n"
"       .globl user_enter\n"
"user_enter:\n"
"       adrp x9, user_save\n"
"       add x9, x9, :lo12:user_save\n"
"       stp x19, x20, [x9]\n"
"       stp x21, x22, [x9, #16]\n"
"       stp x23, x24, [x9, #32]\n"
"       stp x25, x26, [x9, #48]\n"
"       stp x27, x28, [x9, #64]\n"
"       stp x29, x30, [x9, #80]\n"
"       stp x12, x18, [x9, #112]\n"
"       mov x10, sp\n"
"       mrs x11, DAIF\n"
"       mrs x12, CurrentEL\n"
"       orr x11, x11, x12\n"
"       mrs x12, SPSel\n"
"       orr x11, x11, x12\n"            /* what SPSR must hold to come back to exactly this state */
"       stp x10, x11, [x9, #96]\n"
"       mrs x10, FPCR\n"
"       mrs x11, FPSR\n"
"       stp x10, x11, [x9, #128]\n"
"       adrp x10, user_save_vectors\n"
"       add x10, x10, :lo12:user_save_vectors\n"
"       stp q8, q9, [x10, #0]\n"
"       stp q10, q11, [x10, #32]\n"
"       stp q12, q13, [x10, #64]\n"
"       stp q14, q15, [x10, #96]\n"
"       stp q16, q17, [x10, #128]\n"
"       stp q18, q19, [x10, #160]\n"
"       stp q20, q21, [x10, #192]\n"
"       stp q22, q23, [x10, #224]\n"
"       stp q24, q25, [x10, #256]\n"
"       stp q26, q27, [x10, #288]\n"
"       stp q28, q29, [x10, #320]\n"
"       stp q30, q31, [x10, #352]\n"
"       msr ELR_EL1, x0\n"
"       mov x0, #0x3c0\n"               /* EL0, interrupts masked */
"       msr SPSR_EL1, x0\n"
"       tbz x12, #0, 1f\n"
"       msr SP_EL0, x1\n"
"       b 2f\n"
"1:     mov sp, x1\n"                   /* the firmware itself was on SP_EL0 */
"2:     mov x0, #0\n"
"       mov x1, #0\n"
"       mov x2, #0\n"
"       mov x29, #0\n"
"       mov x30, #0\n"
"       eret\n"
"       .globl user_back\n"
"user_back:\n"                          /* the exit system call returns here, at the firmware's level, x0 is the code */
"       adrp x9, user_save\n"
"       add x9, x9, :lo12:user_save\n"
"       ldp x19, x20, [x9]\n"
"       ldp x21, x22, [x9, #16]\n"
"       ldp x23, x24, [x9, #32]\n"
"       ldp x25, x26, [x9, #48]\n"
"       ldp x27, x28, [x9, #64]\n"
"       ldp x29, x30, [x9, #80]\n"
"       ldp x12, x18, [x9, #112]\n"
"       ldp x10, x11, [x9, #128]\n"
"       msr FPCR, x10\n"
"       msr FPSR, x11\n"
"       adrp x10, user_save_vectors\n"
"       add x10, x10, :lo12:user_save_vectors\n"
"       ldp q8, q9, [x10, #0]\n"
"       ldp q10, q11, [x10, #32]\n"
"       ldp q12, q13, [x10, #64]\n"
"       ldp q14, q15, [x10, #96]\n"
"       ldp q16, q17, [x10, #128]\n"
"       ldp q18, q19, [x10, #160]\n"
"       ldp q20, q21, [x10, #192]\n"
"       ldp q22, q23, [x10, #224]\n"
"       ldp q24, q25, [x10, #256]\n"
"       ldp q26, q27, [x10, #288]\n"
"       ldp q28, q29, [x10, #320]\n"
"       ldp q30, q31, [x10, #352]\n"
"       ldr x10, [x9, #96]\n"
"       mov sp, x10\n"
"       ret\n"
);

/* A file of the archive. Names have no slash in front; the root is the empty name. */
struct file {
    const char *name, *link;        /* link: where a symbolic link points */
    const uint8_t *data;
    uint64_t size;
    uint32_t device;                /* of a device node: major << 8 | minor */
    char type;                      /* as in tar: '0' file, '2' link, '3' device, '5' directory */
};

static struct {
    uint8_t *mem;               /* the program's block as the firmware sees it */
    uint64_t ttbr, shared;      /* the program's tree, the firmware's tree */
    uint64_t brk, brk_min, brk_most;    /* the heap grows up from the end of the image */
    uint64_t map;               /* mmap hands out memory downwards from below the stack */
    int state;                  /* 0 none, 1 running, 2 leaving */
    int code;
    struct file file[FILES];
    int files;
    struct { int file; uint64_t at; } fd[FDS];     /* file: index + 1, 0 free; the first three are the console */
    char names[FILES * 64];
    unsigned names_used;
    struct { uint64_t address, size; uint32_t gpu, job; uint8_t free; } buffer[BUFFERS];    /* of the V3D device; a handle is the index + 1; job: the last one that used it */
    uint64_t zone, zone_used;   /* the buffers' zone: its physical address, how much of it was handed out */
    uint64_t core;              /* the core the program runs on */
    unsigned buffers, syncs, submits, traced;
    unsigned shown;             /* pictures put on the screen, and the timer's ticks that took */
    uint64_t shown_ticks;
    uint64_t tick_due;          /* when the core's other work is done next */
    uint64_t calls, tick_ticks, bin_ticks, wait_ticks;  /* system calls; ticks in the core's other work, in the binner, waiting for pictures */
    int ring_mapped;            /* the memory shared with the PPC is in the program's tree */
} user;

static int has_slash(const char *p) { while (*p && *p != '/') p++; return *p; }
static int same(const void *a, const void *b, int n) { const uint8_t *x = a, *y = b; while (n-- && *x == *y) x++, y++; return n < 0; }
static uint64_t le(const uint8_t *p, int n) { uint64_t v = 0; while (n--) v = (v << 8) | p[n]; return v; }
static void put_le(uint8_t *p, uint64_t v, int n) { for (int i = 0; i < n; i++, v >>= 8) p[i] = v; }

/* The firmware's pointer to length bytes of the program at address, NULL if any of them is not the program's */
static uint8_t *at(uint64_t address, uint64_t length)
{
    if (address < USER_BASE || length > USER_SIZE || address - USER_BASE > USER_SIZE - length)
        return NULL;
    return user.mem + (address - USER_BASE);
}

/* A text of the program, NULL if it does not end inside the program within PATH bytes */
static const char *text_at(uint64_t address)
{
    for (uint64_t n = 0; n < PATH; n++) {
        const uint8_t *c = at(address + n, 1);

        if (!c)
            return NULL;
        if (!*c)
            return (const char *)at(address, 1);
    }
    return NULL;
}

/* ---- files ---- */

/* in, taken from the directory dir (a name of the table) unless it starts with a slash, as a name of the table:
   no slash in front or at the end, no empty, "." or ".." parts. 0 if it does not fit. */
static int name_of(const char *dir, const char *in, char *out)
{
    int n = 0;

    for (int pass = *in == '/'; pass < 2; pass++) {
        const char *p = pass ? in : dir;

        while (*p) {
            int length = 0;

            while (*p == '/') p++;
            while (p[length] && p[length] != '/') length++;
            if (length == 2 && p[0] == '.' && p[1] == '.') {
                while (n > 0 && out[--n] != '/') ;
            }
            else if (length && !(length == 1 && p[0] == '.')) {
                if (n + length + 2 > PATH)
                    return 0;
                if (n) out[n++] = '/';
                memcpy(out + n, p, length);
                n += length;
            }
            p += length;
        }
    }
    out[n] = 0;
    return 1;
}

static int lookup(const char *name, int length)
{
    for (int i = 0; i < user.files; i++) {
        if ((int)strlen(user.file[i].name) == length && same(user.file[i].name, name, length))
            return i;
    }
    return -1;
}

/* Index of the file a path names, -1 if there is none. Every directory on the way has to be in the table. Links on
   the way are followed, one in the last place only when follow is set. Limit: eight links in all. */
static int find(const char *dir, const char *path, int follow)
{
    char name[PATH], target[PATH], rest[PATH];
    int links = 0;

    if (!name_of(dir, path, name))
        return -1;
    for (int start = 0, end = 0; ; ) {
        const int length = strlen(name);
        int file;

        while (end < length && name[end] != '/') end++;
        file = lookup(name, end);
        if (file < 0)
            return -1;
        if (user.file[file].type == '2' && (end < length || follow)) {
            /* the link's target, taken from the directory the link is in, then the rest of the path */
            if (++links > 8)
                return -1;
            memcpy(rest, name + end, length - end + 1);
            name[start ? start - 1 : 0] = 0;
            if (!name_of(name, user.file[file].link, target) || !name_of(target, rest + (rest[0] == '/'), name))
                return -1;
            start = end = 0;
            continue;
        }
        if (end == length)
            return file;
        start = ++end;
    }
}

static const char *keep(const char *a, int na, const char *b, int nb)
{
    char *out = user.names + user.names_used;

    if (user.names_used + na + nb + 2 > sizeof(user.names))
        return NULL;
    memcpy(out, a, na);
    if (na && nb) out[na++] = '/';
    memcpy(out + na, b, nb);
    out[na + nb] = 0;
    user.names_used += na + nb + 1;
    return out;
}

static int length_to(const uint8_t *p, int max) { int n = 0; while (n < max && p[n]) n++; return n; }
static uint64_t octal(const uint8_t *p, int n) { uint64_t v = 0; while (n-- && *p >= '0' && *p <= '7') v = v * 8 + *p++ - '0'; return v; }

/* The table of files from a tar archive (ustar). 0 if it is not one or does not fit. */
static int archive(const uint8_t *tar, uint64_t size)
{
    char name[PATH];

    user.files = 1;
    user.file[0] = (struct file){ .name = "", .type = '5' };
    for (uint64_t at = 0; at + 512 <= size && tar[at]; ) {
        const uint8_t *h = tar + at;
        const uint64_t length = octal(h + 124, 11);
        struct file *f = &user.file[user.files];
        const char *full;

        if (!same(h + 257, "ustar", 5) || length > size - at - 512 || user.files == FILES)
            return 0;
        full = keep((const char *)h + 345, length_to(h + 345, 155), (const char *)h, length_to(h, 100));
        if (!full || !name_of("", full, name))
            return 0;
        memcpy((char *)full, name, strlen(name) + 1);       /* the normal form is never longer */
        *f = (struct file){ .name = full, .data = h + 512, .size = length, .type = h[156] ? h[156] : '0',
                            .device = octal(h + 329, 7) << 8 | octal(h + 337, 7) };
        if (f->type == '2' && !(f->link = keep("", 0, (const char *)h + 157, length_to(h + 157, 100))))
            return 0;
        if (name[0] && (f->type == '0' || f->type == '2' || f->type == '3' || f->type == '5'))
            user.files++;
        at += 512 + ((length + 511) & ~511ull);
    }
    return user.files > 1;
}

static int is_elf(const uint8_t *e, uint64_t size)
{
    return size >= 64 && e[0] == 0x7f && e[1] == 'E' && e[2] == 'L' && e[3] == 'F' && e[4] == 2 && e[5] == 1 &&
           (le(e + 16, 2) == 2 || le(e + 16, 2) == 3) && le(e + 18, 2) == 183;     /* 64-bit, little-endian, AArch64 */
}

int user_host_is_program(const void *image, uintptr_t size)
{
    const uint8_t *e = image;

    /* a static program, an archive, or an archive packed with gzip (deflate) */
    return is_elf(e, size) || (size >= 1024 && (same(e + 257, "ustar", 5) || same(e, "\x1f\x8b\x08", 3)));
}

/* A file of the archive by name and its length, NULL if what was given is no archive or has no such file */
const void *user_host_file(const void *image, uintptr_t size, const char *name, uintptr_t *length)
{
    int file;

    user.names_used = 0;
    file = archive(image, size) ? find("", name, 1) : -1;
    if (file < 0 || user.file[file].type != '0')
        return NULL;
    *length = user.file[file].size;
    return user.file[file].data;
}

/* ---- loading ---- */

struct image { uint64_t entry, headers, phentsize, phnum, end; const char *interpreter; };

/* The lowest and one past the highest address of the loadable parts of an ELF as it is linked */
static int span(const uint8_t *e, uint64_t size, uint64_t *low, uint64_t *high)
{
    const uint64_t phoff = le(e + 32, 8), phentsize = le(e + 54, 2), phnum = le(e + 56, 2);

    if (!is_elf(e, size) || phentsize < 56 || phoff > size || phnum * phentsize > size - phoff)
        return 0;
    *low = ~0ull, *high = 0;
    for (uint64_t i = 0; i < phnum; i++) {
        const uint8_t *ph = e + phoff + i * phentsize;

        if (le(ph, 4) != 1)
            continue;
        if (le(ph + 16, 8) < *low) *low = le(ph + 16, 8);
        if (le(ph + 16, 8) + le(ph + 40, 8) > *high) *high = le(ph + 16, 8) + le(ph + 40, 8);
    }
    return *high > *low;
}

/* Copies the loadable parts to where they are linked plus bias */
static int load(const uint8_t *e, uint64_t size, uint64_t bias, struct image *image)
{
    const uint64_t phoff = le(e + 32, 8), phentsize = le(e + 54, 2), phnum = le(e + 56, 2);

    *image = (struct image){ .entry = bias + le(e + 24, 8), .phentsize = phentsize, .phnum = phnum };
    for (uint64_t i = 0; i < phnum; i++) {
        const uint8_t *ph = e + phoff + i * phentsize;
        const uint64_t offset = le(ph + 8, 8), address = bias + le(ph + 16, 8), filesz = le(ph + 32, 8), memsz = le(ph + 40, 8);

        if (le(ph, 4) == 3 && offset < size && length_to(e + offset, size - offset) < (int)(size - offset))
            image->interpreter = (const char *)e + offset;
        if (le(ph, 4) != 1)     /* PT_LOAD */
            continue;
        if (!at(address, memsz) || filesz > memsz || offset > size || filesz > size - offset)
            return 0;
        memcpy(at(address, memsz), e + offset, filesz);
        if (phoff >= offset && phoff - offset < filesz)
            image->headers = address + (phoff - offset);
        if (address + memsz > image->end)
            image->end = address + memsz;
    }
    return at(image->entry, 4) != NULL;
}

#if USER_BO_MB
/* ---- the GPU: V3D 7.1 of the BCM2712, registers as mapped by the firmware (start.c) and named by Linux; or the
   V3D 4.2 of the BCM2711, mapped by raspi/v3d.c. The registers used here have the same places in both. ---- */
#ifdef BCM2712
#define GPU_HUB     0xf2c00000ull
#define GPU_CORE    0xf2c04000ull
#define GPU_VERSION 7
#else
#define GPU_HUB     0xffffff8100000000ull
#define GPU_CORE    0xffffff8100004000ull
#define GPU_VERSION 4
#endif
#define MMU_ERRORS  ((1u << 27) | (1u << 20) | (1u << 12))
#define MMU_SETTINGS ((1u << 26) | (1u << 25) | (1u << 19) | (1u << 18) | (1u << 16) | (1u << 11) | (1u << 10) | 1u)
enum {
    INT_STS = 0x050, INT_CLR = 0x058, MMUC_CONTROL = 0x1000, MMU_CTL = 0x1200, MMU_PT_PA_BASE = 0x1204, MMU_ILLEGAL_ADDR = 0x1230,
    CTL_SLCACTL = 0x024, CTL_L2TCACTL = 0x030, CTL_L2TFLSTA = 0x034, CTL_L2TFLEND = 0x038,
    CLE_CT0QTS = 0x15c, CLE_CT0QBA = 0x160, CLE_CT1QBA = 0x164, CLE_CT0QEA = 0x168, CLE_CT1QEA = 0x16c,
    CLE_CT0QMA = 0x170, CLE_CT0QMS = 0x174, PTB_BPOA = 0x308, PTB_BPOS = 0x30c, ERR_STAT = 0xf20
};
#define RENDERS 4
static struct {
    int state;                  /* 1 ready, 2 failed */
    uint64_t hz;
    unsigned jobs, spills;
    uint32_t started, done;     /* jobs taken so far (the number of the newest), and the newest whose picture is drawn */
    int failures, reports;      /* failed jobs with no picture drawn in between; failures said in full so far */
    /* Pictures to draw, the oldest first; rendering: the GPU is at the first. held: buffers the job's binner got on
       the way, kept until its picture is drawn. lists: the job's, to start it and for the message if it fails. */
    struct render { uint32_t number, lists[4]; int held[64], holds, tried; } render[RENDERS];
    uint64_t began, drawn_ticks;    /* when the first was started; of those waited for to their end: the time they took, */
    unsigned drawn;                 /* and how many they were */
    int renders, rendering;
    /* a picture to put on the screen once the job with that number is drawn */
    struct { int on; uint32_t after, handle, stride, width, height, x, y, bits; } show;
} gpu;
static int gpu_idle(void);
static int gpu_step(int wait);
/* The finished pictures go straight to the screen where this core paints the guest's screen too */
#if USER_BO_MB && ((defined(BCM2712) && PI5_RTG) || (!defined(BCM2712) && PPC_BOARD))
#define USER_SHOW 1
#else
#define USER_SHOW 0
#endif
#if defined(BCM2712) && PI5_RTG
extern volatile uint8_t *pi5_rtg_hole(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t *pitch);
extern volatile uint8_t *pi5_rtg_whole(unsigned w, unsigned h, uint32_t *pitch);
extern unsigned pi5_rtg_size(void);
extern void pi5_rtg_hole_off(void);
#elif USER_SHOW
/* The Pi 4 (boards/rtg.c): the HDMI framebuffer has the size and the depth of the guest's screen, so the whole
   surface is the guest's screen, and a picture for its middle is a rectangle of it like any other. */
extern unsigned rtg_size(void);
extern unsigned rtg_bytes(void);
extern uint8_t *rtg_hole(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t *pitch);
extern void rtg_hole_off(void);
#define pi5_rtg_size rtg_size
#define pi5_rtg_hole_off rtg_hole_off
#define pi5_rtg_hole rtg_hole
static uint8_t *pi5_rtg_whole(unsigned w, unsigned h, uint32_t *pitch)
{
    const unsigned size = rtg_size();

    return w <= size >> 16 && h <= (size & 0xffff) ? rtg_hole(((size >> 16) - w) / 2, ((size & 0xffff) - h) / 2, w, h, pitch) : 0;
}
#endif
static int gpu_busy(unsigned index);

/* The registers are little-endian, the firmware is not */
static uint32_t gpu_reg(uint64_t address) { return __builtin_bswap32(*(volatile uint32_t *)address); }
static void gpu_set(uint64_t address, uint32_t value)
{
    __asm__ volatile("dsb sy":::"memory");
    *(volatile uint32_t *)address = __builtin_bswap32(value);
    __asm__ volatile("dsb sy":::"memory");
}
static uint64_t gpu_now(void) { uint64_t t; __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(t)); return t; }
static int gpu_settle(uint64_t address, uint32_t bits)      /* 0 once the bits are clear, -1 after 100 ms */
{
    const uint64_t end = gpu_now() + gpu.hz / 10;

    do
        if (!(gpu_reg(address) & bits))
            return 0;
    while (gpu_now() < end);
    return -1;
}
static int gpu_faults(void) { return (gpu_reg(GPU_HUB + INT_STS) & 0x38) || (gpu_reg(GPU_HUB + MMU_CTL) & MMU_ERRORS); }

/* The GPU's page table shows it every page of the zone past ZONE_FIRST at that page's offset in the zone, and
   nothing else. As initGpu() of bcm2712/v3d71.c, which starts the same GPU for the Warp3D driver. */
/* One user of the GPU at a time. taken: a program of the host has it from its start to its end. other: the firmware's
   own driver (bcm2712/v3d71.c, on the PPC's core) is inside a call; it looks at taken after it has set other, the
   host looks at other after it has set taken, so one of the two always sees the other. lost: the host has reset the
   GPU since that driver set it up. */
volatile int user_gpu_taken, user_gpu_other, user_gpu_lost;
/* The GPU as it is after power-on, with the program's tables: for every program (a job of the program before that
   failed or was left half done would otherwise keep it from starting; seen: no run drew anything until the power
   was cut), and after a job that failed. */

static int gpu_fresh(void)
{
#if defined(BCM2712)
    extern void bcm2712_v3d_reset(void);

    {   /* The GPU's bus first: no new reads or writes of memory, and those under way to their end (GMP_CFG's stop
           request and GMP_STATUS, as Linux's v3d_idle_axi() does before the power goes). A reset in the middle
           of a write is not something the memory behind it is safe from. Limit: 100 ms, then the reset anyway. */
        const uint32_t before = gpu_reg(GPU_HUB + 0x600);
        const uint64_t end = gpu_now() + gpu.hz / 10;

        gpu_set(GPU_HUB + 0x604, 2);
        while ((gpu_reg(GPU_HUB + 0x600) & 0x7f7f0008) && gpu_now() < end);
        if ((before & 0x7f7f0038) || (gpu_reg(GPU_HUB + 0x600) & 0x7f7f0038))
            kprintf("[USER] V3D: the GPU's bus at the reset: %08x, after the stop request %08x\n", before, gpu_reg(GPU_HUB + 0x600));
    }
    bcm2712_v3d_reset();
#else
    {   /* maps the registers at its first call; stops the GPU's bus bridges, resets, starts the clock again */
        extern int raspi_v3d_reset(void);

        if (raspi_v3d_reset())
            return -1;
    }
#endif
    if ((gpu_reg(GPU_HUB + 12) & 15) != GPU_VERSION || (gpu_reg(GPU_CORE) >> 24) != GPU_VERSION)
        return -1;
    gpu_set(GPU_HUB + INT_CLR, ~0u);
    gpu_set(GPU_CORE + INT_CLR, ~0u);
    gpu_set(GPU_HUB + MMU_PT_PA_BASE, user.zone >> 12);
    gpu_set(GPU_HUB + MMU_ILLEGAL_ADDR, ((user.zone + 0x400000) >> 12) | (1u << 31));
    gpu_set(GPU_HUB + MMU_CTL, MMU_SETTINGS);
    gpu_set(GPU_HUB + MMUC_CONTROL, 1);
    if (gpu_settle(GPU_HUB + MMU_CTL, 128))
        return -1;
    gpu_set(GPU_HUB + MMU_CTL, MMU_SETTINGS | 4);
    gpu_set(GPU_HUB + MMUC_CONTROL, 3);
    return gpu_settle(GPU_HUB + MMU_CTL, 128) || gpu_settle(GPU_HUB + MMUC_CONTROL, 4) || gpu_faults() ||
           (gpu_reg(GPU_CORE + INT_STS) & 0x3c) ? -1 : 0;
}

static int gpu_start(void)
{
    uint8_t *table = (uint8_t *)(PHYS_VIEW + user.zone);

    gpu.jobs = gpu.spills = 0;
    __asm__ volatile("mrs %0, CNTFRQ_EL0":"=r"(gpu.hz));
    for (uint64_t offset = ZONE_FIRST; offset < ZONE_SIZE; offset += 4096)
        put_le(table + (offset >> 12) * 4, ((user.zone + offset) >> 12) | (3u << 28), 4);  /* valid, writable */
    arm_flush_cache((uintptr_t)table, ZONE_FIRST);
    return gpu_fresh();
}
#endif

/* A piece of the Pi's memory in the program's tree. The pool of tables is the PPC's too and can be nearly empty for a
   moment (mmu_root_map() then refuses, the PPC side gives its tables back when it runs out itself): tried again for
   a while, then given up. */
static int show(uint64_t address, uint64_t memory, uint64_t size, uint64_t kind)
{
    for (uint32_t tries = 0; mmu_root_map(user.ttbr, address, memory | (1ull << 53) | MMU_NG | MMU_ACCESS | MMU_ISHARE |
                                          MMU_ALLOW_EL0 | kind, size) < 0; tries++)
        if (tries == 1000000)
            return -1;
    return 0;
}

int user_host_run(const void *given, uintptr_t given_size, uintptr_t memory)
{
    const uint8_t *e = given;
    uint64_t size = given_size, low, high, base = 0, sctlr, thread, thread_counter;
    const uint64_t top = USER_BASE + USER_SIZE, name = top - 32, random = top - 16;
    struct image program, interpreter = { 0 };
    int code, failed = 0;

    user.files = 0;
    user.names_used = 0;
    memset(user.fd, 0, sizeof(user.fd));
    user.buffers = user.syncs = user.submits = user.shown = 0;
    user.shown_ticks = user.calls = user.tick_ticks = user.bin_ticks = user.wait_ticks = user.tick_due = 0;
    user.ring_mapped = 0;
    user.fd[0].file = user.fd[1].file = user.fd[2].file = -1;
    if (!is_elf(e, size)) {
        const int init = archive(e, size) ? find("", "init", 1) : -1;

        if (init < 0)
            return -1;
        e = user.file[init].data;
        size = user.file[init].size;
    }

    user.mem = (uint8_t *)(PHYS_VIEW + memory);
    bzero(user.mem, USER_SIZE);
    user.map = top - USER_STACK;

    /* A program that can be loaded anywhere starts at the block's start, its interpreter comes from below the stack */
    if (!span(e, size, &low, &high) || !load(e, size, low < USER_BASE ? USER_BASE - (low & ~0xffffull) : 0, &program))
        return -1;
    user.brk = user.brk_min = user.brk_most = (program.end + 0xfff) & ~0xfffull;
    if (program.interpreter) {
        const int ld = find("", program.interpreter, 1);

        if (ld < 0 || !span(user.file[ld].data, user.file[ld].size, &low, &high))
            return -1;
        user.map = (user.map - (high - (low & ~0xffffull))) & ~0xffffull;
        base = user.map - (low & ~0xffffull);
        if (user.map < user.brk || !load(user.file[ld].data, user.file[ld].size, base, &interpreter))
            return -1;
    }

    /* What Linux leaves on the stack: argc, argv, envp, then pairs of the auxiliary vector (program headers, their
       size and count, page size, where the interpreter is, entry, FP and SIMD present, 16 random bytes).
       Limit: the random bytes are zeros. */
    const uint64_t start[] = { 1, name, 0, 0, 3, program.headers, 4, program.phentsize, 5, program.phnum, 6, 4096,
                               7, base, 9, program.entry, 16, 3, 25, random, 0, 0 };
    const uint64_t stack = top - 32 - sizeof(start);

    memcpy(at(name, 5), "user", 5);
    for (unsigned i = 0; i < sizeof(start) / sizeof(*start); i++)
        put_le(at(stack + 8 * i, 8), start[i], 8);
    arm_flush_cache((uintptr_t)user.mem, USER_SIZE);

    /* One tree for every run. What an earlier run left in the translation caches under this ASID goes first:
       the shared memory may be somewhere else this time. */
    if (!user.ttbr)
        user.ttbr = mmu_ttbr_new(USER_ASID);
    __asm__ volatile("tlbi aside1is, %0; dsb ish; isb"::"r"((uint64_t)USER_ASID << 48));
    for (uint64_t offset = 0; offset < USER_SIZE; offset += 0x200000)
        failed |= show(USER_BASE + offset, memory + offset, 0x200000, MMU_ATTR_CACHED);
#if USER_BO_MB
    /* The zone is uncached for the program, as buffers of the GPU are under Linux: what it writes is there for
       the GPU and the other way round. The firmware clears it through its own cached view and flushes that. */
    user.zone = memory == USER_HOST_AT ? USER_ZONE_AT : memory + USER_SIZE;
    user.zone_used = ZONE_FIRST;
    bzero((void *)(PHYS_VIEW + user.zone), ZONE_SIZE);
    for (uint64_t offset = ZONE_FIRST; offset < ZONE_SIZE; offset += 0x200000)
        failed |= show(ZONE_BASE + offset, user.zone + offset, 0x200000, MMU_ATTR_UNCACHED);
    gpu.renders = gpu.rendering = gpu.show.on = 0;
    gpu.started = gpu.done = gpu.drawn = 0;
    gpu.failures = gpu.reports = 0;
    gpu.drawn_ticks = 0;
    __atomic_store_n(&user_gpu_taken, 1, __ATOMIC_SEQ_CST);
    __asm__ volatile("mrs %0, CNTFRQ_EL0":"=r"(gpu.hz));
    for (uint64_t end = gpu_now() + gpu.hz; __atomic_load_n(&user_gpu_other, __ATOMIC_SEQ_CST) && gpu_now() < end; );   /* its call gives up after half a second */
    __atomic_store_n(&user_gpu_lost, 1, __ATOMIC_SEQ_CST);
    gpu.state = gpu_start() ? 2 : 1;
    arm_flush_cache(PHYS_VIEW + user.zone, ZONE_SIZE);
    kprintf("[USER] V3D: %s\n", gpu.state == 1 ? "the GPU takes the jobs" : "the GPU did not start, jobs are refused");
#endif
    if (failed) {
        kprintf("[USER] no translation tables for the program\n");
        return -1;
    }
    __asm__ volatile("mrs %0, MPIDR_EL1":"=r"(user.core));

    __asm__ volatile("mrs %0, TTBR0_EL1; mrs %1, SCTLR_EL1; mrs %2, TPIDR_EL0":"=r"(user.shared), "=r"(sctlr), "=r"(thread));
    __asm__ volatile("msr SCTLR_EL1, %0; isb"::"r"(sctlr & ~(1ull << 24)));     /* E0E off: little-endian data at EL0 */
    __asm__ volatile("msr TTBR0_EL1, %0; isb"::"r"(user.ttbr));
    __asm__ volatile("mrs %0, CNTKCTL_EL1":"=r"(thread_counter));
    __asm__ volatile("msr CNTKCTL_EL1, %0; isb"::"r"(thread_counter | 3));  /* the program may read the timer's counters, as under Linux */
    user.state = 1;
    code = user_enter(program.interpreter ? interpreter.entry : program.entry, stack);
    user.state = 0;
    __asm__ volatile("msr CNTKCTL_EL1, %0; isb"::"r"(thread_counter));
#if USER_BO_MB && !USER_SHOW
    gpu_idle();
#endif
#if USER_SHOW
    {
        uint64_t hz;

        gpu.show.on = 0;
        gpu_idle();
        pi5_rtg_hole_off();     /* the guest's own picture is back where the program's pictures were */
        __asm__ volatile("mrs %0, CNTFRQ_EL0":"=r"(hz));
        if (user.shown)
            kprintf("[USER] V3D: %d pictures to the screen, %d microseconds each\n", (int)user.shown,
                    (int)(user.shown_ticks * 1000000 / hz / user.shown));
        kprintf("[USER] %d system calls; milliseconds: %d in the core's other work, %d in the binner, %d waiting for pictures\n",
                (int)user.calls, (int)(user.tick_ticks * 1000 / hz), (int)(user.bin_ticks * 1000 / hz), (int)(user.wait_ticks * 1000 / hz));
        kprintf("[USER] V3D: %d jobs; %d pictures waited for to their end took %d microseconds each on the GPU\n", (int)gpu.jobs,
                (int)gpu.drawn, (int)(gpu.drawn ? gpu.drawn_ticks * 1000000 / hz / gpu.drawn : 0));
    }
#endif
    __atomic_store_n(&user_gpu_taken, 0, __ATOMIC_SEQ_CST);
    __asm__ volatile("msr TTBR0_EL1, %0; isb"::"r"(user.shared));
    __asm__ volatile("msr SCTLR_EL1, %0; isb"::"r"(sctlr));
    __asm__ volatile("msr TPIDR_EL0, %0"::"r"(thread));     /* the 68k core keeps the 68k's SR there */
    return code;
}

/* A program kept for later (its archive, its block of memory), and its run from the loop of a core that waits,
   each time it is asked for: tick is called on every system call for the core's own duties and ends the program
   when it returns not 0. Asked for through a register (the monitor port's): writing "GLRN" asks, reading gives
   'G', the last exit code, the number of runs, and bits: 0 a program is kept, 1 it runs, 2 it is asked for. */
static struct { const void *image; uintptr_t size; uint64_t ring; volatile uint32_t go, runs, code, ring_guest; } held;

#if USER_HOST_IN_FIRST_BLOCK
_Static_assert(!(USER_HOST_AT & 0x1fffff) && USER_HOST_AT >= BPPC_RAM_SIZE, "the program is mapped in blocks of 2 MiB, behind the memory of the board");
_Static_assert(USER_HOST_END <= 0x40000000ull, "the program, the zone and the archive end in the Pi's first block");
#endif
#if PPC_BOARD && BPPC_LOW_HOST
_Static_assert(!BPPC_EXTRA_RAM || USER_HOST_END <= BPPC_EXTRA_PA, "the program and the archive end where the extra memory of the PPC starts");
_Static_assert(USER_ZONE_AT + ZONE_SIZE <= 0x7f800000ull, "the zone ends where the Pi's second block does");
#endif

/* Register 62 is the one above. Register 61 holds where the guest keeps the memory it shares with the program
   (the ring of drivers/gl): the physical address as the guest knows it, a multiple of 4 KiB with USER_SHARED_SIZE
   bytes of the board's memory behind it; the program gets it by mapping the device node 240:0.
   Limit: boards whose memory the Pi holds at the same address (the Pi 5 and the Compute Module 5). */
uint32_t user_host_port(unsigned r, int write, uint32_t value)
{
    if (r == 61) {      /* an address of the PPC's memory: taken if that piece is one piece of the Pi's memory too */
#if PPC_BOARD
        extern uint64_t BPPCRamHost(uint32_t address, uint32_t bytes);
        const uint64_t at = write && !(value & 0xfff) ? BPPCRamHost(value, USER_SHARED_SIZE) : 0;

        if (at && !(at & 0xfff))
            held.ring = at, held.ring_guest = value;
#endif
        return held.ring_guest;
    }
    if (write) {
        if (value == 0x474c524e) {
            held.go = 1;
            __asm__ volatile("dsb ishst; sev":::"memory");
        }
        return 0;
    }
    return 0x47000000 | (held.code & 0xff) << 16 | (held.runs & 0xff) << 8 | held.go << 2 | (user.state == 1) << 1 | !!held.image;
}

void user_host_keep(const void *image, uintptr_t size)
{
    held.image = image;
    held.size = size;
}

void user_host_unpack(void)
{
    struct libdeflate_decompressor *unpack;
    void *to = (void *)(PHYS_VIEW + USER_HOST_ARCHIVE_AT);
    size_t taken = 0, given = 0;
    int result;

    if (!held.image || !same(held.image, "\x1f\x8b", 2))
        return;
    unpack = libdeflate_alloc_decompressor();
    result = unpack ? (int)libdeflate_gzip_decompress_ex(unpack, held.image, held.size, to, (size_t)USER_HOST_ARCHIVE_MB << 20, &taken, &given) : -1;
    if (unpack)
        libdeflate_free_decompressor(unpack);
    kprintf("[USER] archive unpacked to %p: result %d, %d bytes from %d\n", (void *)USER_HOST_ARCHIVE_AT, result, (int)given, (int)taken);
    held.image = result ? NULL : to;
    held.size = given;
}

void user_host_held(int (*tick)(void))
{
    if (!held.image || !held.go)
        return;
    held.go = 0;
    user_host_unpack();     /* nothing to do when the start-up code has done it */
    if (!held.image)
        return;
    user_host_tick = tick;
    kprintf("[USER] program from the archive of %d bytes, memory at %p\n", (int)held.size, (void *)USER_HOST_AT);
    held.code = user_host_run(held.image, held.size, USER_HOST_AT);
    held.runs++;
    kprintf("[USER] exit code %d\n", (int)held.code);
    /* how much of what it was given the program took: the sizes are build options, see user_host.h */
    kprintf("[USER] memory taken: %d KiB of %d MiB for the program, %d KiB of %d MiB for the GPU\n",
            (int)((user.brk_most - USER_BASE + USER_BASE + USER_SIZE - user.map) >> 10),
            (int)USER_HOST_MB, (int)(user.zone_used >> 10), (int)USER_BO_MB);
    user_host_tick = NULL;
}

/* ---- system calls ---- */

static void leave(int code) { user.state = 2; user.code = code; }

static void console(const uint8_t *text, uint64_t length)
{
    for (uint64_t i = 0; i < length; i++)
        kprintf("%c", text[i]);
}

/* The file behind a descriptor, NULL for the console and for none */
static struct file *file_of(uint64_t fd)
{
    fd = (uint32_t)fd;      /* a descriptor is 32 bits: the caller need not have cleared the rest of the register */
    return fd < FDS && user.fd[fd].file > 0 ? &user.file[user.fd[fd].file - 1] : NULL;
}

/* The file a call names with a directory descriptor (-100: the root) and a path; -1 if there is none */
static int named(uint64_t dirfd, uint64_t path, int follow)
{
    const char *text = text_at(path);
    const struct file *dir = (int)dirfd == -100 ? &user.file[0] : file_of(dirfd);

    if (!text || !dir || !user.files)
        return -1;
    return find(dir->name, text, follow);
}

static int open_fd(int file)
{
    for (int fd = 3; fd < FDS; fd++) {
        if (!user.fd[fd].file) {
            user.fd[fd].file = file + 1;
            user.fd[fd].at = 0;
            return fd;
        }
    }
    return -EMFILE;
}

static int64_t put_stat(uint64_t address, const struct file *f)
{
    uint8_t *st = at(address, 128);
    const int shared = f && f->type == '3' && f->device == SHARED_DEVICE;
    const uint32_t mode = !f ? 020620 : shared ? 0100660 : f->type == '5' ? 040755 : f->type == '2' ? 0120777 : f->type == '3' ? 020660 : 0100755;

    if (!st)
        return -EFAULT;
    bzero(st, 128);
    put_le(st, 1, 8);                                   /* st_dev */
    put_le(st + 8, f ? f - user.file + 1 : 1, 8);       /* st_ino */
    put_le(st + 16, mode, 4);
    put_le(st + 20, 1, 4);                              /* st_nlink */
    put_le(st + 32, f ? f->device : 0x8800, 8);         /* st_rdev */
    put_le(st + 48, shared ? USER_SHARED_SIZE : f && f->type == '0' ? f->size : 0, 8);
    put_le(st + 56, 4096, 4);                           /* st_blksize */
    return 0;
}

/* Bytes of a file into the program's memory; what the file does not have stays as it is */
static uint64_t copy(const struct file *f, uint64_t offset, uint8_t *to, uint64_t length)
{
    if (f->type != '0' || offset >= f->size)
        return 0;
    if (length > f->size - offset)
        length = f->size - offset;
    memcpy(to, f->data + offset, length);
    return length;
}

static int64_t map(uint64_t *x)
{
    const uint64_t length = (x[1] + 0xfff) & ~0xfffull;
    const int fixed = x[3] & 0x10, memory = x[3] & 0x20;
    const struct file *f = memory ? NULL : file_of(x[4]);
    uint64_t address = x[0];
    uint8_t *to;

    if (f && f->type == '3' && f->device == SHARED_DEVICE) {    /* the memory shared with the PPC, right above the program's own */
        if (length > USER_SHARED_SIZE || x[5])
            return -EINVAL;
        for (uint64_t offset = 0; !user.ring_mapped && offset < USER_SHARED_SIZE; offset += 4096)
            if (show(USER_BASE + USER_SIZE + offset, (held.ring ? held.ring : USER_SHARED_AT) + offset, 4096, MMU_ATTR_CACHED))
                return -ENOMEM;
        user.ring_mapped = 1;
        return USER_BASE + USER_SIZE;
    }
    if (f && f->type == '3') {      /* a buffer of the V3D device, named by what its MMAP_BO call gave */
        const uint64_t handle = x[5] >> 12;

        return handle - 1 < user.buffers && !user.buffer[handle - 1].free && length <= user.buffer[handle - 1].size ?
               (int64_t)user.buffer[handle - 1].address : -EINVAL;
    }
    if (!length || length < x[1] || (!memory && (!f || f->type != '0')))
        return -EINVAL;
    if (!fixed) {
        if (length > user.map - user.brk)
            return -ENOMEM;
        address = user.map -= length;       /* never handed out before: still zero */
    }
    to = at(address, length);
    if (!to || (address & 0xfff))
        return -EINVAL;
    if (fixed)
        bzero(to, length);
    if (f) {
        copy(f, x[5], to, length);
        /* Code may have come in: the firmware wrote it through its own view of the block */
        arm_flush_cache((uintptr_t)to, length);
        __asm__ volatile("ic ialluis; isb");
    }
    return address;
}

/* ---- the V3D device ---- */

static void put_text(uint8_t *a, int length_at, const char *text)
{
    const uint64_t length = strlen(text), room = le(a + length_at, 8);
    uint8_t *to = at(le(a + length_at + 8, 8), room < length ? room : length);

    if (to)
        memcpy(to, text, room < length ? room : length);
    put_le(a + length_at, length, 8);
}

/*
    A buffer of the V3D device: its index, -1 if there is no room. With a GPU the buffers come from their zone and
    the GPU sees each at its offset there; without one they are pieces of the program's memory and that address
    stands for the GPU's. A closed buffer is handed out again, cleared.
    Limit: only to a request of exactly its size.
*/
static int buffer_new(uint64_t length)
{
    unsigned i;

#if USER_BO_MB
    gpu_step(0);
#endif
    for (i = 0; i < user.buffers; i++)
        if (user.buffer[i].free && user.buffer[i].size == length
#if USER_BO_MB
            && !gpu_busy(i)     /* a picture not drawn yet still uses that one */
#endif
           )
            break;
#if USER_BO_MB
    if (i == user.buffers && (i == BUFFERS || length > ZONE_SIZE - user.zone_used)) {
        gpu_idle();             /* no room for a new one: then one of those, once the pictures are drawn */
        for (i = 0; i < user.buffers; i++)
            if (user.buffer[i].free && user.buffer[i].size == length)
                break;
    }
#endif
    if (i < user.buffers) {
#if USER_BO_MB
        bzero((void *)(PHYS_VIEW + user.zone + user.buffer[i].gpu), length);
        arm_flush_cache(PHYS_VIEW + user.zone + user.buffer[i].gpu, length);
#else
        bzero(at(user.buffer[i].address, length), length);
#endif
        user.buffer[i].free = 0;
        return i;
    }
    if (i == BUFFERS)
        return -1;
#if USER_BO_MB
    if (length > ZONE_SIZE - user.zone_used)
        return -1;
    user.buffer[i].gpu = user.zone_used;
    user.buffer[i].address = ZONE_BASE + user.zone_used;
    user.zone_used += length;
#else
    if (length > user.map - user.brk)
        return -1;
    user.map -= length;
    user.buffer[i].gpu = user.buffer[i].address = user.map;
#endif
    user.buffer[i].size = length;
    user.buffer[i].free = 0;
    user.buffer[i].job = 0;
    user.buffers++;
    return i;
}

#if USER_SHOW
/* The picture in a buffer goes to the screen: bytes from row to row, width, height, where on the guest's screen, up:
   the rows run from the bottom. Pixels are blue, green, red and a byte that is not used, as the HDMI surface has
   them. The rectangle is the program's from now on: the scanout paints around it until the program ends or the
   guest changes its screen.
   Limit: copied by this core; nothing is said to a guest whose own windows lie over the place. */

/* bits: 1 the rows run from the bottom; 4 not at x, y of the guest's screen but in the middle of the whole surface,
   which is then the program's */
static int gpu_show(uint32_t handle, uint32_t stride, uint32_t width, uint32_t height, uint32_t x, uint32_t y, uint32_t bits)
{
    const uint32_t up = bits & 1;
    const uint64_t start = gpu_now();
    volatile uint8_t *to;
    const uint8_t *from;
    uint32_t pitch;

    if (handle - 1 >= user.buffers || user.buffer[handle - 1].free || !width || !height || width > 4096 || height > 4096 ||
        stride < width * 4 || (uint64_t)stride * height > user.buffer[handle - 1].size)
        return -EINVAL;
    if (!(to = bits & 4 ? pi5_rtg_whole(width, height, &pitch) : pi5_rtg_hole(x, y, width, height, &pitch)))
        return -ENODEV;
    /* The GPU wrote the picture past this core's caches: what the cached view remembers of it goes first */
    from = (const uint8_t *)(PHYS_VIEW + user.zone + user.buffer[handle - 1].gpu);
    for (uint64_t line = (uint64_t)from & ~63ull; line < (uint64_t)from + (uint64_t)stride * height; line += 64)
        __asm__ volatile("dc ivac, %0"::"r"(line));
    __asm__ volatile("dsb sy");
#ifndef BCM2712
    if (rtg_bytes() == 2) {     /* a screen of 16 bits: red 5, green 6, blue 5, the low byte first */
        for (uint32_t row = 0; row < height; row++) {
            const uint8_t *in = from + (uint64_t)(up ? height - 1 - row : row) * stride;
            uint8_t *out = (uint8_t *)to + (uint64_t)row * pitch;

            for (uint32_t i = 0; i < width; i++, in += 4) {
                out[2 * i] = (in[1] & 0x1c) << 3 | in[0] >> 3;
                out[2 * i + 1] = (in[2] & 0xf8) | in[1] >> 5;
            }
        }
    } else
#endif
    for (uint32_t row = 0; row < height; row++) {
        const uint32_t *in = (const uint32_t *)(from + (uint64_t)(up ? height - 1 - row : row) * stride);
        uint32_t *out = (uint32_t *)(to + (uint64_t)row * pitch);

        for (uint32_t i = 0; i < width; i++)
            out[i] = in[i] | __builtin_bswap32(0xff000000u);    /* the surface's fourth byte has to be full */
    }
    user.shown++;
    user.shown_ticks += gpu_now() - start;
    return 0;
}
#endif

#if USER_BO_MB
/* A job from its lists to the picture: the binner first if there is a binning list, then the renderer. The order
   of writes is that of gpu_start() above and of the Linux driver's v3d_bin_job_run() and v3d_render_job_run();
   the driver's interrupts are polled here.
   The call returns when the job's lists of tiles are written: its picture waits its turn (RENDERS of them at most)
   and the program goes on meanwhile; the next job's binner runs beside the renderer, as under Linux. gpu_step()
   moves the pictures on: at every system call, and where something waits for them.
   A GPU that did not answer in two seconds or reported a fault takes no more jobs until the next power-on.
   A buffer is in use until the picture of the last job that names it (in its list of handles, or given to its
   binner on the way) is drawn. */
static int gpu_busy(unsigned index)
{
    return gpu.state == 1 && (int32_t)(user.buffer[index].job - gpu.done) > 0;
}

static int gpu_caches(uint32_t clear)
{
    gpu_set(GPU_CORE + CTL_L2TFLSTA, 0);
    gpu_set(GPU_CORE + CTL_L2TFLEND, ~0u);
    if (gpu_settle(GPU_CORE + CTL_L2TCACTL, 1))
        return -1;
    gpu_set(GPU_CORE + CTL_L2TCACTL, 1);
    gpu_set(GPU_CORE + CTL_SLCACTL, 0x0f0f0f0f);
    if (gpu_settle(GPU_CORE + CTL_L2TCACTL, 1))
        return -1;
    if (gpu_faults() || (gpu_reg(GPU_CORE + INT_STS) & 0x30))
        return -1;
    gpu_set(GPU_CORE + INT_CLR, clear);     /* what an earlier job left of its own stage */
    return 0;
}

/* A job failed (stage 0: the caches before it, 1: its lists of tiles, 2: the caches before its picture, 3: its
   picture). Said in full the first time, in a line after that. Then the GPU is put back as after power-on, as Linux
   does with a job that hangs, and the pictures that wait go on from the oldest (the caller decides about the one
   that failed). Three failures with no picture drawn in between: the GPU counts as failed, jobs are refused. */
static void gpu_failed(int stage, uint32_t irq, const uint32_t *lists)
{
    /* hub: MMU_CTL, MMU_VIO_ID (who), MMU_VIO_ADDR (where, in units of MMU_DEBUG_INFO's width), MMU_DEBUG_INFO */
    kprintf("[USER] V3D: job %d failed at stage %d: core %08x hub %08x mmu %08x by %08x at %08x (%08x), error %08x, lists %08x-%08x %08x-%08x\n",
            (int)(stage == 3 || stage == 2 ? gpu.render[0].number : gpu.started), stage, irq, gpu_reg(GPU_HUB + INT_STS),
            gpu_reg(GPU_HUB + MMU_CTL), gpu_reg(GPU_HUB + 0x122c), gpu_reg(GPU_HUB + 0x1234), gpu_reg(GPU_HUB + 0x1238),
            gpu_reg(GPU_CORE + ERR_STAT), lists[0], lists[1], lists[2], lists[3]);
    /* CT1CS, CT1CA, CT1EA; CT0CS, CT0CA; PCS, BFC, RFC (as Linux's v3d_regs.h names them) */
    kprintf("[USER] V3D: %d taken, %d drawn, %d waiting; renderer %08x at %08x to %08x; binner %08x at %08x; pipeline %08x, frames %d %d\n",
            (int)gpu.started, (int)gpu.done, gpu.renders, gpu_reg(GPU_CORE + 0x104), gpu_reg(GPU_CORE + 0x114), gpu_reg(GPU_CORE + 0x10c),
            gpu_reg(GPU_CORE + 0x100), gpu_reg(GPU_CORE + 0x110), gpu_reg(GPU_CORE + 0x130), (int)gpu_reg(GPU_CORE + 0x134),
            (int)gpu_reg(GPU_CORE + 0x138));
    /* the list of the picture that failed, and the buffers there are: to see what it was about to write where */
    if (!gpu.reports++) {
        if (lists[2] >= ZONE_FIRST && lists[3] > lists[2] && lists[3] <= ZONE_SIZE) {
            const uint8_t *list = (const uint8_t *)(PHYS_VIEW + user.zone + lists[2]);

            for (uint32_t i = 0; i < lists[3] - lists[2] && i < 384; i += 32) {
                kprintf("[USER] V3D: list +%03x:", (unsigned)i);
                for (uint32_t k = i; k < i + 32 && k < lists[3] - lists[2]; k++)
                    kprintf(" %02x", list[k]);
                kprintf("\n");
            }
        }
        for (unsigned i = 0; i < user.buffers; i += 6) {
            kprintf("[USER] V3D: buffers from %d:", (int)i + 1);
            for (unsigned k = i; k < i + 6 && k < user.buffers; k++)
                kprintf(" %08x+%x%s job %d;", user.buffer[k].gpu, (unsigned)user.buffer[k].size, user.buffer[k].free ? " free" : "", (int)user.buffer[k].job);
            kprintf("\n");
        }
    }
    gpu.rendering = 0;      /* the picture that was being drawn is drawn again from its beginning */
    if (++gpu.failures >= 3 || gpu_fresh()) {
        kprintf("[USER] V3D: the GPU counts as failed, jobs are refused from here\n");
        gpu.state = 2;
        for (int i = 0; i < gpu.renders; i++)
            while (gpu.render[i].holds)
                user.buffer[gpu.render[i].held[--gpu.render[i].holds]].free = 1;
        gpu.renders = gpu.show.on = 0;
        gpu.done = gpu.started;
    }
}

/* What the GPU has drawn is taken off its list, a picture that waited for that goes to the screen, the next one is
   started. wait: until the picture being drawn is drawn (else only looked at). -1: the GPU counts as failed. */
static int gpu_step(int wait)
{
    struct render *r = &gpu.render[0];

    if (gpu.state != 1)
        return -1;
    if (gpu.renders && gpu.rendering) {
        const uint64_t from = gpu_now();
        int drawn = 0;

        if (wait)
            user_host_stage = 4;
        for (;;) {
            const uint32_t irq = gpu_reg(GPU_CORE + INT_STS);

            const int made_up = 0;

            if (made_up || gpu_faults() || (irq & 0x30) || gpu_now() - gpu.began > 2 * gpu.hz) {
                gpu_failed(3, irq, r->lists);
                if (gpu.state != 1)
                    return -1;
                if (!r->tried++)    /* once more; a second time it is given up and the next one goes on */
                    goto start;
                kprintf("[USER] V3D: the picture of job %d is not drawn\n", (int)r->number);
                break;
            }
            if (irq & 1) {
                drawn = 1;
                break;
            }
            if (!wait)
                return 0;
        }
        if (drawn)
            gpu.failures = 0;
        if (wait && drawn) {
            user.wait_ticks += gpu_now() - from;
            gpu.drawn_ticks += gpu_now() - gpu.began;
            gpu.drawn++;
        }
        while (r->holds)
            user.buffer[r->held[--r->holds]].free = 1;
        gpu.jobs++;
        gpu.done = r->number;
        gpu.rendering = 0;
        gpu.renders--;
        for (int i = 0; i < gpu.renders; i++)
            gpu.render[i] = gpu.render[i + 1];
    }
    if (!gpu.renders)
        gpu.done = gpu.started;
#if USER_SHOW
    /* before the next one is started: that may draw into the same buffer */
    if (gpu.show.on && (int32_t)(gpu.done - gpu.show.after) >= 0) {
        gpu.show.on = 0;
        gpu_show(gpu.show.handle, gpu.show.stride, gpu.show.width, gpu.show.height, gpu.show.x, gpu.show.y, gpu.show.bits);
    }
#endif
start:
    if (gpu.renders && !gpu.rendering) {
        if (gpu_caches(1)) {
            gpu_failed(2, gpu_reg(GPU_CORE + INT_STS), r->lists);
            if (gpu.state != 1 || gpu_caches(1)) {
                gpu.state = 2;
                return -1;
            }
        }
        gpu_set(GPU_CORE + CLE_CT1QBA, r->lists[2]);
        gpu_set(GPU_CORE + CLE_CT1QEA, r->lists[3]);
        gpu.began = gpu_now();
        gpu.rendering = 1;
    }
    return 0;
}

/* Every picture is drawn: 0, or -1 if the GPU counts as failed. */
static int gpu_idle(void)
{
    while (gpu.state == 1 && gpu.renders)
        gpu_step(1);
    return gpu_step(0);
}

static int64_t gpu_submit(const uint8_t *a)
{
    const uint32_t bin = le(a, 4), bin_end = le(a + 4, 4), render = le(a + 8, 4), render_end = le(a + 12, 4);
    const uint32_t lists[4] = { bin, bin_end, render, render_end }, next = gpu.started + 1;
    int spill[64], spills = 0, stage = 0, starved = 0;
    struct render *r;
    uint32_t irq = 0;
    uint64_t end;
    const uint64_t from = gpu_now();
    const uint32_t handles = le(a + 48, 4);
    const uint8_t *handle = handles ? at(le(a + 40, 8), 4ull * handles) : NULL;

    if (gpu.state != 1)
        return -EIO;
    if (handles && !handle)
        return -EFAULT;
    for (uint32_t i = 0; i < handles; i++)
        if (le(handle + 4 * i, 4) - 1 < user.buffers)
            user.buffer[le(handle + 4 * i, 4) - 1].job = next;
    if (bin != bin_end) {
        if (gpu_caches(~1u))        /* not the renderer's: an earlier picture may still be drawn */
            goto failed;
        stage = 1;
        /* What is left of the extra memory an earlier job got is not this job's: that piece goes when the earlier
           picture is drawn. Linux clears it here too. (Left out once, cm5gl26: the firmware itself stopped in an
           exception soon after a program's first job, twice in eleven runs.) */
        gpu_set(GPU_CORE + PTB_BPOS, 0);
        if (le(a + 28, 4)) {    /* the memory the binner starts with */
            gpu_set(GPU_CORE + CLE_CT0QMA, le(a + 28, 4));
            gpu_set(GPU_CORE + CLE_CT0QMS, le(a + 32, 4));
        }
        if (le(a + 36, 4))      /* where it keeps the state of the tiles */
            gpu_set(GPU_CORE + CLE_CT0QTS, le(a + 36, 4) | 2);
        gpu_set(GPU_CORE + CLE_CT0QBA, bin);
#if USER_HOST_TRACE
        kprintf(" binner");
#endif
        gpu_set(GPU_CORE + CLE_CT0QEA, bin_end);    /* writing the end starts it */
#if USER_HOST_TRACE
        kprintf(" started");
#endif
        user_host_stage = 3;
        for (end = gpu_now() + 2 * gpu.hz; ; ) {
            irq = gpu_reg(GPU_CORE + INT_STS);
            if (gpu_faults() || (irq & 0x30) || gpu_now() > end)
                goto failed;
            if (irq & 2)        /* the lists of all tiles are written */
                break;
            if (irq & 4) {      /* out of memory: 256 KiB more, as Linux gives, kept until the picture is drawn */
                const int more = spills < 64 ? buffer_new(0x40000) : -1;
                uint32_t where = 0, size = 0x40000;

                if (more >= 0) {
                    user.buffer[more].job = next;
                    spill[spills++] = more;
                    gpu.spills++;
                    where = user.buffer[more].gpu;
                } else {
                    /* Nothing more to give. A binner left waiting for memory never ends, and no later job starts.
                       So it gets a piece it has already: its lists are rubbish from here on and the picture is
                       not drawn. */
                    starved = 1;
                    if (spills)
                        where = user.buffer[spill[spills - 1]].gpu;
                    else
                        where = le(a + 28, 4), size = le(a + 32, 4);
                    if (!where || !size)
                        goto failed;
                }
                gpu_set(GPU_CORE + INT_CLR, 4);
                gpu_set(GPU_CORE + PTB_BPOA, where);
                gpu_set(GPU_CORE + PTB_BPOS, size);
            }
        }
    }
    if (starved) {
        while (spills)
            user.buffer[spill[--spills]].free = 1;
        gpu_set(GPU_CORE + INT_CLR, ~1u);
        gpu.started = next;
        kprintf("[USER] V3D: job %d not drawn: no memory left for its lists of tiles (%08x-%08x)\n", gpu.jobs, bin, bin_end);
        return -ENOMEM;
    }
#if USER_HOST_TRACE
    kprintf(" lists written (%d more)", spills);
#endif
    user_host_stage = 1;
    user.bin_ticks += gpu_now() - from;
    gpu.started = next;
    while (gpu.renders == RENDERS)      /* no room: until the oldest is drawn */
        if (gpu_step(1)) {
            while (spills)
                user.buffer[spill[--spills]].free = 1;
            return -EIO;
        }
    r = &gpu.render[gpu.renders++];
    r->number = next;
    r->tried = 0;
    for (int i = 0; i < 4; i++)
        r->lists[i] = lists[i];
    for (r->holds = 0; r->holds < spills; r->holds++)
        r->held[r->holds] = spill[r->holds];
    return gpu_step(0) ? -EIO : 0;

failed:
    while (spills)
        user.buffer[spill[--spills]].free = 1;
    gpu.started = next;
    gpu_failed(stage, irq, lists);      /* this job is not drawn; the pictures that wait are */
    if (gpu.state == 1)
        gpu_step(0);
    return -EIO;
}
#endif

/*
    What Mesa's V3D driver asks of the kernel's DRM driver, for the device node 226:128 of the archive.
    Without a GPU (QEMU) a submitted job is counted and dropped.
    Not there: the texture formatting unit, compute jobs, CPU jobs, performance counters, sharing of buffers.
*/
static int64_t v3d(uint64_t command, uint64_t argument, int file)
{
    /* UIFCFG, HUB_IDENT1..3, CORE0_IDENT0..2 of a V3D 7.1, then: TFU, CSD, cache flush, perfmon, multisync, CPU queue */
    static const uint32_t param[] = { 0x00000045, 0x00081117, 0x00001900, 0x00000700, 0x07443356, 0x81001441, 0xc0078101,
                                      0, 0, 1, 0, 0, 0 };
    const unsigned size = (command >> 16) & 0x3fff;
    uint8_t *a = at(argument, size);
    uint64_t handle;

    if (((command >> 8) & 0xff) != 'd')
        return -ENOTTY;
    if (!a || size < 8)
        return a ? -EINVAL : -EFAULT;
    switch (command & 0xff) {
        case 0x00:  /* VERSION */
            if (size < 64)
                return -EINVAL;
            put_le(a, 1, 4); put_le(a + 4, 0, 4); put_le(a + 8, 0, 4);
            put_text(a, 16, "v3d"); put_text(a, 32, "20180419"); put_text(a, 48, "Broadcom V3D graphics");
            return 0;
        case 0x0c:  /* GET_CAP: sync objects are there; buffers can be handed on (PRIME, 5: Mesa's GBM makes no
                       buffers of its own kind without that, and nothing here asks for the handing on itself) */
            if (size < 16)
                return -EINVAL;
            put_le(a + 8, le(a, 8) == 0x13 ? 1 : le(a, 8) == 5 ? 3 : 0, 8);
            return 0;
        case 0xbf:  /* SYNCOBJ_CREATE */
            put_le(a, ++user.syncs, 4);
            return 0;
        case 0x09:  /* GEM_CLOSE */
            handle = le(a, 4);
            if (handle - 1 >= user.buffers || user.buffer[handle - 1].free)
                return -EINVAL;
            user.buffer[handle - 1].free = 1;
            return 0;
        case 0xc1: {    /* SYNCOBJ_HANDLE_TO_FD: a descriptor that is always ready, as every job is done by then */
            const int fd = size < 16 ? -EINVAL : open_fd(file);

            if (fd < 0)
                return fd;
            put_le(a + 8, fd, 4);
            return 0;
        }
        case 0xc2:  /* SYNCOBJ_FD_TO_HANDLE */
            put_le(a, ++user.syncs, 4);
            return 0;
        case 0xc0: case 0xc4: case 0xc5:  /* SYNCOBJ_DESTROY, _RESET, _SIGNAL */
            return 0;
        case 0xc3:  /* SYNCOBJ_WAIT */
        case 0x41:  /* WAIT_BO: handle, pad, nanoseconds to wait. With none: only asked whether the buffer is in use */
#if USER_BO_MB
            gpu_step(0);
            if ((command & 0xff) == 0x41 && size >= 16) {       /* only a picture that uses this buffer is waited for */
                handle = le(a, 4);
                if (handle - 1 >= user.buffers || !gpu_busy(handle - 1))
                    return 0;
                if (!le(a + 8, 8))
                    return -ETIME;
            }
            return gpu_idle() ? -EIO : 0;
#else
            return 0;
#endif
        case 0x40:  /* SUBMIT_CL */
            if (size < 16)
                return -EINVAL;
            if (!user.submits++)
                kprintf("[USER] V3D: first job, binning list %d bytes, render list %d bytes\n",
                        (int)(le(a + 4, 4) - le(a, 4)), (int)(le(a + 12, 4) - le(a + 8, 4)));
#if USER_BO_MB
            {
                const int result = size < 40 ? -EINVAL : gpu_submit(a);

                return result;
            }
#else
            return 0;
#endif
        case 0x42: {    /* CREATE_BO: size, flags, handle out, GPU address out */
            const uint64_t length = (le(a, 4) + 0xfff) & ~0xfffull;
            const int new = size < 16 || !length ? -1 : buffer_new(length);

            if (new < 0)
                return size < 16 ? -EINVAL : -ENOMEM;
            put_le(a + 8, new + 1, 4);
            put_le(a + 12, user.buffer[new].gpu, 4);
            return 0;
        }
        case 0x43:  /* MMAP_BO: what to hand to mmap as the offset */
        case 0x45:  /* GET_BO_OFFSET: the GPU address */
            handle = le(a, 4);
            if (handle - 1 >= user.buffers || user.buffer[handle - 1].free || size < 16)
                return -EINVAL;
            if ((command & 0xff) == 0x43)
                put_le(a + 8, handle << 12, 8);
            else
                put_le(a + 4, user.buffer[handle - 1].gpu, 4);
            return 0;
#if USER_SHOW
        case 0x7e:      /* not one of Linux's: the size of the surface a picture can be shown on, width then height */
            if (size < 8)
                return -EINVAL;
            if (!pi5_rtg_size())
                return -ENODEV;
            put_le(a, pi5_rtg_size() >> 16, 4);
            put_le(a + 4, pi5_rtg_size() & 0xffff, 4);
            return 0;
        case 0x7f: {    /* not one of Linux's: the picture in a buffer goes to the screen (gpu_show) */
            /* handle, bytes from row to row, width, height, x, y, bits: 1 the rows run from the bottom, 2 not
               before the jobs given so far are drawn (the call does not wait for that), 4 in the middle of the
               whole surface instead of at x, y of the guest's screen, 8 nothing is shown and the guest has its
               screen back */
            const uint32_t stride = le(a + 4, 4), width = le(a + 8, 4), height = le(a + 12, 4), bits = size < 28 ? 0 : le(a + 24, 4);
            uint32_t pitch;

            handle = le(a, 4);
            if (size < 28)
                return -EINVAL;
            if (bits & 8) {
                gpu.show.on = 0;
                pi5_rtg_hole_off();
                return 0;
            }
            /* A picture that still waits goes to the screen first: the program is held to what the GPU draws,
               and no picture is dropped for a newer one that then waits in its turn. */
            while (gpu.show.on && gpu.state == 1)
                gpu_step(1);
            gpu_step(0);
            if (!(bits & 2) && gpu_idle())
                return -EIO;
            if (gpu.done == gpu.started)
                return gpu_show(handle, stride, width, height, le(a + 16, 4), le(a + 20, 4), bits);
            if (handle - 1 >= user.buffers || user.buffer[handle - 1].free || !width || !height || width > 4096 || height > 4096 ||
                stride < width * 4 || (uint64_t)stride * height > user.buffer[handle - 1].size)
                return -EINVAL;
            if (!(bits & 4 ? pi5_rtg_whole(width, height, &pitch) : pi5_rtg_hole(le(a + 16, 4), le(a + 20, 4), width, height, &pitch)))
                return -ENODEV;
            gpu.show.on = 1, gpu.show.after = gpu.started, gpu.show.handle = handle, gpu.show.stride = stride;
            gpu.show.width = width, gpu.show.height = height, gpu.show.x = le(a + 16, 4), gpu.show.y = le(a + 20, 4), gpu.show.bits = bits;
            return 0;
        }
#endif
        case 0x44:  /* GET_PARAM */
            if (size < 16)
                return -EINVAL;
#if USER_BO_MB
            if (gpu.state == 1 && le(a, 4) < 7) {   /* what this GPU says of itself */
                static const uint64_t where[] = { GPU_HUB + 4, GPU_HUB + 12, GPU_HUB + 16, GPU_HUB + 20, GPU_CORE, GPU_CORE + 4, GPU_CORE + 8 };

                put_le(a + 8, gpu_reg(where[le(a, 4)]), 8);
                return 0;
            }
#endif
            put_le(a + 8, le(a, 4) < sizeof(param) / sizeof(*param) ? param[le(a, 4)] : 0, 8);
            return 0;
    }
    {   /* said once for each call in a row: Mesa asks for the TFU at every picture read back, and falls back to drawing */
        static uint64_t said;

        if (said != command)
            kprintf("[USER] V3D: call %x is not there\n", (unsigned)command);
        said = command;
    }
    return -EINVAL;
}

static int64_t system_call(uint64_t *x)
{
    struct file *f;
    int file;

    uint64_t before, after;

    /* The core's other work (the guest's screen, its network) four thousand times a second at most: a program
       that makes system calls all the time would otherwise spend a good part of its time there (measured: 18 %). */
    __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(before));
    user.calls++;
    user_host_mark = (uint32_t)user.calls << 12 | (x[8] & 0xfff);
    if (before >= user.tick_due) {
        uint64_t hz;

        __asm__ volatile("mrs %0, CNTFRQ_EL0":"=r"(hz));
        user_host_stage = 2;
        if (user_host_tick && user_host_tick()) {
            kprintf("[USER] the program is stopped: its core has other work\n");
            leave(-2);
            return 0;
        }
        user_host_stage = 1;
        __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(after));
        user.tick_ticks += after - before;
        user.tick_due = after + hz / 4000;
    }
#if USER_BO_MB
    if (gpu.renders || gpu.show.on)     /* pictures move on: the next is started, one that waited goes to the screen */
        gpu_step(0);
#endif
    switch (x[8]) {
        case 64:    /* write */
        case 66: {  /* writev */
            int64_t total = 0;

            if (x[0] != 1 && x[0] != 2)
                return -EBADF;
            for (uint64_t i = 0; i < (x[8] == 64 ? 1 : x[2]); i++) {
                const uint8_t *v = x[8] == 64 ? NULL : at(x[1] + 16 * i, 16);
                const uint64_t length = v ? le(v + 8, 8) : x[2];
                const uint8_t *text = at(v ? le(v, 8) : x[1], length);

                if (!text || (x[8] == 66 && !v))
                    return -EFAULT;
                console(text, length);
                total += length;
            }
            return total;
        }
        case 93: case 94:   /* exit, exit_group */
            leave((int)x[0]);
            return 0;
        case 214:   /* brk */
            if (x[0] >= user.brk_min && x[0] <= user.map)
                user.brk = x[0];
            if (user.brk > user.brk_most)
                user.brk_most = user.brk;
            return user.brk;
        case 222:   /* mmap */
            return map(x);
        case 215: case 226: case 233:   /* munmap, mprotect, madvise */
            return 0;

        case 56:    /* openat */
            file = named(x[0], x[1], 1);
            return file < 0 ? -ENOENT : open_fd(file);
        case 57:    /* close */
            if ((uint32_t)x[0] >= 3 && (uint32_t)x[0] < FDS)
                user.fd[(uint32_t)x[0]].file = 0;
            return 0;
        case 25:    /* fcntl: a copy of the descriptor (F_DUPFD, F_DUPFD_CLOEXEC), everything else is taken as done */
            if (x[1] != 0 && x[1] != 1030)
                return 0;
            if (!(f = file_of(x[0])))
                return -EBADF;
            file = open_fd(f - user.file);
            if (file >= 0)
                user.fd[file].at = user.fd[x[0]].at;
            return file;
        case 63:    /* read */
        case 67: {  /* pread64 */
            uint8_t *to = at(x[1], x[2]);
            uint64_t n;

            if (!(f = file_of(x[0])))
                return x[0] < 3 ? 0 : -EBADF;
            if (!to)
                return -EFAULT;
            n = copy(f, x[8] == 63 ? user.fd[x[0]].at : x[3], to, x[2]);
            if (x[8] == 63)
                user.fd[x[0]].at += n;
            return n;
        }
        case 62:    /* lseek */
            if (!(f = file_of(x[0])))
                return -EBADF;
            return user.fd[x[0]].at = x[2] == 0 ? x[1] : x[2] == 1 ? user.fd[x[0]].at + x[1] : f->size + x[1];
        case 80:    /* fstat */
            if (x[0] >= FDS || !user.fd[x[0]].file)
                return -EBADF;
            return put_stat(x[1], file_of(x[0]));
        case 79:    /* newfstatat; with an empty path it is the descriptor itself */
            if ((x[3] & 0x1000) && text_at(x[1]) && !*text_at(x[1]))
                return x[0] < FDS && user.fd[x[0]].file ? put_stat(x[2], file_of(x[0])) : -EBADF;
            file = named(x[0], x[1], !(x[3] & 0x100));
            return file < 0 ? -ENOENT : put_stat(x[2], &user.file[file]);
        case 48:    /* faccessat */
            return named(x[0], x[1], 1) < 0 ? -ENOENT : 0;
        case 78: {  /* readlinkat */
            uint64_t length;
            uint8_t *to;

            file = named(x[0], x[1], 0);
            if (file < 0 || user.file[file].type != '2')
                return file < 0 ? -ENOENT : -EINVAL;
            length = strlen(user.file[file].link);
            if (length > x[3])
                length = x[3];
            if (!(to = at(x[2], length)))
                return -EFAULT;
            memcpy(to, user.file[file].link, length);
            return length;
        }
        case 61: {  /* getdents64: the files right inside the directory, the descriptor's place counts them */
            uint64_t used = 0;
            unsigned dir;

            if (!(f = file_of(x[0])) || f->type != '5')
                return f ? -ENOTDIR : -EBADF;
            dir = strlen(f->name);
            for (int i = user.fd[x[0]].at; i < user.files; i++, user.fd[x[0]].at++) {
                const struct file *e = &user.file[i];
                const char *tail;
                unsigned length, record;
                uint8_t *to;

                if (!e->name[0] || strlen(e->name) <= dir || !same(e->name, f->name, dir) || (dir && e->name[dir] != '/'))
                    continue;
                tail = e->name + dir + (dir ? 1 : 0);
                length = strlen(tail);
                record = (19 + length + 1 + 7) & ~7u;
                if (has_slash(tail))
                    continue;       /* deeper than this directory */
                if (used + record > x[2])
                    break;
                if (!(to = at(x[1] + used, record)))
                    return -EFAULT;
                bzero(to, record);
                put_le(to, i + 1, 8);
                put_le(to + 8, i + 1, 8);
                put_le(to + 16, record, 2);
                to[18] = e->type == '5' ? 4 : e->type == '2' ? 10 : e->type == '3' ? 2 : 8;
                memcpy(to + 19, tail, length);
                used += record;
            }
            return used;
        }
        case 17: {  /* getcwd */
            uint8_t *to = at(x[0], 2);

            if (!to || x[1] < 2)
                return -EFAULT;
            to[0] = '/', to[1] = 0;
            return 2;
        }

        case 101: case 115: {   /* nanosleep, clock_nanosleep: waits here, at most 10 ms. Limit: the core is not put to sleep. */
            const uint8_t *ts = at(x[x[8] == 101 ? 0 : 2], 16);
            uint64_t start, now, hz, ns;

            if (!ts)
                return -EFAULT;
            ns = le(ts, 8) ? 10000000 : le(ts + 8, 8) < 10000000 ? le(ts + 8, 8) : 10000000;
            __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0":"=r"(start), "=r"(hz));
            do {
                if (user_host_tick && user_host_tick()) {
                    leave(-2);
                    break;
                }
                __asm__ volatile("yield; mrs %0, CNTPCT_EL0":"=r"(now));
            } while ((now - start) * 1000000000ull / hz < ns);
            return 0;
        }
        case 113: { /* clock_gettime: every clock is the time since the Pi started */
            uint8_t *ts = at(x[1], 16);
            uint64_t ticks, hz;

            if (!ts)
                return -EFAULT;
            __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0":"=r"(ticks), "=r"(hz));
            put_le(ts, ticks / hz, 8);
            put_le(ts + 8, (ticks % hz) * 1000000000ull / hz, 8);
            return 0;
        }
        case 160: { /* uname: the C library checks the release */
            uint8_t *u = at(x[0], 390);

            if (!u)
                return -EFAULT;
            bzero(u, 390);
            memcpy(u, "Linux", 5); memcpy(u + 65, "amipi603", 8); memcpy(u + 130, "6.6.0", 5);
            memcpy(u + 195, "#1", 2); memcpy(u + 260, "aarch64", 7);
            return 0;
        }
        case 179: { /* sysinfo: the block is all the memory there is */
            uint8_t *s = at(x[0], 112);

            if (!s)
                return -EFAULT;
            bzero(s, 112);
            put_le(s + 32, USER_SIZE, 8);
            put_le(s + 40, user.map - user.brk, 8);
            put_le(s + 104, 1, 4);
            return 0;
        }
        case 123: { /* sched_getaffinity: one processor */
            uint8_t *mask = at(x[2], 8);

            if (!mask || x[1] < 8)
                return -EINVAL;
            put_le(mask, 1, 8);
            return 8;
        }
        case 98:    /* futex: one thread, nobody to wait for and nobody to wake */
            return (x[1] & 0x7f) == 0 ? -EAGAIN : 0;
        case 96: case 172: case 178:    /* set_tid_address, getpid, gettid */
            return 1;
        case 174: case 175: case 176: case 177:     /* user and group, real and effective */
        case 134: case 135:                         /* signal handlers and masks: there are no signals */
            return 0;
        case 29:    /* ioctl: the V3D device; no file is a terminal */
            f = file_of((uint32_t)x[0]);    /* a descriptor is 32 bits; the rest of the register is not the caller's to set */
            if (!f || f->type != '3' || (f->device >> 8) != 226)
                kprintf("[USER] ioctl %x on descriptor %x%08x: %s\n", (unsigned)x[1], (unsigned)(x[0] >> 32), (unsigned)x[0],
                        f ? "not the V3D device" : "not open");
#if USER_HOST_TRACE     /* a trial: the calls to the GPU's device from the first job on, and what they gave */
            if (f && f->type == '3' && (f->device >> 8) == 226 && ((x[1] & 0xff) == 0x40 || user.submits) && user.traced < 80) {
                int64_t result;

                kprintf("[USER] ioctl %02x:", (unsigned)(x[1] & 0xff));
                result = v3d(x[1], x[2], f - user.file);
                kprintf(" %d (irq %08x, %d waiting)\n", (int)result, gpu_reg(GPU_CORE + INT_STS), gpu.renders);
                user.traced++;
                return result;
            }
#endif
            return f && f->type == '3' && (f->device >> 8) == 226 ? v3d(x[1], x[2], f - user.file) : -ENOTTY;
        case 73: {  /* ppoll: every descriptor is ready for what is asked of it, once the picture being drawn is drawn */
            uint8_t *fds = at(x[0], x[1] * 8);

#if USER_BO_MB
            gpu_idle();
#endif
            if (!fds || x[1] > FDS)
                return -EFAULT;
            for (uint64_t i = 0; i < x[1]; i++)
                put_le(fds + i * 8 + 6, le(fds + i * 8 + 4, 2) & 5, 2);
            return x[1];
        }
        case 99: case 261: case 278: case 293:  /* set_robust_list, prlimit64, getrandom, rseq: the C library copes */
            return -ENOSYS;
    }
    kprintf("[USER] system call %d is not there\n", (int)x[8]);
    return -ENOSYS;
}

int user_host_exception(uint64_t *ctx)
{
    uint64_t esr, elr, far, core;

    __asm__ volatile("mrs %0, MPIDR_EL1":"=r"(core));
    if (user.state != 1 || core != user.core)
        return 0;
    __asm__ volatile("msr TTBR0_EL1, %0; isb"::"r"(user.shared));
    __asm__ volatile("mrs %0, ESR_EL1; mrs %1, ELR_EL1; mrs %2, FAR_EL1":"=r"(esr), "=r"(elr), "=r"(far));

    if ((esr >> 26) == 0x15) {
        user_host_stage = 1;
        ctx[0] = system_call(ctx);
        user_host_stage = 0;
    }
    else {
        kprintf("[USER] fault: ESR=%p ELR=%p FAR=%p\n", (void *)esr, (void *)elr, (void *)far);
        leave(-1);
    }

    if (user.state == 2) {      /* return into the firmware where it entered the program */
        ctx[0] = user.code;
        __asm__ volatile("msr ELR_EL1, %0; msr SPSR_EL1, %1"::"r"((uint64_t)(uintptr_t)user_back), "r"(user_save[13]));
    }
    else {
        __asm__ volatile("msr TTBR0_EL1, %0; isb"::"r"(user.ttbr));
    }
    return 1;
}

#endif
