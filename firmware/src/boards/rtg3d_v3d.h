/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/. */
#pragma once
#include "rtg3d.h"
#include "../raspi/v3d_job.h"
uint32_t rtg3dV3dExecute(uint32_t ea, uint32_t bytes, Rtg3dMap map, uint8_t* const* video);
void rtg3dV3dReset(void);
#if PPC_V3D_PREPARE
unsigned rtg3dV3dPrepare(void);
#endif
uint32_t rtg3dV3dQuery(uint32_t selector);
void rtg3dV3dStats(void);

void rtg3dV3dDirect(unsigned enable);

#if PI5_V3D
unsigned rtgComposite(const unsigned *args, Rtg3dMap map, uint8_t *const *pages);
#endif
