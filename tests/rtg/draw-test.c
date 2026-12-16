/* SPDX-License-Identifier: MPL-2.0 */
/*
RTG drawing test: randomized fills, overlapping copies and inversion
compared with a simple reference. Run with draw.sh.
*/
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PAGES 4096
static uint8_t *pages[PAGES];
#include "drawing.inc"
#define SIZE (PAGES * 4096u)
static uint8_t backing[SIZE], model[SIZE], snap[SIZE], got[SIZE];
static int fullhd16(void)
{
    /* An even but non-word-aligned start, short tails and reversed host pages. */
    const uint32_t pitch = 3840, n = pitch * 1080, start = 4094;
    draw[DRAW_DST] = start; draw[DRAW_DST_PITCH] = pitch;
    draw[DRAW_BYTES] = pitch; draw[DRAW_ROWS] = 1080;
    for (unsigned v = 0; v < 3; v++) {
        uint16_t pen = v == 0 ? 0x07e0 : v == 1 ? 0xf81f : 0x5aa5;
        draw[DRAW_VALUE] = 0xabcd0000u | pen;
        if (!drawing(2)) return 0;
        for (unsigned j = start; j < start + n; j += 2) memcpy(model+j,&pen,2);
        for (unsigned p = 0; p < PAGES; p++)
            if (memcmp(pages[p],model+p*4096,4096)) return 0;
    }
    puts("PASS 1920x1080x16: non-word-aligned fills, pitch 3840, guards and split pages");
    return 1;
}
static int hd_blits(void)
{
    const uint32_t pitch = 7680, bytes = 4096, rows = 1024;
    const uint32_t base = 4092;
    const int deltas[] = {4, -4, 60, -60, 7680, -7680, 7684, -7684, 8294400, 0};
    for (unsigned i = 0; i < sizeof deltas / sizeof deltas[0]; i++) {
        uint32_t s = base + (deltas[i] < 0 ? -deltas[i] : 0), d = s + deltas[i];
        draw[DRAW_SRC] = s; draw[DRAW_DST] = d;
        draw[DRAW_SRC_PITCH] = draw[DRAW_DST_PITCH] = pitch;
        draw[DRAW_BYTES] = bytes; draw[DRAW_ROWS] = rows;
        memcpy(snap, model, SIZE);
        if (!drawing(1)) return 0;
        for (unsigned y = 0; y < rows; y++)
            memcpy(model + d + y * pitch, snap + s + y * pitch, bytes);
        for (unsigned p = 0; p < PAGES; p++)
            if (memcmp(pages[p], model + p * 4096, 4096)) return 0;
    }
    puts("PASS 1024x1024 blits at 1920x1080x32 pitch: overlap, page splits and separate surfaces");
    return 1;
}
int main(void)
{
    int done = 0, refused = 0;
    /* pages in reverse order: adjacent guest pages are not adjacent on the host */
    for (int i = 0; i < PAGES; i++) pages[i] = backing + (PAGES - 1 - i) * 4096u;
    srand(1);
    for (uint32_t i = 0; i < SIZE; i++) model[i] = rand();
    for (int i = 0; i < PAGES; i++) memcpy(pages[i], model + i * 4096u, 4096);
    if (!fullhd16() || !hd_blits()) return 1;
#if PI5_DRAW_TEST
    stream_rows = 1;
    if (!fullhd16() || !hd_blits()) return 1;
#endif
    for (int t = 0; t < 3000; t++) {
        uint32_t op = 1 + rand() % 4, unit = op == 2 ? 2 : op == 3 ? 4 : 1;
        uint32_t bytes = (1 + rand() % 3000) * unit, rows = 1 + rand() % 40;
        uint32_t dp = (rand() % 5 == 0 ? rand() % 9000 : 8192) & ~3u, sp = rand() % 4 ? dp : (rand() % 9000) & ~3u;
        uint32_t d = (rand() % (SIZE / 64)) * unit, s = rand() % 2 ? d + (rand() % 20001) - 10000 : rand() % SIZE;
        uint32_t v = 0xa1b2c3d4;
        uint16_t v16 = v;
        if (t % 50 == 0) d = SIZE - bytes - (rows - 1) * dp + (rand() % 3 - 1) * unit;   /* near the end of memory */
        draw[DRAW_SRC] = s; draw[DRAW_DST] = d; draw[DRAW_SRC_PITCH] = sp; draw[DRAW_DST_PITCH] = dp;
        draw[DRAW_BYTES] = bytes; draw[DRAW_ROWS] = rows; draw[DRAW_VALUE] = v;
        if (!drawing(op)) {
            refused++;   /* rejection must leave memory unchanged */
        } else {
            done++;
            memcpy(snap, model, SIZE);
            for (uint32_t y = 0; y < rows; y++) for (uint32_t x = 0; x < bytes; x++) {
                uint8_t *p = &model[d + y * dp + x];
                if (op == 1) *p = snap[s + y * sp + x];
                else if (op == 2) *p = ((uint8_t *)&v16)[x & 1];
                else if (op == 3) *p = ((uint8_t *)&v)[x & 3];
                else *p = ~*p;
            }
        }
        for (int i = 0; i < PAGES; i++) memcpy(got + i * 4096u, pages[i], 4096);
        if (memcmp(got, model, SIZE)) {
            printf("FAIL op %u test %d: src %u dst %u pitch %u/%u %u x %u\n", op, t, s, d, sp, dp, bytes, rows);
            return 1;
        }
    }
    pages[7] = NULL;   /* missing page: reject without changes */
    draw[DRAW_DST] = 6 * 4096 + 100; draw[DRAW_DST_PITCH] = 8192; draw[DRAW_BYTES] = 8000; draw[DRAW_ROWS] = 1;
    if (drawing(4)) { printf("FAIL: missing page accepted\n"); return 1; }
    for (int i = 0; i < 7; i++) memcpy(got + i * 4096u, pages[i], 4096);
    if (memcmp(got, model, 7 * 4096)) { printf("FAIL: refused operation changed memory\n"); return 1; }
    printf("OK: %d done, %d refused\n", done, refused);
    return done > 1000 && refused > 10 ? 0 : 1;
}
