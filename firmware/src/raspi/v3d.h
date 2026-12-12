/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#pragma once

#include <stdint.h>

// Housekeeper core 2 only. 0=all, 1=ident, 2=mmu, 3=clear, 4=triangle, 5=depth/Gouraud, 6=texture, 7=blend/formats, 8=benchmark, 9=guest backend statistics. Return 0 on success.
uint8_t v3dExperiment(unsigned step);
