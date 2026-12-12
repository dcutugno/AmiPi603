/* SPDX-License-Identifier: MPL-2.0 */
/*
LRU cache test: repeated insertion must stay within four ways of a set.
The last four entries remain searchable and the adjacent set is unchanged.
The previous reset after current >> WAY_COUNT put entry five in the next set.
*/
#include <cstdio>
#include <emu68/LRUCache>
using namespace Emu68;
static LRUCache c;
int main()
{
    uint32_t code[8];
    c.invalidateAll();
    const uint32_t set = 7, step = SET_COUNT * 4;          /* klucze tego samego zbioru co 4 * SET_COUNT */
    uint32_t neighbour = (set + 1) * 4;
    c.insertBlock(neighbour, &code[7]);
    int missed = 0;
    for (int round = 0; round < 200; round++) {
        uint32_t key = set * 4 + (round % 5) * step + (round & 3) % 2;    /* tez z bitami trybu */
        if (!c.findBlock(key)) { missed++; c.insertBlock(key, &code[round % 5]); }
        if (c.findBlock(key) != &code[round % 5]) { printf("FAIL: key %08x not found right after insertion (round %d)\n", key, round); return 1; }
        if (c.findBlock(neighbour) != &code[7]) { printf("FAIL: the neighbouring set was overwritten (round %d)\n", round); return 1; }
    }
    /* four keys in four ways: no misses after warm-up */
    c.invalidateAll();
    for (int round = 0; round < 100; round++) {
        uint32_t key = set * 4 + (round % 4) * step;
        if (!c.findBlock(key)) { if (round >= 4) { printf("FAIL: miss with four keys in four ways (round %d)\n", round); return 1; } c.insertBlock(key, code); }
    }
    printf("OK: %d misses of 200 with five keys in four ways\n", missed);
    return 0;
}
