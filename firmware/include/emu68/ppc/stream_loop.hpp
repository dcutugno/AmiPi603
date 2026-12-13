/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#pragma once

#include <stdint.h>

namespace Emu68::PPC {

// Only inspect instructions already translated on the first pass. Do not fetch
// past a page boundary or speculate that a guest pointer refers to normal RAM.
struct StreamLoop {
    bool eligible = true;
    bool memory = false;
    bool counted = false;

    void observe(uint32_t index, uint32_t opcode)
    {
        if (!eligible)
            return;
        if (counted || index >= 16) {
            eligible = false;
            return;
        }
        switch (opcode >> 26) {
            case 32: case 36: // lwz, stw
                memory = true;
                break;
            case 14: // addi
                break;
            case 21: // rlwinm without Rc
                eligible = !(opcode & 1);
                break;
            case 31: // add without OE or Rc
                eligible = (opcode & 0x7ff) == (266 << 1);
                break;
            case 16: // relative bdnz to the first instruction, no link
                counted = opcode == (0x42000000u | ((0u - index * 4) & 0xffff));
                eligible = counted;
                break;
            default:
                eligible = false;
        }
    }

    bool matches() const { return eligible && memory && counted; }
};

} // namespace Emu68::PPC
