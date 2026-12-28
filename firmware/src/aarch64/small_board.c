/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    One kernel file for every Raspberry Pi 4 and CM4. The kernel with 1584 MiB for AmigaOS needs a Pi with 2 GB; behind
    it, at SMALL_KERNEL_OFFSET of the same file, the release build puts the kernel with 512 MiB. _start asks here, before
    anything is written and with the MMU off, whether the Pi is too small for this kernel, and then goes on in the other
    one. A file without a second kernel works as before.
    No library, no globals and aligned accesses only: memory is Device memory while the MMU is off.
*/

#include <stdint.h>
#include "config.h"
#include "small_board.h"

#if SMALL_KERNEL

extern const uint32_t _boot[];

/* support.h reserves SIMD registers, which this file is built without */
#ifndef BE32
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define BE32(x) (x)
#else
#define BE32(x) __builtin_bswap32(x)
#endif
#endif

static int is(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

/* The end of the memory in the device tree of the Pi's firmware, 0 if the tree does not say */
uint64_t fdt_memory_end(const uint32_t *fdt)
{
    uint64_t end = 0;
    uint32_t address_cells = 2, size_cells = 1;
    int depth = 0, memory = 0;

    if (!fdt || ((uintptr_t)fdt & 3) || BE32(fdt[0]) != 0xd00dfeed)
        return 0;

    const uint32_t *p = fdt + BE32(fdt[2]) / 4, *last = fdt + BE32(fdt[1]) / 4;
    const char *strings = (const char *)fdt + BE32(fdt[3]);

    while (p < last) {
        const uint32_t token = BE32(*p++);

        if (token == 1) {                       /* a node starts: its name */
            const char *name = (const char *)p;
            const char *m = "memory";
            uint32_t n = 0;

            while (*m && name[n] == *m) m++, n++;
            memory = ++depth == 2 && !*m && (!name[n] || name[n] == '@');
            while (name[n]) n++;
            p += n / 4 + 1;
        }
        else if (token == 2) {
            depth--;
            memory = 0;
        }
        else if (token == 3) {                  /* a property: length, name, value */
            const uint32_t length = BE32(p[0]);
            const char *name = strings + BE32(p[1]);
            const uint32_t *v = p + 2;

            if (depth == 1 && length == 4 && is(name, "#address-cells"))
                address_cells = BE32(*v);
            else if (depth == 1 && length == 4 && is(name, "#size-cells"))
                size_cells = BE32(*v);
            else if (memory && is(name, "reg") && address_cells - 1 < 2 && size_cells - 1 < 2) {
                const uint32_t cells = address_cells + size_cells;

                for (uint32_t at = 0; at + cells <= length / 4; at += cells) {
                    uint64_t a = 0, s = 0;

                    for (uint32_t i = 0; i < address_cells; i++) a = (a << 32) | BE32(v[at + i]);
                    for (uint32_t i = 0; i < size_cells; i++) s = (s << 32) | BE32(v[at + address_cells + i]);
                    if (s && a + s > end) end = a + s;
                }
            }
            p = v + (length + 3) / 4;
        }
        else if (token != 4)                    /* the end, or not a device tree */
            break;
    }
    return end;
}

/* The address of the kernel to go on in, or 0 to stay in this one */
const uint32_t *small_board_kernel(const uint32_t *fdt)
{
    const uint32_t *other = _boot + SMALL_KERNEL_OFFSET / 4;
    const uint64_t end = fdt_memory_end(fdt);

    return end && end < SMALL_BOARD_NEEDS && BE32(other[14]) == 0x41524d64 ? other : 0;     /* "ARM\x64" of the image header */
}

#endif
