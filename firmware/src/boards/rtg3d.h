/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once

#include "rtg3d_protocol.h"

/* Returns a read mapping valid to the end of this 4K page, or NULL.
 * Mappings and video pages must remain stable throughout the synchronous call.
 * One context, non-reentrant. The caller owns/pins all 4096 video page pointers. */
typedef void* (*Rtg3dMap)(uint32_t ea, int write);
void rtg3dReset(void);
uint32_t rtg3dQuery(uint32_t selector);
uint32_t rtg3dExecute(uint32_t ea, uint32_t bytes, Rtg3dMap map, uint8_t* const* video_pages);
