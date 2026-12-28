/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#ifndef _SMALL_BOARD_H
#define _SMALL_BOARD_H

#include "config.h"

/* See src/aarch64/small_board.c. The offset is a multiple of 2 MiB, so the second kernel lies as if loaded alone. */
#if BPPC_EXTRA_RAM && !defined(BCM2712) && !PISTORM_BRIDGE
#define SMALL_KERNEL            1
#else
#define SMALL_KERNEL            0
#endif
#define SMALL_KERNEL_OFFSET     0x00800000u
#define SMALL_BOARD_NEEDS       0x80000000u     /* 2 GB: the board, the extra memory, the GL host and the firmware */

#endif
