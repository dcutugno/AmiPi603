/*
 * Read-only RP1 xHCI diagnostics. No controller ownership or DMA required.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#ifndef XHCI_PROBE_TEST
#include "config.h"
#endif
#if PPC_BOARD && PI5_USB_PROBE
#ifndef XHCI_PROBE_TEST
#include "bcm2712_rp1.h"
#endif

/* 0xf70400 and 0xf70480. Expose a fixed register list, never a raw window. */
uint32_t pi5_usb_probe(unsigned offset, int size, int write)
{
    if (write || size != 4 || (offset & 3)) return 0;
    uintptr_t base = BCM2712_RP1_BAR1_VA + ((offset & 128) ? 0x300000 : 0x200000);
    unsigned index = (offset & 127) / 4;
    if (index == 0) return 0x58503531; /* XP51 */
    if (index <= 7) return rd32le(base + (index - 1) * 4);
    unsigned cap = rd32le(base), op = cap & 255;
    if (op < 32 || (op & 3) || cap == ~0u || (cap >> 16) < 0x100) return 0;
    if (index <= 10) return rd32le(base + op + (index - 8) * 4);
#if PI5_USB
    if (index >= 11 && index <= 15) {
        extern uint32_t pi5_usb_status(unsigned, unsigned);
        return pi5_usb_status((offset >> 7) & 1, index - 11);
    }
#endif
#if PI5_USB_CYCLE
    if (index >= 28 && index <= 30 && !(offset & 128) && (rd32le(base + 4) >> 24) <= 12) {
        extern uint32_t pi5_usb_trace(unsigned);
        return pi5_usb_trace(index - 28);
    }
#endif
#if PI5_USB_SECTORS
    if (index == 31 && !(offset & 128) && (rd32le(base + 4) >> 24) < 16) {
        extern uint32_t pi5_usb_read_report(void);
        return pi5_usb_read_report();
    }
#endif
    if (index >= 16 && index - 16 < (rd32le(base + 4) >> 24))
        return rd32le(base + op + 0x400 + 16 * (index - 16));
    return 0;
}
#endif
