/* SPDX-License-Identifier: MPL-2.0 */
#ifndef AMIGAPPC_P96_H
#define AMIGAPPC_P96_H
#include <stddef.h>
#include <libraries/Picasso96.h>
#include <exec/interrupts.h>
#include <exec/semaphores.h>
#include <graphics/view.h>
#include <devices/timer.h>
/* Select ordinary PPC C parameters for the public PiStorm P96 layouts. */
#define __STORMGCC__ 1
#pragma pack(push,2)
#define timeval TimeVal
#include "boardinfo.h"
#undef timeval
#pragma pack(pop)
_Static_assert(offsetof(struct BoardInfo, MemoryBase)==4, "BoardInfo MemoryBase");
_Static_assert(offsetof(struct BoardInfo, SetSwitch)==282, "BoardInfo SetSwitch");
_Static_assert(offsetof(struct BoardInfo, SetInterrupt)==350, "BoardInfo SetInterrupt");
_Static_assert(offsetof(struct ModeInfo, Width)==18, "ModeInfo Width");
_Static_assert(offsetof(struct ModeInfo, PixelClock)==44, "ModeInfo PixelClock");
#endif
