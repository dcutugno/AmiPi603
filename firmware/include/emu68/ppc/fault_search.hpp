/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at https://mozilla.org/MPL/2.0/.
*/
#pragma once
#include <stdint.h>

namespace Emu68::PPC {

// faultEnd appends non-overlapping ranges in code order. ARM word offsets
// between ranges have no stub. The guest PC can repeat in unrolled loops.
template<bool Search>
inline const uint32_t *findFaultRow(const uint32_t *rows, uint32_t count, uint32_t offset)
{
    if (Search && count > 8 && offset < rows[1])
        return offset >= rows[0] ? rows : nullptr;
    while (Search && count > 8) {
        const uint32_t mid = count / 2;
        const uint32_t *row = rows + 4 * mid;
        if (offset >= row[1]) {
            rows = row + 4;
            count -= mid + 1;
        } else {
            count = mid + 1;
        }
    }
    for (; count; --count, rows += 4) {
        if (offset >= rows[0] && offset < rows[1])
            return rows;
    }
    return nullptr;
}

} // namespace Emu68::PPC
