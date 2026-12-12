/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. See http://mozilla.org/MPL/2.0/. */
#include <emu68/ppc/flag_liveness.hpp>
#include <assert.h>
#include <stdio.h>
#include <vector>
using namespace Emu68::PPC;

static constexpr uint32_t xo(unsigned n, bool rc = false)
{
    return (31u << 26) | (16u << 21) | (14u << 16) | (15u << 11) | (n << 1) | rc;
}

static uint8_t scan(std::vector<uint32_t> code, unsigned remaining = 100,
                    uint32_t pc = 0x1000, uint32_t entry = 0x1000)
{
    return deadFlagWrites(pc, entry, remaining, code[0], [&](uint32_t address) {
        assert((address >> 12) == (pc >> 12));
        const unsigned index = (address - pc) / 4;
        assert(index < code.size());
        return code[index];
    });
}

int main()
{
    const uint32_t record = xo(444, true), all = xo(522, true);
    assert(scan({record, 0x38630001, record}) == FLAG_CR0);
    assert(scan({record, 0x3ce01234, 0x60e75678, record}) == 0); // Fused lis/ori barrier.
    assert(scan({record, 0x3ce71234, record}) == FLAG_CR0); // addis with nonzero rA is one instruction.
    assert(scan({all, xo(10), xo(552, true)}) == (FLAG_CR0 | FLAG_CA | FLAG_OV));
    assert(scan({all, record, xo(552), 0}) == (FLAG_CR0 | FLAG_OV));
    assert(scan({record}, 1) == 0);
    assert(scan({record, 0x38630001}, 2) == 0);
    assert(scan({record}, 100, 0x1ffc, 0x1000) == 0);
    assert(scan({record}, 100, 0xfffffffc, 0xfffff000) == 0);
    assert(scan({record}, 100, 0x1000, 0x1004) == 0);
    // Every non-whitelisted primary opcode is a barrier, including memory and FP.
    for (unsigned primary = 0; primary < 64; ++primary) {
        if (primary == 14 || (primary >= 24 && primary <= 27) ||
            primary == 20 || primary == 21) {
            continue;
        }
        assert(scan({all, primary << 26, all}) == 0);
    }
    // Exhaust the XO decoder: CA readers, SPR/CR readers, traps, cache ops and invalids stop the scan.
    for (unsigned n = 0; n < 1024; ++n) {
        const bool allowed = n == 28 || n == 316 || n == 444 || n == 8 || n == 10 ||
            n == 520 || n == 522 || n == 40 || n == 266 || n == 552 || n == 778;
        assert(bool(flagWrites(xo(n)) & FLAG_BARRIER) == !allowed);
        if (!allowed) {
            assert(scan({all, xo(n), all}) == 0);
        }
    }
    assert(scan({record, 0x7f7bdb79, record}) == 0);
    std::vector<uint32_t> long_run(34, 0x38630001);
    long_run[0] = record;
    long_run[33] = record;
    assert(scan(long_run) == 0);
    long_run[32] = record;
    assert(scan(long_run) == FLAG_CR0);
    puts("PASS flag liveness: decoder, readers, faults, page, entry, depth, scan limit");
}
