/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#pragma once

#include <stdint.h>

namespace Emu68::PPC {

// Integer-only counterpart of Emit::resolveFPRF, used after saving the live host registers.
inline uint32_t classifyFPRF(uint64_t bits, uint32_t minimum_normal)
{
    const uint32_t exponent = (bits >> 52) & 0x7ff;
    const uint32_t negative = bits >> 63;
    const uint32_t normal = 4u << negative;

    if (exponent == 0x7ff) {
        return (bits << 12) ? 0x11 : normal | 1;
    }
    if ((bits << 1) == 0) {
        return 2 | (negative << 4);
    }
    return normal | (exponent < minimum_normal ? 0x10 : 0);
}

} // namespace Emu68::PPC
