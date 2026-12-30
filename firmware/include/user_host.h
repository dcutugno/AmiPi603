/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#ifndef _USER_HOST_H
#define _USER_HOST_H

#include <stdint.h>
#include "config.h"

/* With a GPU (BCM2712) the buffers of the V3D device have a zone of their own after the program's block */
#ifndef USER_BO_MB
#ifdef BCM2712
#define USER_BO_MB  128
#else
#define USER_BO_MB  0
#endif
#endif
/* Beside a board (PPC_BOARD): where the program's block (USER_HOST_AT), the unpacked archive (USER_HOST_ARCHIVE_AT,
   USER_HOST_ARCHIVE_MB of room) and the zone (USER_ZONE_AT) are in the Pi's memory.
   Limit: fixed places which nothing else in that configuration uses. */
#define USER_HOST_ARCHIVE_MB 32
#if BPPC_LOW_HOST
/* The large layout of the Pi 5 (see BPPC_LOW_HOST in config.h): the board has the Pi's second block up to 0x7c000000,
   the extra memory of the PPC the first one from BPPC_EXTRA_PA, the firmware the end of the first one. What is left:
   16 MiB..BPPC_EXTRA_PA for the program and the archive, and the 56 MiB behind the board for the zone. */
#define USER_HOST_AT 0x01000000ull
#define USER_HOST_ARCHIVE_AT (USER_HOST_AT + ((uint64_t)USER_HOST_MB << 20))
#define USER_ZONE_AT (0x40000000ull + BPPC_RAM_SIZE)
#elif BPPC_EXTRA_RAM
/* The large layout of the Pi 4 (see BPPC_EXTRA_RAM in config.h): the board has the Pi's first block, the extra memory
   of the PPC the start of the second one, the firmware its end. Between the two, with 2 GB: 184 MiB. */
#define USER_HOST_AT ((uint64_t)BPPC_EXTRA_PA + BPPC_EXTRA_RAM)
#define USER_ZONE_AT (USER_HOST_AT + ((uint64_t)USER_HOST_MB << 20))
#define USER_HOST_ARCHIVE_AT (USER_ZONE_AT + ((uint64_t)USER_BO_MB << 20))
#elif PPC_BOARD && !defined(BCM2712) && !PISTORM_BRIDGE
/* The small layout of the Pi 4 (a Pi with 1 GB): the board has the Pi's memory from 0, its hole and the USB host's 2 MiB
   follow (BPPC_HOLE_HOST and BPPC_USB_ARENA_PA in config.h), the firmware the end. Between the two: about 226 MiB with
   512 MiB of board memory. aarch64/start.c compares it with what the Pi has and leaves the program out if it is less. */
#define USER_HOST_AT ((uint64_t)BPPC_USB_ARENA_PA + 0x00200000ull)
#define USER_ZONE_AT (USER_HOST_AT + ((uint64_t)USER_HOST_MB << 20))
#define USER_HOST_ARCHIVE_AT (USER_ZONE_AT + ((uint64_t)USER_BO_MB << 20))
#define USER_HOST_IN_FIRST_BLOCK 1
#else
#define USER_HOST_AT 0x08000000ull
#define USER_ZONE_AT (USER_HOST_AT + ((uint64_t)USER_HOST_MB << 20))
#define USER_HOST_ARCHIVE_AT (USER_ZONE_AT + ((uint64_t)USER_BO_MB << 20))
#endif
#define USER_HOST_END (USER_HOST_ARCHIVE_AT + ((uint64_t)USER_HOST_ARCHIVE_MB << 20))

/* A static little-endian AArch64 program (ELF, Linux system call numbers) run at user level under the firmware. */
int user_host_is_program(const void *image, uintptr_t size);
const void *user_host_file(const void *image, uintptr_t size, const char *name, uintptr_t *length);  /* a file of the archive, NULL if none */
int user_host_run(const void *image, uintptr_t size, uintptr_t memory);       /* its exit code, -1 if it could not be loaded or it faulted */
void user_host_keep(const void *image, uintptr_t size);     /* a program or archive, plain or gzip, for user_host_held() */
void user_host_unpack(void);                                /* a gzip one goes to USER_HOST_ARCHIVE_AT: before that memory's source is given away */
void user_host_held(int (*tick)(void));                     /* runs it if asked for; tick: this core's other duties, not 0 ends the program */
uint32_t user_host_port(unsigned r, int write, uint32_t value);     /* registers 61 (the shared memory) and 62 (asks for a run, tells how it went) */
int user_host_exception(uint64_t *ctx);                     /* from the vector of the lower level: 1 if it was the program's */

#endif
