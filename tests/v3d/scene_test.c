/* MPL-2.0: stage 3 host encoder bounds, endian and reference test driver. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "v3d_scene.h"

static void save(const char* label, unsigned test, unsigned relocation, const void* p, size_t size)
{
    char name[80];
    snprintf(name, sizeof(name), "scene-%u-%u-%s.bin", test, relocation, label);
    FILE* f = fopen(name, "wb");
    assert(f && fwrite(p, 1, size, f) == size);
    assert(fclose(f) == 0);
}

int main(void)
{
    uint8_t* draw = malloc(V3D_SCENE_BYTES + 64);
    uint8_t* rcl = malloc(4096);
    uint8_t* tile = malloc(4096);
    uint8_t* texture = malloc(V3D_TEXTURE_BYTES);
    assert(draw && rcl && tile && texture);
    v3dTexture64(texture);
    save("texture", 0, 0, texture, V3D_TEXTURE_BYTES);
    for (unsigned test = 0; test < 21; test++) {
        struct V3dScene scene = { 0 };
        if (test < 8) {
            scene.reverse = test & 1;
            scene.lequal = (test >> 1) & 1;
            scene.equal_depth = test >> 2;
        } else if (test < 16) {
            scene.kind = V3D_SCENE_TEXTURE;
            scene.linear = test & 1;
            scene.clamp = (test >> 1) & 1;
            scene.perspective = (test >> 2) & 1;
        } else if (test < 20) {
            scene.kind = V3D_SCENE_BLEND;
            scene.format = test - 16;
        } else {
            scene.kind = V3D_SCENE_BENCH;
            scene.format = V3D_SCENE_BGRA;
            scene.linear = 1;
        }
        for (unsigned relocation = 0; relocation < 2; relocation++) {
            uint32_t offset = relocation ? 0x12000000 : 0;
            struct V3dSceneAddress addr = {0x600000 + offset, 0x11000 + offset, 0x800000 + offset,
                                           0x401000 + offset, 0xa00000 + offset};
            struct V3dTriangleLists lists;
            memset(draw, 0xa5, V3D_SCENE_BYTES + 64);
            assert(v3dEncodeScene(draw, V3D_SCENE_BYTES - 1, rcl, 4096, tile, 4096, &addr, &scene, &lists) == -1);
            assert(draw[0] == 0xa5);
            assert(v3dEncodeScene(draw, V3D_SCENE_BYTES, rcl, 342, tile, 4096, &addr, &scene, &lists) == -1);
            assert(draw[0] == 0xa5);
            assert(v3dEncodeScene(draw, V3D_SCENE_BYTES, rcl, 4096, tile, 22, &addr, &scene, &lists) == -1);
            assert(draw[0] == 0xa5);
            assert(v3dEncodeScene(draw, V3D_SCENE_BYTES, rcl, 4096, tile, 4096, &addr, &scene, &lists) == 0);
            assert(lists.render.rcl_bytes == 343 && lists.render.tile_bytes == 23);
            assert(lists.bcl_bytes == 107 + 10 * v3dSceneTriangles(&scene));
            for (unsigned i = 0; i < 64; i++) {
                assert(draw[V3D_SCENE_BYTES + i] == 0xa5);
            }
            save("draw", test, relocation, draw, V3D_SCENE_BYTES);
            save("bcl", test, relocation, draw, lists.bcl_bytes);
            save("rcl", test, relocation, rcl, lists.render.rcl_bytes);
            save("tile", test, relocation, tile, lists.render.tile_bytes);
        }
        // Independent Python float oracle checks these expected pixels, including perspective/wrap/filter/depth.
        uint8_t refs[256 * 9];
        for (unsigned i = 0; i < 256; i++) {
            unsigned x = (i * 73 + 67) % 640, y = (i * 41 + 69) % 480;
            if (i < 100 && scene.kind == V3D_SCENE_TEXTURE) {
                x = 65 + i % 10 * 10;
                y = 65 + i / 10 * 10;
            }
            refs[i * 9] = x;
            refs[i * 9 + 1] = x >> 8;
            refs[i * 9 + 2] = y;
            refs[i * 9 + 3] = y >> 8;
            refs[i * 9 + 4] = v3dSceneReference(&scene, x, y, refs + i * 9 + 5);
        }
        save("refs", test, 0, refs, sizeof(refs));
    }
    uint8_t ratios[4 * 2001];
    for (int i = -1000; i <= 1000; i++) {
        v3dStoreLe32(ratios + 4 * (i + 1000), v3dFloatRatio(i * 19, 240));
    }
    save("ratios", 0, 0, ratios, sizeof(ratios));
    puts("PASS scene encoder bounds, 21 states, 2 relocations, guards and lengths");
    free(draw); free(rcl); free(tile); free(texture);
    return 0;
}
