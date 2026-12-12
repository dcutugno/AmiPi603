/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#include <emu68/ppc/fprf.hpp>
#include <cassert>
#include <cstdio>

int main()
{
    struct Case {
        uint64_t bits;
        uint32_t double_class;
        uint32_t single_class;
    };
    const Case cases[] = {
        {0x0000000000000000ULL, 0x02, 0x02},
        {0x8000000000000000ULL, 0x12, 0x12},
        {0x0000000000000001ULL, 0x14, 0x14},
        {0x8000000000000001ULL, 0x18, 0x18},
        {0x000fffffffffffffULL, 0x14, 0x14},
        {0x800fffffffffffffULL, 0x18, 0x18},
        {0x0010000000000000ULL, 0x04, 0x14},
        {0x8010000000000000ULL, 0x08, 0x18},
        {0x36a0000000000000ULL, 0x04, 0x14}, // Smallest single denormal, widened
        {0xb6a0000000000000ULL, 0x08, 0x18},
        {0x380fffffc0000000ULL, 0x04, 0x14}, // Largest single denormal, widened
        {0xb80fffffc0000000ULL, 0x08, 0x18},
        {0x3810000000000000ULL, 0x04, 0x04}, // Smallest single normal
        {0xb810000000000000ULL, 0x08, 0x08},
        {0x3ff0000000000000ULL, 0x04, 0x04},
        {0xbff0000000000000ULL, 0x08, 0x08},
        {0x7fefffffffffffffULL, 0x04, 0x04},
        {0xffefffffffffffffULL, 0x08, 0x08},
        {0x7ff0000000000000ULL, 0x05, 0x05},
        {0xfff0000000000000ULL, 0x09, 0x09},
        {0x7ff8000000000000ULL, 0x11, 0x11},
        {0xfff8000000000000ULL, 0x11, 0x11},
        {0x7ff0000000000001ULL, 0x11, 0x11},
        {0xffffffffffffffffULL, 0x11, 0x11}
    };
    for (const auto& test : cases) {
        assert(Emu68::PPC::classifyFPRF(test.bits, 1) == test.double_class);
        assert(Emu68::PPC::classifyFPRF(test.bits, 897) == test.single_class);
    }
    std::puts("PASS fprf C classifier: 48 class/boundary checks");
}
