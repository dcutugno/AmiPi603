/* MPL-2.0. Shared real-encoder/pool tests; software also verifies the restored texel by rasterising. */
#include "../../drivers/warp3d/residency.h"

static unsigned batch_depth;
static void residencyGuard(int enter)
{
    if (enter) { batch_depth++; }
    else { CHECK(batch_depth); batch_depth--; }
}
static struct enc_batch residency_batch = {.guard=residencyGuard};

static void cachedImage(struct enc* e, struct slot* s, const struct slot* keep, unsigned size, unsigned color)
{
    for (unsigned i = 0; i < size*size; i++) { word(TEX+i*4,color); }
    CHECK(!textureCreateLevel(e,s,keep,0,size,size,TEX));
    CHECK(!enc_tex_update(e,s->handle,0,0,size,size,RTG3D_ARGB8,TEX,size*4));
    s->levels = s->resident = 1;
}
static void cachedDrawAt(struct enc* e, struct slot* s, unsigned x, unsigned width)
{
    unsigned state[17] = {0};
    state[0] = RTG3D_TEXTURE | RTG3D_GOURAUD; state[1] = s->handle;
    state[2] = RTG3D_REPLACE; state[8] = RTG3D_ALWAYS; state[10] = RTG3D_ONE;
    state[12] = 15; state[15] = state[16] = 64;
    residencyGuard(1);
    enc_state(e,state);
    uint32_t* p = enc_vertices(e,RTG3D_TRIANGLES,3); CHECK(p);
    enc_vertex(p,x,0,.5f,1,0,0,0xffffffff);
    enc_vertex(p+8,x+width,0,.5f,1,0,0,0xffffffff);
    enc_vertex(p+16,x,64,.5f,1,0,0,0xffffffff);
    residencyGuard(0);
}
static void cachedDraw(struct enc* e, struct slot* s)
{
    cachedDrawAt(e,s,0,64);
}

static void pendingEvictionCases(struct enc* e, unsigned other_context)
{
    struct enc other;
    enc_init(&other,guest+ARENA+ENC_ARENA_BYTES+4096,ARENA+ENC_ARENA_BYTES+4096,submit);
    other.batch = e->batch = &residency_batch;
    enc_target(&other,1,e->target[0],64,64,256,RTG3D_BGRA8);
    struct enc* next = other_context ? &other : e;
    struct slot* abandoned = calloc(RTG3D_HANDLES,sizeof(*abandoned)); CHECK(abandoned);
    for (unsigned i=0;i<RTG3D_HANDLES;i++) {
        cachedImage(e,abandoned+i,0,1,i ? 0xff00ff00 : 0xffff0000);
    }
    unsigned old_handle=abandoned[0].handle, before=e->submits;
    cachedDrawAt(e,abandoned,0,32);
    CHECK(e->submits==before && e->words && residency_batch.pending==e);
    free(abandoned); /* Even an abandoned owner's pending vertices are driver-owned copies. */
    struct slot replacement={0};
    cachedImage(next,&replacement,0,1,0xff0000ff);
    CHECK(replacement.handle==old_handle && !e->words && e->submits>before);
#ifndef RESIDENCY_GPU
    CHECK(pixel(e,10,10)==0xffff0000); /* old handle sampled before RELEASE/CREATE */
#endif
    cachedDrawAt(next,&replacement,32,32);
    CHECK(!enc_finish(next));
#ifndef RESIDENCY_GPU
    CHECK(pixel(next,10,10)==0xffff0000 && pixel(next,42,10)==0xff0000ff);
#endif
    CHECK(!textureRelease(next,&replacement));
    CHECK(!residency_batch.pending && !batch_depth && !e->errors && !next->errors);
    puts(other_context ?
        "PASS cross-context eviction: pending old red pixels survive handle reuse, new draw blue; abandoned owner never read" :
        "PASS same-context eviction: pending old red pixels survive handle reuse, new draw blue; no per-draw submit");
}
static void residencyCases(struct enc* e)
{
    struct slot* abandoned = calloc(RTG3D_HANDLES,sizeof(*abandoned)); CHECK(abandoned);
    for (unsigned i = 0; i < RTG3D_HANDLES; i++) { cachedImage(e,abandoned+i,0,1,0xff00ff00); }
    free(abandoned); /* No release at all. ASan rejects any victim dereference. */
    /* A new program owns a different encoder arena/bitmap; firmware/cache are deliberately not reset. */
    unsigned new_arena = ARENA+ENC_ARENA_BYTES+4096;
    enc_init(e,guest+new_arena,new_arena,submit);
    e->batch = &residency_batch;
    enc_target(e,1,0x10000,64,64,256,RTG3D_BGRA8);
    struct slot red = {.filter=23,.envcolor=0xff804020}, next = {0};
    cachedImage(e,&red,0,256,0xffff0000);
    cachedDraw(e,&red);
    struct slot* pressure = calloc(40,sizeof(*pressure)); CHECK(pressure);
    for (unsigned i = 0; i < 40; i++) { cachedImage(e,pressure+i,0,256,0xff00ff00); }
    CHECK(!textureResident(&red));
    CHECK(red.filter==23 && red.envcolor==0xff804020); /* residency never replaces sampler state */
    cachedImage(e,&red,0,256,0xffff0000);
    cachedDraw(e,&red); CHECK(!enc_finish(e));
#ifndef RESIDENCY_GPU
    CHECK(pixel(e,10,10)==0xffff0000);
#endif
    CHECK(!e->errors && !e->first_error); /* recovered NO_MEMORY must not poison WaitIdle */
    for (unsigned i = 0; i < 40; i++) { CHECK(!textureRelease(e,pressure+i)); }
    /* A second active unit is protected, including allocation failure and partial chains. */
    for (unsigned i = 0; i < 40; i++) { cachedImage(e,pressure+i,&red,256,0xff00ff00); }
    CHECK(textureResident(&red));
    for (unsigned i = 0; i < 40; i++) { CHECK(!textureRelease(e,pressure+i)); }
    free(pressure);
    cachedImage(e,&next,&red,512,0xff0000ff);
    CHECK(textureResident(&red) && textureResident(&next));
    CHECK(!textureRelease(e,&next)); CHECK(!textureRelease(e,&red));
    struct slot reservation = {0};
    CHECK(!textureAcquire(e,&reservation,0));
    CHECK(!textureRelease(e,&reservation)); /* no base level: software RELEASE would reject it */
    CHECK(!e->errors);
    CHECK(!residency_batch.pending && !batch_depth);
    puts("PASS texture LRU: abandoned full handle table and full pool reclaimed without owner access; live texture reuploaded, state preserved, two-unit protection and clean fences");
}
