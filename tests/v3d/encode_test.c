/* MPL-2.0: see https://www.mozilla.org/MPL/2.0/. Host-only encoder checks. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "v3d_encode.h"

static void save(const char* name, const void* data, size_t bytes)
{
    FILE* file = fopen(name, "wb");
    assert(file);
    assert(fwrite(data, 1, bytes, file) == bytes);
    assert(fclose(file) == 0);
}

int main(void)
{
    uint8_t rcl[256], tile[256], ptes[32], original[256];
    struct V3dClearLists sizes;
    memset(rcl, 0xa5, sizeof(rcl));
    memset(tile, 0xa5, sizeof(tile));
    memcpy(original, rcl, sizeof(rcl));
    assert(v3dEncodeClear(rcl, 100, tile, sizeof(tile), 0x11000, 0x21000, V3D_CLEAR_COLOR, &sizes));
    assert(!memcmp(rcl, original, sizeof(rcl)) && !memcmp(tile, original, sizeof(tile)));
    assert(v3dEncodeClear(rcl, sizeof(rcl), tile, 18, 0x11000, 0x21000, V3D_CLEAR_COLOR, &sizes));
    assert(v3dEncodeClear(rcl, sizeof(rcl), tile, sizeof(tile), 0x11001, 0x21000, V3D_CLEAR_COLOR, &sizes));
    assert(v3dEncodeClear(rcl, sizeof(rcl), tile, sizeof(tile), 0x11000, 0xfffff000, V3D_CLEAR_COLOR, &sizes));
    assert(!memcmp(rcl, original, sizeof(rcl)) && !memcmp(tile, original, sizeof(tile)));
    assert(!v3dEncodeClear(rcl, sizeof(rcl), tile, sizeof(tile), 0x11000, 0x21000, V3D_CLEAR_COLOR, &sizes));
    assert(sizes.rcl_bytes == 101 && sizes.tile_bytes == 19);
    for (size_t i = sizes.rcl_bytes; i < sizeof(rcl); i++) {
        assert(rcl[i] == 0xa5);
    }
    for (size_t i = sizes.tile_bytes; i < sizeof(tile); i++) {
        assert(tile[i] == 0xa5);
    }
    save("rcl.bin", rcl, sizes.rcl_bytes);
    save("tile.bin", tile, sizes.tile_bytes);
    assert(!v3dEncodeClear(rcl, sizeof(rcl), tile, sizeof(tile), 0x12340000, 0x56780000, 0x019abcde, &sizes));
    save("rcl-alt.bin", rcl, sizes.rcl_bytes);
    save("tile-alt.bin", tile, sizes.tile_bytes);
    puts("PASS encoder bounds, alignment, guards and relocation");

    uint8_t* draw = malloc(V3D_DRAW_BYTES + 64);
    assert(draw);
    memset(draw, 0xa5, V3D_DRAW_BYTES + 64);
    struct V3dTriangleLists triangle;
    assert(v3dEncodeTriangle(draw, V3D_DRAW_BYTES - 1, rcl, sizeof(rcl), tile, sizeof(tile),
                             0x30000, 0x11000, 0x100000, 0x21000, &triangle));
    for (unsigned i = 0; i < V3D_DRAW_BYTES + 64; i++) { assert(draw[i] == 0xa5); }
    for (unsigned variant = 0; variant < 2; variant++) {
        assert(!v3dEncodeTriangle(draw, V3D_DRAW_BYTES, rcl, sizeof(rcl), tile, sizeof(tile),
            variant ? 0x12340000 : 0x30000, variant ? 0x20000000 : 0x11000,
            variant ? 0x30000000 : 0x100000, variant ? 0x45670000 : 0x21000, &triangle));
        assert(triangle.bcl_bytes < 256 && triangle.render.rcl_bytes == 106 && triangle.render.tile_bytes == 23);
        save(variant ? "draw-alt.bin" : "draw.bin", draw, V3D_DRAW_BYTES);
        save(variant ? "bcl-alt.bin" : "bcl.bin", draw, triangle.bcl_bytes);
        save(variant ? "record-alt.bin" : "record.bin", draw + V3D_RECORD_OFFSET, 52);
        save(variant ? "triangle-rcl-alt.bin" : "triangle-rcl.bin", rcl, triangle.render.rcl_bytes);
        save(variant ? "triangle-tile-alt.bin" : "triangle-tile.bin", tile, triangle.render.tile_bytes);
    }
    for (unsigned i = V3D_DRAW_BYTES; i < V3D_DRAW_BYTES + 64; i++) { assert(draw[i] == 0xa5); }
    free(draw);
    unsigned inside = 0, outside = 0;
    for (unsigned y = 0; y < 64; y++) {
        for (unsigned x = 0; x < 64; x++) {
            int region = v3dTriangleRegion(x, y);
            // Analytic edge tests at pixel centres, independently of the tolerance bands.
            int geometrically_inside = 2*x+1 > 16 && 2*y+1 > 16 && 2*x+2*y+2 < 128;
            if (region > 0) { assert(geometrically_inside); inside++; }
            if (region < 0) { assert(!geometrically_inside); outside++; }
        }
    }
    assert(inside == 861 && outside > 2500);
    puts("PASS triangle encoder bounds, guards and independent interior/exterior geometry");


    memset(ptes, 0, sizeof(ptes));
    assert(!v3dEncodePte(ptes + 4, 0, 0));
    assert(!v3dEncodePte(ptes + 8, 0x12345000, 1));
    assert(!v3dEncodePte(ptes + 12, UINT64_C(0x100000000), 0));
    assert(!v3dEncodePte(ptes + 16, UINT64_C(0xffffff000), 1));
    assert(v3dEncodePte(ptes + 20, UINT64_C(0x1000000000), 1));
    assert(v3dEncodePte(ptes + 24, 0x12345001, 1));
    assert(!v3dLoadLe32(ptes + 20) && !v3dLoadLe32(ptes + 24));
    save("ptes.bin", ptes, sizeof(ptes));
    puts("PASS PTE range, alignment, read-only and invalid entries");

    // Simulate native word storage of the MMIO helper's result on a BE CPU, not just another LE run.
    uint32_t converted = v3dLe32(0x12345678);
#ifdef V3D_TEST_BIG_ENDIAN
    assert(converted == 0x78563412);
    for (unsigned i = 0; i < 4; i++) {
        ptes[i] = (uint8_t)(converted >> (24 - 8 * i));
    }
    assert(v3dLe32(0x78563412) == 0x12345678);
#else
    assert(converted == 0x12345678);
    v3dStoreLe32(ptes, converted);
#endif
    const uint8_t expected[] = { 0x78, 0x56, 0x34, 0x12 };
    assert(!memcmp(ptes, expected, sizeof(expected)));
    assert(v3dLoadLe32(ptes) == 0x12345678);
    puts("PASS explicit LE memory encoding and MMIO endian conversion");
    return 0;
}
