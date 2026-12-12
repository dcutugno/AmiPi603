/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include "rtg3d.h"
#include "../raspi/v3d_job.h"
uint32_t rtg3dV3dExecute(uint32_t ea, uint32_t bytes, Rtg3dMap map, uint8_t* const* video);
void rtg3dV3dReset(void);
uint32_t rtg3dV3dQuery(uint32_t selector);
void rtg3dV3dStats(void);

void rtg3dV3dDirect(unsigned enable);
