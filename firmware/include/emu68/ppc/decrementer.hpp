/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>

namespace Emu68::PPC {
/* Single PPC core. Serialize writes and timer IRQs on that core. The guest
   counter wraps every 2^32 guest ticks. Its phase is independent of TB writes. */
struct Decrementer {
    uint32_t bias;
    uint32_t scale;      // zero until the first mtdec
    uint64_t deadline;   // host tick at which zero has been crossed

    uint32_t read(uint64_t now) const {
        return bias - uint32_t(now) * scale;
    }

    void arm(uint64_t now) {
        // First host sample with elapsed guest ticks strictly greater than DEC.
        deadline = now + uint64_t(read(now) / scale) + 1;
    }

    bool write(uint64_t now, uint32_t value, uint32_t multiplier) {
        // A pending expiration can race a rewrite before the IRQ is serviced.
        const bool event = scale && (now >= deadline ||
            (!(read(now) & 0x80000000u) && (value & 0x80000000u)));
        scale = multiplier;
        bias = value + uint32_t(now) * scale;
        arm(now);
        return event;
    }

    bool expire(uint64_t now) {
        if (!scale || now < deadline) return false;
        // Recompute from the guest phase, not from interrupt latency.
        arm(now);
        return true;
    }
};
}
