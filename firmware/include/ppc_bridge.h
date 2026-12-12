/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#ifndef _PPC_BRIDGE_H
#define _PPC_BRIDGE_H

/*
    Test bench: the PPC core of this fork takes the place of the PowerPC plugin of an Amiga emulator (UAE). The guest
    RAM of the machine running the fork and the Amiga address space of the emulator are one shared file, so memory
    the emulator maps directly is at guest-physical address = Amiga address. Everything else (chipset, board
    registers) goes through a mailbox served by the plugin on the emulator side, see AmigaPPC tests/m4.

    The control page lives at BRIDGE_BASE in the shared file. It is an array of little-endian 32-bit words (the host
    order of the plugin). Only the side named in the comment writes a word.
*/

#define BRIDGE_BASE         0x7ff00000u
#define BRIDGE_MAGIC        0x42505043u     /* "BPPC" */
#define BRIDGE_MAX_REGIONS  300

enum {
    BR_MAGIC,           /* guest: BRIDGE_MAGIC once the PPC core is ready to take commands */
    BR_HID1,            /* host: value of HID1 after reset */
    BR_RUN,             /* host: 1 = the PPC runs, 0 = it is parked */
    BR_RESET_SEQ,       /* host: incremented to reset the PPC (takes effect when it runs next) */
    BR_EXT_IRQ,         /* host: level of the external interrupt line */
    BR_MAP_SEQ,         /* host: odd while the region table is rewritten, +2 for every change or flush request */
    BR_EVENT_SEQ,       /* host: incremented after any of the above changed */
    BR_PAUSED,          /* guest: 1 while parked */
    BR_REQ_SEQ,         /* guest: incremented to start an access, after the fields below are set */
    BR_ACK_SEQ,         /* host: copy of BR_REQ_SEQ once the access is done */
    BR_REQ_ADDR,        /* guest: Amiga address */
    BR_REQ_SIZE,        /* guest: 1, 2 or 4 */
    BR_REQ_WRITE,       /* guest: 1 = write */
    BR_REQ_DATA,        /* guest: value to write; host: value read */
    BR_REGION_COUNT,    /* host: number of directly mapped regions */
    BR_DUMP_SEQ,        /* host: incremented to make the guest print the state of the PPC on its console */
    BR_BREAK,           /* host: when a system call returns to this address, print registers and the call chain */
    BR_HALT,            /* host: a system call of the watched task made with this LR, or an exception (not a TLB miss) with
                           this SRR0, stops the PPC for good, so that the
                           memory of the guest can be dumped as it was at that moment */
    BR_WATCH,           /* host: units starting within 512 bytes from this address are recorded with registers ... */
    BR_WATCH_ARG,       /* ... when r3, r26 or r29 holds this value; the record is printed at the halt */
    BR_IPL,             /* host: interrupt level of the Amiga, 0-7 (PiStorm variant on the bench) */
    BR_BUS_RESET_SEQ,   /* guest: incremented to reset the Amiga (chipset) on the host side */
    BR_REGIONS = 32     /* host: three words per region: Amiga address, size, guest-physical address */
};

#endif /* _PPC_BRIDGE_H */
