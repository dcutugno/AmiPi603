/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#pragma once

#include <stdint.h>

namespace Emu68::PPC {

enum : uint8_t { FLAG_CR0 = 1, FLAG_CA = 2, FLAG_OV = 4, FLAG_BARRIER = 128 };

// Only these emitters are allowed in a straight-line proof. Everything else is a
// reader/barrier, including invalid encodings, memory, FP, traps and all branches.
// SO is deliberately absent: an OE instruction must always accumulate sticky SO.
inline uint8_t flagWrites(uint32_t opcode)
{
    const unsigned primary = opcode >> 26;
    const unsigned xo = (opcode >> 1) & 1023;
    const uint8_t rc = (opcode & 1) ? FLAG_CR0 : 0;
    switch (primary) {
        case 14: case 24: case 25: case 26: case 27:
            return 0;
        case 15:
            // lis can fuse the next instruction. The translator records only the
            // first local-state slot, but its stop heuristic reads count - 1.
            // Do not prove liveness across that potentially different unit boundary.
            return (opcode & 0x001f0000) ? 0 : FLAG_BARRIER;
        case 20: case 21:
            return rc;
        case 31:
            switch (xo) {
                case 28: case 316: case 444: // and, xor, or (including mr)
                    // Clearing Rc must not turn or. r27,r27,r27 into the yield hint.
                    if ((opcode & ~1u) == 0x7f7bdb78u) {
                        return FLAG_BARRIER;
                    }
                    return rc;
                case 8: case 10: case 520: case 522: // subfc, addc, with or without OE
                    return rc | FLAG_CA | ((opcode & 1024) ? FLAG_OV : 0);
                case 40: case 266: case 552: case 778: // subf, add, with or without OE
                    return rc | ((opcode & 1024) ? FLAG_OV : 0);
                default:
                    return FLAG_BARRIER;
            }
        default:
            return FLAG_BARRIER;
    }
}

// 'remaining' includes the current instruction. 'entry' is the unit entry PC:
// reaching it can close an unrolled loop before the next instruction is emitted.
// fetch must obey PPC_FETCH32's address/endianness rules. No unchecked page is read.
template<class Fetch>
uint8_t deadFlagWrites(uint32_t pc, uint32_t entry, uint32_t remaining, uint32_t opcode, Fetch fetch)
{
    uint8_t pending = flagWrites(opcode);
    if (pending & FLAG_BARRIER) {
        return 0;
    }
    uint8_t dead = 0;
    // Bound translation work even with a very large instruction-depth setting.
    for (unsigned distance = 1; pending && distance < remaining && distance <= 32; ++distance) {
        const uint32_t next = pc + 4 * distance;
        if (((next ^ pc) >> 12) || next == entry) {
            break;
        }
        const uint8_t writes = flagWrites(fetch(next));
        if (writes & FLAG_BARRIER) {
            break;
        }
        dead |= pending & writes;
        pending &= ~writes;
    }
    return dead;
}

} // namespace Emu68::PPC
