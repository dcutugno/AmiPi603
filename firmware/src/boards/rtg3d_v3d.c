/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/.
 * Protocol validation and conversions are independently written, integer-only.
 * GPU packet adaptation and MIT notices are in ../raspi/v3d_job.c. */
#include "config.h"
#include "../raspi/hdmi_audio_yield.h"
#if (PPC_BOARD && PPC_V3D) || defined(V3D_HOST_TEST)
#include "rtg3d_v3d.h"
#include "rtg3d_stencil.h"
#if PI5_V3D
#include "../bcm2712/v71_bin.h"
#endif
#include "../raspi/v3d_direct.h"
// Avoid support.h/RegLock.h NEON declarations in this general-register-only translation unit.
extern void kprintf(const char* format, ...);

struct GpuLevel { unsigned width, height, block, blocks; struct V3dMip layout; };
struct GpuTarget { unsigned offset, width, height, pitch, format; };
struct GpuCpu {
    uint32_t referenced[RTG3D_HANDLES / 32]; // Pending job only; heap, never a guest pointer.
    uint32_t clears[G_MAX_DRAWS][7];
    uint8_t commands[RTG3D_MAX_COMMAND_BYTES];
    uint8_t vertices[RTG3D_MAX_VERTICES * 44];
    uint8_t indices[RTG3D_MAX_INDICES * 2];
    const uint8_t* upload[4097];
    uint8_t* video[RTG3D_VIDEO_BYTES / 4096];
    uint8_t used[RTG3D_TEXTURE_BYTES / 4096];
    struct GpuLevel textures[RTG3D_HANDLES][RTG3D_LEVELS];
};
static struct GpuCpu* cpu;
static struct GpuTarget target;
static struct V3dJob job;
static uint32_t state[RTG3D_STATE_WORDS];
static unsigned ready, poisoned, pending, texture_dirty, active, work_left;
static Rtg3dMap guest_map;
static uint8_t* const* video;
static unsigned direct_enabled; // Experimental opt-in via RC; sampled only at a visibility fence.
static uint64_t direct_jobs;
static uint64_t counters[16]; // jobs, draws, triangles, flushes, copies, build, bin, render, errors, copy, other,
                              // full clears, rectangle clears, pixels in, pixels out, CPU clear fences.
enum FlushReason { FENCE, TARGET, TEXTURE, CAPACITY, CLEAR, STENCIL };
// buffers, bytes, deferred buffers/ticks, unrelated texture deferrals, empty flushes, six forced reasons.
static uint64_t submission[12];
#if PI5_V3D
static uint32_t channel_float[256];
static unsigned rendered_records;
#if PI5_QPU_GEO
static unsigned bin_overlap, overlapped_jobs;
#endif
#if PI5_TILE_IO
static uint32_t tile_stats[3]; // scheduled supertiles, full grid, jobs omitting D32F
#endif
#endif
static void submitCount(unsigned i, uint64_t n) { __atomic_fetch_add(&submission[i], n, __ATOMIC_RELAXED); }
static uint64_t unsupported[RTG3D_STENCIL_IO + 1];
struct GpuBox { unsigned x0, y0, x1, y1; };
static struct GpuBox dirty, first_color_clear;
static unsigned color_touched, clear_count, guest_draws;
static unsigned last_clear, last_clear_bcl, last_clear_pressure;
static unsigned texture_start = RTG3D_TEXTURE_BYTES, texture_end;

static unsigned boxArea(struct GpuBox b)
{
    return b.x1 > b.x0 && b.y1 > b.y0 ? (b.x1 - b.x0) * (b.y1 - b.y0) : 0;
}
#if PI5_V3D && PI5_SPARSE_COLOR
/* Keep the enclosing rectangle for V3D cache maintenance. Each bit narrows
 * guest transfers to a conservative 16x4 region inside that rectangle.
 * The table lives for one pending job, including all its command buffers. */
_Static_assert(RTG3D_MAX_WIDTH <= 2048, "two span words per row");
static uint64_t color_spans[(RTG3D_MAX_HEIGHT + 3) / 4][2];
static void markColor(struct GpuBox b)
{
    unsigned left = b.x0 / 16, right = (b.x1 - 1) / 16;
    uint64_t first = UINT64_MAX << (left & 63);
    uint64_t last = UINT64_MAX >> (63 - (right & 63));
    uint64_t lo = left >= 64 ? 0 : right >= 64 ? first : first & last;
    uint64_t hi = right < 64 ? 0 : left < 64 ? last : first & last;
    for (unsigned y = b.y0 / 4; y <= (b.y1 - 1) / 4; y++) {
        color_spans[y][0] |= lo;
        color_spans[y][1] |= hi;
    }
}
#endif

static void dirtyBox(struct GpuBox b)
{
    if (!boxArea(b)) { return; }
#if PI5_V3D && PI5_TILE_IO
    _Static_assert(RTG3D_MAX_WIDTH <= 16*128 && RTG3D_MAX_HEIGHT <= 9*128, "supertile grid");
    if (!job.clear) {
        unsigned mask = (2u << ((b.x1 - 1) / 128)) - (1u << (b.x0 / 128));
        for (unsigned y = b.y0 / 128; y <= (b.y1 - 1) / 128; y++) { job.coverage[y] |= mask; }
    }
#endif
#if PI5_V3D && PI5_SPARSE_COLOR
    if (!(job.clear & 1)) { markColor(b); }
#endif
    if (!boxArea(dirty)) { dirty = b; return; }
    if (b.x0 < dirty.x0) { dirty.x0 = b.x0; }
    if (b.y0 < dirty.y0) { dirty.y0 = b.y0; }
    if (b.x1 > dirty.x1) { dirty.x1 = b.x1; }
    if (b.y1 > dirty.y1) { dirty.y1 = b.y1; }
}

#ifdef V3D_HOST_TEST
extern uint64_t v3dHostTicks(void);
extern void v3dHostWait(void);
#define gpuTicks v3dHostTicks
#else
static uint64_t gpuTicks(void)
{
    uint64_t t;
    __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(t));
    return t;
}
#endif
static void count(unsigned i, uint64_t n) { __atomic_fetch_add(&counters[i], n, __ATOMIC_RELAXED); }
static void zeroBytes(void* memory, unsigned n)
{
    volatile uint8_t* p = memory;
    for (unsigned i = 0; i < n; i++) {
        if (!(i&4095)) { AUDIO_YIELD(); }
        p[i] = 0;
    }
}
static unsigned word(const uint8_t* p)
{
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}
static unsigned min(unsigned a, unsigned b) { return a < b ? a : b; }

static unsigned dispatch(void);
static unsigned worker(unsigned op)
{
    if (poisoned) { return RTG3D_GPU_ERROR; }
    v3d_guest_io.code_dirty = job.code_dirty;
    v3d_guest_io.fog_used = job.fog_used;
    v3d_guest_io.factor_used = job.factor_used;
    v3d_guest_io.mt_used = job.mt_used; v3d_guest_io.mt_code_bytes = job.mt_code_bytes;
    v3d_guest_io.texture_start = texture_start;
    v3d_guest_io.texture_bytes = texture_end > texture_start ? texture_end - texture_start : 0;
    v3d_guest_io.clears = cpu ? &cpu->clears[0][0] : 0;
    v3d_guest_io.clear_count = clear_count;
    v3d_guest_io.depth_init = !!(job.clear & 2);
    v3d_guest_io.depth_value = job.depth;
    v3d_guest_io.width = target.width; v3d_guest_io.height = target.height;
    v3d_guest_io.op = op;
    v3d_guest_io.cpu_bytes = sizeof(struct GpuCpu);
    v3d_guest_io.image_bytes = job.pitch * ((job.height + 63) & ~63u);
    v3d_guest_io.bcl_bytes = job.draws ? job.bcl_bytes : 0;
    v3d_guest_io.rcl_bytes = job.rcl_bytes;
    v3d_guest_io.texture_dirty = texture_dirty;
    v3d_guest_io.draws = job.draws;
    v3d_guest_io.vertices = job.vertices;
    v3d_guest_io.color_pitch = job.pitch;
    v3d_guest_io.color_bpp = target.format == RTG3D_BGRA8 ? 4 : 2;
    v3d_guest_io.color_x = dirty.x0;
    v3d_guest_io.color_y = dirty.y0;
    v3d_guest_io.color_w = dirty.x1 - dirty.x0;
    v3d_guest_io.color_h = dirty.y1 - dirty.y0;
    return dispatch();
}

static unsigned dispatch(void)
{
    __atomic_store_n(&v3d_guest_io.request, 1, __ATOMIC_RELEASE);
#ifndef V3D_HOST_TEST
#if PI5_V3D
    v3dGuestService(); // The PPC core owns the Pi 5 command queues synchronously.
#else
    __asm__ volatile("sev" ::: "memory");
#endif
#endif
    uint64_t frequency;
#ifdef V3D_HOST_TEST
    frequency = 1000000;
#else
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(frequency));
#endif
    uint64_t start = gpuTicks();
    while (__atomic_load_n(&v3d_guest_io.request, __ATOMIC_ACQUIRE) != 3) {
        AUDIO_YIELD();
#ifdef V3D_HOST_TEST
        v3dHostWait();
#endif
        if (!frequency || gpuTicks() - start > frequency * (v3d_guest_io.direct_count ? 30u : 5u)) {
            // abandoned owned buffers are retained and never reused until reboot.
            __atomic_store_n(&v3d_guest_io.abandoned, 1, __ATOMIC_RELEASE);
            __atomic_store_n(&poisoned, 1, __ATOMIC_RELEASE);
            count(8, 1);
            return RTG3D_GPU_ERROR;
        }
    }
    unsigned result = v3d_guest_io.result;
    __atomic_store_n(&v3d_guest_io.request, 0, __ATOMIC_RELEASE);
    if (result) {
#if PI5_V3D
        /* Report a discarded batch, but allow a new target after a confirmed drain. */
        if (result == V71_DRAINED) return RTG3D_GPU_ERROR;
        /* Pi 5 service faults are terminal. Do not prepare any subsequent
         * 2D or 3D commands in memory that may still belong to the GPU. */
        __atomic_store_n(&v3d_guest_io.abandoned, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&poisoned, 1, __ATOMIC_RELEASE);
#endif
        count(8, 1);
    }
    return result;
}

static void defaultState(void)
{
    rtg3dCombineDefault(job.combine);
    job.fog[0] = 1; job.fog[1] = job.fog[3] = job.fog[4] = 0; job.fog[2] = 0x3f800000;
    zeroBytes(state, sizeof(state));
    state[RTG3D_S_FLAGS] = RTG3D_GOURAUD;
    state[RTG3D_S_DEPTH_FUNC] = RTG3D_LESS;
    state[RTG3D_S_ALPHA_FUNC] = RTG3D_ALWAYS;
    state[RTG3D_S_SRC_FACTOR] = RTG3D_ONE;
    state[RTG3D_S_COLOR_MASK] = 15;
    state[RTG3D_S_SCISSOR_W] = RTG3D_MAX_WIDTH;
    state[RTG3D_S_SCISSOR_H] = RTG3D_MAX_HEIGHT;
}

static unsigned initialize(void)
{
    if (poisoned) { return RTG3D_GPU_ERROR; }
    if (ready) { return 0; }
    unsigned claim = 0;
    if (!__atomic_compare_exchange_n(&v3d_guest_io.claim, &claim, 1, 0, __ATOMIC_ACQ_REL,
                                      __ATOMIC_ACQUIRE) && claim != 1) { return RTG3D_BUSY; }
    unsigned error = worker(1);
    if (error) { return error; }
    cpu = (struct GpuCpu*)v3d_guest_io.cpu;
    zeroBytes(cpu, sizeof(*cpu));
#if PI5_V3D
    for (unsigned i = 0; i < 256; i++) { channel_float[i] = v3dFloatRatio(i, 255); }
#endif
    defaultState();
    ready = 1;
    return 0;
}

#if PPC_V3D_PREPARE
// Called by the PPC core before guest execution. No commands, guest
// addresses or framebuffer mappings are needed to prepare the private arena.
unsigned rtg3dV3dPrepare(void)
{
    unsigned expected = 0;
    if (!__atomic_compare_exchange_n(&active, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return RTG3D_BUSY;
    const unsigned result = initialize();
    __atomic_store_n(&active, 0, __ATOMIC_RELEASE);
    return result;
}
#endif

static unsigned copyGuest(uint8_t* dst, unsigned ea, unsigned bytes)
{
    if ((uint64_t)ea + bytes > UINT64_C(0x100000000)) { return RTG3D_BAD_VALUE; }
    for (unsigned copied = 0; copied < bytes;) {
        AUDIO_YIELD();
        const volatile uint8_t* src = guest_map(ea + copied, 0);
        if (!src) { return RTG3D_UNMAPPED; }
        unsigned n = min(bytes - copied, 4096 - ((ea + copied) & 4095));
        for (unsigned i = 0; i < n; i++) { dst[copied + i] = src[i]; }
        copied += n;
    }
    return 0;
}

static unsigned pinVideo(int compare)
{
    unsigned first = target.offset / 4096;
    unsigned end = (target.offset + (target.height - 1) * target.pitch +
                    target.width * (target.format == RTG3D_BGRA8 ? 4 : 2) + 4095) / 4096;
    for (unsigned i = first; i < end; i++) {
        if (!video[i] || (compare && cpu->video[i] != video[i])) { return RTG3D_UNMAPPED; }
    }
    if (!compare) {
        for (unsigned i = first; i < end; i++) { cpu->video[i] = video[i]; }
    }
    return 0;
}
// Packed alias type permits unaligned integer loads without C alignment/aliasing UB.
// -mgeneral-regs-only -fno-builtin applies to this file; no libc memcpy or NEON.
// Native LE pixels are opaque bytes: a same-endian integer load/store preserves them even on our BE CPU.
struct __attribute__((packed, may_alias)) CopyWord { uint64_t value; };
static void copyRow(uint8_t* dst, const uint8_t* src, unsigned bytes, int swap_565)
{
    if (swap_565) {
        for (unsigned i = 0; i < bytes; i += 2) {
            if (!(i & 4095)) { AUDIO_YIELD(); }
            dst[i] = src[i + 1]; dst[i + 1] = src[i];
        }
        return;
    }
    for (; bytes >= 32; bytes -= 32, dst += 32, src += 32) {
        if ((bytes & 4095)<32) { AUDIO_YIELD(); }
        uint64_t a = ((const struct CopyWord*)(src))->value;
        uint64_t b = ((const struct CopyWord*)(src + 8))->value;
        uint64_t c = ((const struct CopyWord*)(src + 16))->value;
        uint64_t d = ((const struct CopyWord*)(src + 24))->value;
        ((struct CopyWord*)(dst))->value = a;
        ((struct CopyWord*)(dst + 8))->value = b;
        ((struct CopyWord*)(dst + 16))->value = c;
        ((struct CopyWord*)(dst + 24))->value = d;
    }
    for (; bytes >= 8; bytes -= 8, dst += 8, src += 8) {
        ((struct CopyWord*)dst)->value = ((const struct CopyWord*)src)->value;
    }
    for (unsigned i = 0; i < bytes; i++) { dst[i] = src[i]; }
}

static inline void transferRow(int store, unsigned bpp, unsigned y, unsigned left, unsigned right)
{
    unsigned bytes = (right - left) * bpp;
    unsigned offset = target.offset + y * target.pitch + left * bpp;
    uint8_t* own = v3d_guest_io.arena + y * job.pitch + left * bpp;
    for (unsigned done = 0; done < bytes;) {
        unsigned n = min(bytes - done, 4096 - ((offset + done) & 4095));
        uint8_t* guest = cpu->video[(offset + done) / 4096] + ((offset + done) & 4095);
        copyRow(store ? guest : own + done, store ? own + done : guest, n,
                target.format == RTG3D_TARGET_RGB565_BE);
        done += n;
    }
}

#if PI5_V3D && PI5_SPARSE_COLOR
static unsigned transferSpans(int store, unsigned bpp)
{
    unsigned pixels = 0;
    for (unsigned y = dirty.y0; y < dirty.y1; y++) {
        AUDIO_YIELD();
        for (unsigned half = 0; half < 2; half++) {
            uint64_t bits = color_spans[y / 4][half];
            while (bits) {
                unsigned lo = __builtin_ctzll(bits);
                uint64_t outside = ~bits & (UINT64_MAX << lo);
                unsigned hi = outside ? __builtin_ctzll(outside) : 64;
                unsigned left = half * 1024 + lo * 16;
                unsigned right = min(dirty.x1, half * 1024 + hi * 16);
                if (left < dirty.x0) { left = dirty.x0; }
                transferRow(store, bpp, y, left, right);
                pixels += right - left;
                bits = outside ? bits & (UINT64_MAX << hi) : 0;
            }
        }
    }
    return pixels;
}
#endif

static void transferTarget(int store)
{
    uint64_t start = gpuTicks();
    unsigned bpp = target.format == RTG3D_BGRA8 ? 4 : 2;
    unsigned pixels = boxArea(dirty);
#if PI5_V3D && PI5_SPARSE_COLOR
    if (!(job.clear & 1) && pixels >= 65536) {
        pixels = transferSpans(store, bpp);
    } else
#endif
    {
        for (unsigned y = dirty.y0; y < dirty.y1; y++) {
            AUDIO_YIELD();
            transferRow(store, bpp, y, dirty.x0, dirty.x1);
        }
    }
    count(store ? 14 : 13, pixels);
    count(9, gpuTicks() - start);
    if (store) { count(4, 1); }
    // Guest pages stay on core 3; timeout/late worker can only access the private arena.
}

static unsigned beginJob(void)
{
    if (pending) { return 0; }
    if (!target.width) { return RTG3D_NO_TARGET; }
    unsigned error = pinVideo(0);
    if (error) { return error; }
    job.width = target.width;
    job.height = target.height;
    job.color_format = target.format;
    job.pitch = ((target.width + 63) & ~63u) * (target.format == RTG3D_BGRA8 ? 4 : 2);
    zeroBytes(cpu->referenced, sizeof(cpu->referenced));
    zeroBytes(&dirty, sizeof(dirty));
#if PI5_V3D && PI5_SPARSE_COLOR
    zeroBytes(color_spans, sizeof(color_spans));
#endif
    zeroBytes(&first_color_clear, sizeof(first_color_clear));
    color_touched = 0; clear_count = guest_draws = last_clear = 0;
#if PI5_QPU_GEO
    bin_overlap = 0;
#endif
    uint64_t start = gpuTicks();
    v3dJobStart(v3d_guest_io.arena, &job);
    count(5, gpuTicks() - start);
    __atomic_store_n(&pending, 1, __ATOMIC_RELEASE);
    return 0;
}

// A visibility fence cannot leave clear-only pixels pending after unlocking the bitmap.
// clear-only fences use CPU fills, avoiding a GPU job without weakening FLUSH semantics.
static unsigned clearOnly(void)
{
    unsigned error = worker(3); // Worker updates/cleans only private D32F; no guest pointers.
    if (error) { return error; }
    uint64_t start = gpuTicks();
    unsigned bpp = target.format == RTG3D_BGRA8 ? 4 : 2;
    for (unsigned i = 0; i < clear_count; i++) {
        const uint32_t* c = cpu->clears[i];
        if (!(c[0] & 1)) { continue; }
        unsigned color = c[5];
        if (bpp == 2) {
            color = ((((color >> 16) & 255) * 31 + 127) / 255) << 11 |
                    ((((color >> 8) & 255) * 63 + 127) / 255) << 5 | ((color & 255) * 31 + 127) / 255;
            if (target.format == RTG3D_TARGET_RGB565_BE) { color = (color >> 8) | ((color & 255) << 8); }
        }
        for (unsigned y = c[2]; y < c[2] + c[4]; y++) {
            unsigned offset = target.offset + y * target.pitch + c[1] * bpp;
            for (unsigned done = 0; done < c[3] * bpp;) {
                unsigned n = min(c[3] * bpp - done, 4096 - ((offset + done) & 4095));
                uint8_t* dst = cpu->video[(offset + done)/4096] + ((offset + done)&4095);
                v3dFillPixels(dst, n/bpp, color, bpp);
                done += n;
            }
        }
        count(14, c[3] * c[4]);
    }
    count(9, gpuTicks() - start); count(15, 1);
    return 0;
}

static unsigned flush(unsigned reason)
{
    count(3, 1);
    if (!pending) { submitCount(5, 1); return 0; }
    unsigned error = pinVideo(1);
    if (error) { return error; }
    if (!guest_draws) {
        error = clearOnly();
        __atomic_store_n(&pending, 0, __ATOMIC_RELEASE);
        job.clear = 0;
        if (error) { target.width = 0; }
        return error;
    }
    submitCount(6 + reason, 1);
    // Defer guest reads until the final dirty bounds are known. A leading colour clear can cover them all.
    unsigned skip = (job.clear & 1) || (boxArea(first_color_clear) &&
        dirty.x0 >= first_color_clear.x0 && dirty.y0 >= first_color_clear.y0 &&
        dirty.x1 <= first_color_clear.x1 && dirty.y1 <= first_color_clear.y1);
    unsigned direct = __atomic_load_n(&direct_enabled, __ATOMIC_ACQUIRE) &&
        v3dDirectEligible(target.offset, target.width, target.height, target.pitch, target.format,
                          job.clear, dirty.x0, dirty.y0, dirty.x1, dirty.y1);
    v3d_guest_io.direct_count = 0;
    if (direct) {
        unsigned bytes = (target.height-1)*target.pitch + target.width*(target.format == RTG3D_BGRA8 ? 4 : 2);
        v3d_guest_io.direct_pages = cpu->video + target.offset/4096;
        v3d_guest_io.direct_offset = target.offset & 4095;
        v3d_guest_io.direct_count = ((target.offset & 4095) + bytes + 4095)/4096;
        job.direct_address = V3D_DIRECT_VA + (target.offset & 4095);
        job.pitch = target.pitch;
    }
    if (!skip && !direct) {
#if PI5_QPU_GEO
        if (bin_overlap && job.draws) v3d_guest_io.import_color = transferTarget;
        else
#endif
        transferTarget(0);
    }
    uint64_t start = gpuTicks();
    v3dJobFinish(v3d_guest_io.arena, &job);
    count(5, gpuTicks() - start);
    error = worker(2);
#if PI5_QPU_GEO
    if (v3d_guest_io.import_color && !error) overlapped_jobs++;
    v3d_guest_io.import_color = 0;
#endif
    if (!error) {
        job.code_dirty = 0;
#if PI5_V3D
        rendered_records += job.draws;
#if PI5_TILE_IO
        tile_stats[0] += job.groups_sent;
        tile_stats[1] += job.groups_total;
        tile_stats[2] += job.z_skipped;
#endif
#endif
        count(0, 1);
        count(6, v3d_guest_io.bin_ticks);
        count(7, v3d_guest_io.render_ticks);
        if (direct) { __atomic_fetch_add(&direct_jobs, 1, __ATOMIC_RELAXED); }
        else { transferTarget(1); }
        texture_dirty = 0; texture_start = RTG3D_TEXTURE_BYTES; texture_end = 0;
    }
    if (!poisoned) { v3d_guest_io.direct_count = 0; }
    __atomic_store_n(&pending, 0, __ATOMIC_RELEASE);
    job.clear = 0;
    if (error) { target.width = 0; } // Depth/color contents after a fault are undefined; require SET_TARGET.
    return error;
}

static unsigned setTarget(const uint32_t* a)
{
    unsigned bpp = a[4] == RTG3D_BGRA8 ? 4 : 2;
    if (!a[1] || !a[2] || a[1] > RTG3D_MAX_WIDTH || a[2] > RTG3D_MAX_HEIGHT ||
        a[4] > RTG3D_TARGET_RGB565_BE || (a[0] | a[3]) % bpp || a[3] < a[1] * bpp ||
        a[3] > RTG3D_VIDEO_BYTES || (uint64_t)a[0] + (uint64_t)(a[2] - 1) * a[3] +
        a[1] * bpp > RTG3D_VIDEO_BYTES) { return RTG3D_BAD_VALUE; }
    unsigned first = a[0] / 4096;
    unsigned end = (a[0] + (a[2] - 1) * a[3] + a[1] * bpp + 4095) / 4096;
    for (unsigned page = first; page < end; page++) {
        if (!video[page]) { return RTG3D_UNMAPPED; }
    }
    if (target.width == a[1] && target.height == a[2] && target.offset == a[0] &&
        target.pitch == a[3] && target.format == a[4]) { return pinVideo(pending); }
    if ((uint64_t)a[1] * a[2] > work_left) { return RTG3D_WORK_EXCEEDED; }
    work_left -= a[1] * a[2];
    unsigned error = flush(TARGET);
    if (error) { return error; }
    target.offset = a[0]; target.width = a[1]; target.height = a[2]; target.pitch = a[3]; target.format = a[4];
    error = pinVideo(0);
    if (error) { target.width = 0; return error; }
    job.clear = 2;
    job.depth = 0x3f800000;
    return 0;
}

static unsigned clear(const uint32_t* a)
{
    if (!target.width) { return RTG3D_NO_TARGET; }
    if (!a[0] || a[0] & ~3u || ((a[6] >> 31) && (a[6] & 0x7fffffffu)) ||
        (a[6] & 0x7fffffffu) > 0x3f800000u || a[1] > RTG3D_MAX_WIDTH || a[2] > RTG3D_MAX_HEIGHT ||
        a[3] > RTG3D_MAX_WIDTH || a[4] > RTG3D_MAX_HEIGHT) { return RTG3D_BAD_VALUE; }
    struct GpuBox box = { min(a[1], target.width), min(a[2], target.height),
                         min(a[1] + a[3], target.width), min(a[2] + a[4], target.height) };
    unsigned mapped = pinVideo(pending);
    if (mapped) { return mapped; }
    unsigned area = boxArea(box);
    if (!area) { return 0; }
    if (area > work_left) { return RTG3D_WORK_EXCEEDED; }
    work_left -= area;
    unsigned full = !box.x0 && !box.y0 && box.x1 == target.width && box.y1 == target.height;
    uint32_t merged[7];
    if (pending && last_clear && clear_count) {
        const uint32_t* prev = cpu->clears[clear_count - 1];
        if (prev[1] == box.x0 && prev[2] == box.y0 && prev[3] == box.x1-box.x0 && prev[4] == box.y1-box.y0) {
            for (unsigned i = 0; i < 7; i++) { merged[i] = a[i]; }
            merged[0] |= prev[0];
            if (!(a[0] & 1)) { merged[5] = prev[5]; }
            if (!(a[0] & 2)) { merged[6] = prev[6]; }
            a = merged;
            clear_count--;
            if (last_clear == 1) {
                job.draws--; job.vertices -= 6;
                job.bcl_bytes = last_clear_bcl; job.pressure = last_clear_pressure;
            }
        }
    }
    unsigned pressure = ((box.x1 - 1)/64 - box.x0/64 + 1) * ((box.y1 - 1)/64 - box.y0/64 + 1) * 512;
    if (pending && (clear_count == G_MAX_DRAWS || (full && job.draws) || (!full && (job.draws == G_MAX_DRAWS ||
        job.vertices + 6 > G_MAX_VERTICES || job.pressure + pressure > 1536 * 1024)))) {
        unsigned error = flush(CLEAR);
        if (error) { return error; }
    }
    if (full) {
        job.clear |= a[0];
        if (a[0] & 1) { job.color = target.format == RTG3D_BGRA8 ? a[5] : a[5] | 0xff000000u; }
        if (a[0] & 2) { job.depth = a[6]; }
    }
    unsigned error = beginJob();
    if (error) { return error; }
    if ((a[0] & 1) && !color_touched) { first_color_clear = box; }
    if (a[0] & 1) { color_touched = 1; }
    dirtyBox(box);
    uint32_t* saved = cpu->clears[clear_count++];
    for (unsigned i = 0; i < 7; i++) { saved[i] = a[i]; }
    saved[1] = box.x0; saved[2] = box.y0; saved[3] = box.x1-box.x0; saved[4] = box.y1-box.y0;
    count(full ? 11 : 12, 1);
    last_clear = full ? 2 : 1;
    last_clear_bcl = job.bcl_bytes; last_clear_pressure = job.pressure;
    if (full) { return 0; }
    uint64_t start = gpuTicks();
    uint32_t clear_state[RTG3D_STATE_WORDS] = { 0 };
    clear_state[RTG3D_S_FLAGS] = a[0] & 2 ? RTG3D_DEPTH_WRITE : 0;
    clear_state[RTG3D_S_DEPTH_FUNC] = RTG3D_ALWAYS;
    clear_state[RTG3D_S_COLOR_MASK] = a[0] & 1 ? 15 : 0;
    clear_state[RTG3D_S_SRC_FACTOR] = RTG3D_ONE;
    clear_state[RTG3D_S_SCISSOR_X] = box.x0;
    clear_state[RTG3D_S_SCISSOR_Y] = box.y0;
    clear_state[RTG3D_S_SCISSOR_W] = box.x1 - box.x0;
    clear_state[RTG3D_S_SCISSOR_H] = box.y1 - box.y0;
    unsigned first = job.vertices;
    // Two triangles sharing a diagonal. Integer edges, half-open [x0,x1) x [y0,y1), pixel centres inside.
    const unsigned corners[6] = { 0, 1, 2, 2, 1, 3 };
    for (unsigned i = 0; i < 6; i++) {
        uint8_t* out = v3d_guest_io.arena + G_VERTEX + job.vertices++ * 40;
        v3dStoreLe32(out, v3dFloatRatio(corners[i] & 1 ? box.x1 : box.x0, 1));
        v3dStoreLe32(out + 4, v3dFloatRatio(corners[i] & 2 ? box.y1 : box.y0, 1));
        v3dStoreLe32(out + 8, a[6]);
        v3dStoreLe32(out + 12, 0x3f800000);
        for (unsigned c = 0; c < 4; c++) {
            v3dStoreLe32(out + 16 + c * 4, v3dFloatRatio((a[5] >> (c == 3 ? 24 : 16 - 8 * c)) & 255, 255));
        }
        v3dStoreLe32(out + 32, 0); v3dStoreLe32(out + 36, 0);
    }
    unsigned stencil_enable = job.stencil[0]; job.stencil[0] = 0;
    v3dJobDraw(v3d_guest_io.arena, &job, clear_state, (struct V3dJobTexture){ 0 }, first, 6);
    job.stencil[0] = stencil_enable;
    job.pressure += pressure;
    count(5, gpuTicks() - start);
    // Guest state[] is never changed. Each following draw emits its own complete configuration.
    return 0;
}

static unsigned setState(const uint32_t* s)
{
    if (s[0] & ~1023u || s[1] > RTG3D_HANDLES || s[2] > RTG3D_BLEND || !rtg3dFilterValid(s[4]) ||
        s[5] > 1 || s[6] > 1 || s[7] > 7 || s[8] > 7 || s[9] > 255 || s[10] > 10 ||
        s[11] > 10 || s[12] > 15 || s[13] > RTG3D_MAX_WIDTH || s[14] > RTG3D_MAX_HEIGHT ||
        s[15] > RTG3D_MAX_WIDTH || s[16] > RTG3D_MAX_HEIGHT) { return RTG3D_BAD_VALUE; }
    if ((s[0] & RTG3D_TEXTURE) && (!s[1] || !cpu->textures[s[1]-1][0].width)) { return RTG3D_BAD_HANDLE; }
    for (unsigned i = 0; i < RTG3D_STATE_WORDS; i++) { state[i] = s[i]; }
    return 0;
}

static unsigned textureBpp(unsigned format)
{
    return format < 2 ? 4 : format == RTG3D_L8 || format == RTG3D_A8 ? 1 : 2;
}
static unsigned textureColor(const uint8_t* p, unsigned f)
{
    unsigned r = 0, g = 0, b = 0, a = 255;
    unsigned v = (unsigned)p[0] << 8;
    if (textureBpp(f) >= 2) { v |= p[1]; }
    switch (f) {
        case RTG3D_ARGB8: return word(p);
        case RTG3D_RGBA8: return (unsigned)p[3] << 24 | (unsigned)p[0] << 16 | (unsigned)p[1] << 8 | p[2];
        case RTG3D_TEX_RGB565_LE: v = p[0] | ((unsigned)p[1] << 8); // fall through
        case RTG3D_RGB565_BE:
            r = ((v >> 11) * 255 + 15) / 31; g = (((v >> 5) & 63) * 255 + 31) / 63;
            b = ((v & 31) * 255 + 15) / 31; break;
        case RTG3D_ARGB1555_BE:
            a = v & 32768 ? 255 : 0; r = (((v >> 10) & 31) * 255 + 15) / 31;
            g = (((v >> 5) & 31) * 255 + 15) / 31; b = ((v & 31) * 255 + 15) / 31; break;
        case RTG3D_ARGB4444_BE:
            a = (v >> 12) * 17; r = ((v >> 8) & 15) * 17; g = ((v >> 4) & 15) * 17; b = (v & 15) * 17; break;
        case RTG3D_L8: r = g = b = p[0]; break;
        case RTG3D_A8: r = g = b = 255; a = p[0]; break;
        case RTG3D_LA8: r = g = b = p[0]; a = p[1]; break;
    }
    return a << 24 | r << 16 | g << 8 | b;
}
static void releaseLevel(struct GpuLevel* l)
{
    for (unsigned i = 0; i < l->blocks; i++) { cpu->used[l->block + i] = 0; }
    zeroBytes(l, sizeof(*l));
}
static unsigned textureFence(unsigned handle)
{
    // Only referenced handles can change data/addresses already captured in shader records.
    // An unused allocation may be migrated or reused while CT0/CT1 remain idle.
    if (pending && !(cpu->referenced[(handle - 1) / 32] & (1u << ((handle - 1) & 31)))) {
        submitCount(4, 1);
        return 0;
    }
    return flush(TEXTURE);
}

static unsigned texture(unsigned op, const uint32_t* a)
{
    if (!a[0] || a[0] > RTG3D_HANDLES) { return RTG3D_BAD_HANDLE; }
    unsigned error;
    struct GpuLevel* levels = cpu->textures[a[0]-1];
    if (op == RTG3D_TEXTURE_RELEASE) {
        error = textureFence(a[0]); if (error) { return error; }
        for (unsigned i = 0; i < RTG3D_LEVELS; i++) { releaseLevel(levels + i); }
        return 0;
    }
    if (a[1] >= RTG3D_LEVELS) { return RTG3D_BAD_HANDLE; }
    unsigned update = op == RTG3D_TEXTURE_UPDATE;
    unsigned x = update ? a[2] : 0, y = update ? a[3] : 0;
    unsigned w = a[2 + 2 * update], h = a[3 + 2 * update], f = a[4 + 2 * update];
    unsigned ea = a[5 + 2 * update], pitch = a[6 + 2 * update];
    unsigned bpp = textureBpp(f);
    if (!w || !h || w > RTG3D_MAX_TEXTURE || h > RTG3D_MAX_TEXTURE || f > RTG3D_LA8 ||
        pitch < w * bpp || pitch > RTG3D_MAX_TEXTURE * 4 ||
        (uint64_t)ea + (uint64_t)(h - 1) * pitch + w * bpp > UINT64_C(0x100000000)) {
        return RTG3D_BAD_VALUE;
    }
    struct GpuLevel* l = levels + a[1];
    if ((update && !l->width) || (!update && (l->width || (a[1] && !levels[0].width)))) {
        return RTG3D_BAD_HANDLE;
    }
    if (update && (x > l->width || y > l->height || w > l->width - x || h > l->height - y)) {
        return RTG3D_BAD_VALUE;
    }
    if (!update && a[1] && (!levels[0].width || w != (levels[0].width >> a[1] ? levels[0].width >> a[1] : 1) ||
        h != (levels[0].height >> a[1] ? levels[0].height >> a[1] : 1))) { return RTG3D_BAD_VALUE; }
    unsigned pages = ((ea & 4095) + (h - 1) * pitch + w * bpp + 4095) / 4096;
    for (unsigned i = 0; i < pages; i++) {
        cpu->upload[i] = guest_map((ea & ~4095u) + i * 4096, 0);
        if (!cpu->upload[i]) { return RTG3D_UNMAPPED; }
    }
    if (w * h > work_left) { return RTG3D_WORK_EXCEEDED; }
    work_left -= w * h;
    unsigned migrate = !update && a[1] && !levels[0].layout.offset;
    struct V3dMip chain[RTG3D_LEVELS];
    unsigned chain_bytes = migrate ? v3dMipLayout(levels[0].width, levels[0].height, chain) : 0;
    unsigned block = l->block, blocks = l->blocks;
    if ((!update && !a[1]) || migrate) {
        blocks = ((((w + 31) & ~31u) * ((h + 7) & ~7u) * 4) + 4095) / 4096;
        if (migrate) { blocks = chain_bytes / 4096; }
        unsigned run = 0;
        for (block = 0; block < RTG3D_TEXTURE_BYTES / 4096; block++) {
            unsigned available = !cpu->used[block];
            run = available ? run + 1 : 0;
            if (run == blocks) { block = block + 1 - blocks; break; }
        }
        if (block == RTG3D_TEXTURE_BYTES / 4096) { return RTG3D_NO_MEMORY; }
    }
    error = textureFence(a[0]); if (error) { return error; }
    if (migrate) {
        uint8_t* arena = v3d_guest_io.arena + G_TEXTURE;
        zeroBytes(arena + block * 4096, chain_bytes);
        unsigned bytes = ((levels[0].width + 31) & ~31u) * ((levels[0].height + 7) & ~7u) * 4;
        copyRow(arena + block * 4096 + chain[0].offset, arena + levels[0].block * 4096, bytes, 0);
        unsigned old_w = levels[0].width, old_h = levels[0].height;
        releaseLevel(levels);
        for (unsigned i = 0; i < RTG3D_LEVELS; i++) { levels[i].block = block; levels[i].layout = chain[i]; }
        levels[0].width = old_w; levels[0].height = old_h; levels[0].blocks = blocks;
        for (unsigned i = 0; i < blocks; i++) { cpu->used[block + i] = 1; }
    }
    if (!update) {
        if (!a[1]) {
            l->block = block; l->blocks = blocks;
            for (unsigned i = 0; i < blocks; i++) { cpu->used[block + i] = 1; }
            zeroBytes(v3d_guest_io.arena + G_TEXTURE + block * 4096, blocks * 4096);
            l->layout = (struct V3dMip){ 0, (w + 31) & ~31u, (h + 7) & ~7u, 4 };
        }
        l->width = w; l->height = h;
    }
    for (unsigned row = 0; row < h; row++) {
        AUDIO_YIELD();
        for (unsigned col = 0; col < w; col++) {
            uint8_t pixel[4] = { 0, 0, 0, 0 };
            unsigned at = (ea & 4095) + row * pitch + col * bpp;
            for (unsigned c = 0; c < bpp; c++) { pixel[c] = cpu->upload[(at+c)/4096][(at+c)&4095]; }
            unsigned color = textureColor(pixel, f);
            unsigned rgba = (color & 0xff00ff00) | ((color & 255) << 16) | ((color >> 16) & 255);
            v3dStoreLe32(v3d_guest_io.arena + G_TEXTURE + l->block * 4096 +
                          v3dMipOffset(&l->layout, x + col, y + row), rgba);
        }
    }
    texture_dirty = 1;
    // one enclosing range of changed allocations; gaps may be cleaned as well.
    l = levels; // The chain is one allocation; migration also changed its base image.
    if (l->block * 4096 < texture_start) { texture_start = l->block * 4096; }
    if ((l->block + l->blocks) * 4096 > texture_end) { texture_end = (l->block + l->blocks) * 4096; }
    return 0;
}

static unsigned vertexIndex(unsigned primitive, unsigned triangle, unsigned corner, unsigned indexed)
{
    unsigned i = primitive == RTG3D_TRIANGLES ? triangle * 3 + corner :
                 primitive == RTG3D_FAN ? (corner ? triangle + corner : 0) : triangle + corner;
    if (indexed) { i = (unsigned)cpu->indices[i*2] * 256 + cpu->indices[i*2+1]; }
    return i;
}
static int floatInteger(unsigned bits)
{
    unsigned a = bits & 0x7fffffff, exponent = a >> 23;
    if (exponent < 127) { return bits >> 31 ? -1 : 0; }
    unsigned shift = 150 - exponent;
    unsigned value = ((a & 0x7fffff) | 0x800000) >> shift;
    return bits >> 31 ? -(int)value - 1 : (int)value;
}
#if PI5_V3D
// All expanded vertices in one DRAW have the same material. Close the range
// before any capacity fence. The next DRAW may change uniforms or textures.
static void finishRange(struct V3dJobTexture tex, unsigned vertices)
{
    if (!vertices) { return; }
    uint64_t start = gpuTicks();
    v3dJobDraw(v3d_guest_io.arena, &job, state, tex, job.vertices - vertices, vertices);
    count(5, gpuTicks() - start);
    count(2, vertices / 3);
}
#endif

#if PI5_QPU_GEO
#include "pi5_qpu_geo.h"
#endif
static unsigned draw(const uint32_t* a, unsigned dual)
{
#if PI5_QPU_GEO
    if (!dual && a[0] == GEO_DRAW_ID) return geoDraw(a);
#endif
    if (dual != !!(state[0] & RTG3D_TEXTURE1) ||
        ((state[0] & RTG3D_COMBINE) && !(state[0] & RTG3D_TEXTURE)) ||
        (dual && !(state[0] & RTG3D_COMBINE))) { return RTG3D_BAD_VALUE; }
    if (!dual && (state[0] & RTG3D_COMBINE) && rtg3dCombineUses(job.combine, 3)) { return RTG3D_BAD_VALUE; }
    unsigned stride = dual ? 44 : 32;
    if (dual) {
        if (!job.combine[0] || !cpu->textures[job.combine[0]-1][0].width) { return RTG3D_BAD_HANDLE; }
        struct GpuLevel* l = cpu->textures[job.combine[0]-1];
        job.texture1 = (struct V3dJobTexture){ l->block * 4096 + l->layout.offset, l->width, l->height, 0 };
        while (job.texture1.max_level + 1 < RTG3D_LEVELS && l[job.texture1.max_level+1].width) { job.texture1.max_level++; }
    }
    if (!target.width) { return RTG3D_NO_TARGET; }
    unsigned primitive = a[0], n = a[1], indexed = a[3], count_vertices = indexed ? indexed : n;
    if (primitive > RTG3D_POINTS || !n || n > RTG3D_MAX_VERTICES || indexed > RTG3D_MAX_INDICES ||
        (a[2] & 3) || (indexed && (a[4] & 1)) || (!indexed && a[4]) ||
        (primitive == RTG3D_LINES && count_vertices % 2) ||
        (primitive == RTG3D_TRIANGLES && count_vertices % 3) ||
        ((primitive == RTG3D_STRIP || primitive == RTG3D_FAN) && count_vertices < 3)) { return RTG3D_BAD_VALUE; }
    if (primitive > RTG3D_FAN) { return RTG3D_UNSUPPORTED; }
    unsigned error = pinVideo(pending);
    if (error) { return error; }
    error = copyGuest(cpu->vertices, a[2], n * stride);
    if (!error && indexed) { error = copyGuest(cpu->indices, a[4], indexed * 2); }
    if (error) { return error; }
    for (unsigned i = 0; i < indexed; i++) {
        if ((unsigned)cpu->indices[i*2] * 256 + cpu->indices[i*2+1] >= n) { return RTG3D_BAD_VALUE; }
    }
    for (unsigned i = 0; i < n; i++) {
        const uint8_t* v = cpu->vertices + i * stride;
        // IEEE positive magnitudes order as integers. No float instructions or libc conversions.
        for (unsigned c = 0; c < 6; c++) {
            unsigned bits = word(v + c * 4), magnitude = bits & 0x7fffffff;
            unsigned limit = c < 2 ? 0x47000000 : c == 2 ? 0x3f800000 : c == 3 ? 0x49742400 : 0x46800000;
            if (magnitude > limit || ((c == 2 || c == 3) && (bits >> 31) && magnitude) ||
                (c == 3 && magnitude < 0x358637bd)) { return RTG3D_BAD_VALUE; }
            // guard-band safety contract. Finite extreme offscreen geometry is refused, never clamped.
            if (c < 2 && magnitude > 0x45000000) { return RTG3D_UNSUPPORTED; }
        }
    }
    if (dual) {
        for (unsigned i = 0; i < n; i++) {
            for (unsigned k = 0; k < 3; k++) {
                unsigned bits = word(cpu->vertices + i * stride + 32 + k * 4), magnitude = bits & 0x7fffffffu;
                if (magnitude > (k == 2 ? 0x49742400u : 0x46800000u) ||
                    (k == 2 && ((bits >> 31) || magnitude < 0x358637bd))) { return RTG3D_BAD_VALUE; }
            }
        }
    }
    unsigned factor = (state[0] & RTG3D_FOG) && job.fog[0] == 4;
    if (factor) {
        for (unsigned i = 0; i < n; i++) {
            if ((word(cpu->vertices + i * stride + 28) & 0x7fffffffu) > 0x49742400u) { return RTG3D_BAD_VALUE; }
        }
    }
    unsigned triangles = primitive == RTG3D_TRIANGLES ? count_vertices / 3 : count_vertices - 2;
    uint64_t work = 0;
    // Bound worst-case tile-list pressure before any emission; a single full-screen triangle fits 2 MiB.
    for (unsigned t = 0; t < triangles; t++) {
        AUDIO_YIELD();
        int lo_x = 2048, lo_y = 2048, hi_x = -2048, hi_y = -2048;
        for (unsigned c = 0; c < 3; c++) {
            const uint8_t* v = cpu->vertices + vertexIndex(primitive,t,c,indexed) * stride;
            int x = floatInteger(word(v)), y = floatInteger(word(v+4));
            if (x < lo_x) { lo_x = x; } if (x > hi_x) { hi_x = x; }
            if (y < lo_y) { lo_y = y; } if (y > hi_y) { hi_y = y; }
        }
        if (lo_x < 0) { lo_x = 0; } if (lo_y < 0) { lo_y = 0; }
        if (hi_x >= (int)target.width) { hi_x = target.width - 1; }
        if (lo_x < (int)state[RTG3D_S_SCISSOR_X]) { lo_x = state[RTG3D_S_SCISSOR_X]; }
        unsigned end_lo_x = state[RTG3D_S_SCISSOR_X] + state[RTG3D_S_SCISSOR_W];
        if (hi_x >= (int)end_lo_x) { hi_x = (int)end_lo_x - 1; }
        if (hi_y >= (int)target.height) { hi_y = target.height - 1; }
        if (lo_y < (int)state[RTG3D_S_SCISSOR_Y]) { lo_y = state[RTG3D_S_SCISSOR_Y]; }
        unsigned end_lo_y = state[RTG3D_S_SCISSOR_Y] + state[RTG3D_S_SCISSOR_H];
        if (hi_y >= (int)end_lo_y) { hi_y = (int)end_lo_y - 1; }
        if (hi_x >= lo_x && hi_y >= lo_y) { work += (unsigned)(hi_x-lo_x+1) * (unsigned)(hi_y-lo_y+1); }
    }
    if (work > work_left) { return RTG3D_WORK_EXCEEDED; }
    struct V3dJobTexture tex = { 0 };
    if (state[0] & RTG3D_TEXTURE) {
        if (!state[1] || !cpu->textures[state[1]-1][0].width) { return RTG3D_BAD_HANDLE; }
        struct GpuLevel* l = &cpu->textures[state[1]-1][0];
        tex.offset = l->block * 4096 + l->layout.offset;
        while (tex.max_level + 1 < RTG3D_LEVELS && l[tex.max_level + 1].width) { tex.max_level++; } tex.width = l->width; tex.height = l->height;
    }
    work_left -= work;
    count(1, 1);
#if PI5_V3D
    unsigned range = 0;
#endif
    for (unsigned t = 0; t < triangles; t++) {
        AUDIO_YIELD();
        // conservative maximum tile intersections avoids silent binner pool exhaustion.
        unsigned pressure = ((target.width + 63) / 64) * ((target.height + 63) / 64) * 256;
        // Use actual triangle bbox for ordinary workloads (400 small triangles must remain one job).
        int lx = 2048, ly = 2048, hx = -2048, hy = -2048;
        for (unsigned c = 0; c < 3; c++) {
            const uint8_t* v = cpu->vertices + vertexIndex(primitive,t,c,indexed) * stride;
            int x = floatInteger(word(v)), y = floatInteger(word(v+4));
            if (x < lx) { lx = x; } if (x > hx) { hx = x; }
            if (y < ly) { ly = y; } if (y > hy) { hy = y; }
        }
        if (lx < 0) { lx = 0; } if (ly < 0) { ly = 0; }
        if (hx >= (int)target.width) { hx = target.width - 1; }
        if (lx < (int)state[RTG3D_S_SCISSOR_X]) { lx = state[RTG3D_S_SCISSOR_X]; }
        unsigned end_lx = state[RTG3D_S_SCISSOR_X] + state[RTG3D_S_SCISSOR_W];
        if (hx >= (int)end_lx) { hx = (int)end_lx - 1; }
        if (hy >= (int)target.height) { hy = target.height - 1; }
        if (ly < (int)state[RTG3D_S_SCISSOR_Y]) { ly = state[RTG3D_S_SCISSOR_Y]; }
        unsigned end_ly = state[RTG3D_S_SCISSOR_Y] + state[RTG3D_S_SCISSOR_H];
        if (hy >= (int)end_ly) { hy = (int)end_ly - 1; }
        pressure = hx >= lx && hy >= ly ? ((unsigned)hx/64-(unsigned)lx/64+1) *
                      ((unsigned)hy/64-(unsigned)ly/64+1) * 256 : 0;
        if (hx < lx || hy < ly) { continue; }
        if (pending && (job.draws == G_MAX_DRAWS || job.vertices + 3 > G_MAX_VERTICES ||
                        job.pressure + pressure > 1536 * 1024)) {
#if PI5_V3D
            finishRange(tex, range);
            range = 0;
#endif
            error = flush(CAPACITY); if (error) { return error; }
        }
        error = beginJob(); if (error) { return error; }
        guest_draws = 1; last_clear = 0;
        dirtyBox((struct GpuBox){ lx, ly, hx + 1, hy + 1 });
        if (state[RTG3D_S_COLOR_MASK] & (target.format == RTG3D_BGRA8 ? 15 : 7)) { color_touched = 1; }
        uint64_t start = gpuTicks();
#if !PI5_V3D
        unsigned first = job.vertices;
#endif
        unsigned flat = word(cpu->vertices + vertexIndex(primitive,t,0,indexed) * stride + 24);
        for (unsigned c = 0; c < 3; c++) {
            const uint8_t* v = cpu->vertices + vertexIndex(primitive,t,c,indexed) * stride;
            uint8_t* out = v3d_guest_io.arena + (factor ? G_FACTOR_VERTEX : dual ? G_MT_VERTEX : G_VERTEX) + job.vertices++ * (factor ? 56 : dual ? 52 : 40);
            for (unsigned k = 0; k < 4; k++) {
                unsigned bits = word(v + k * 4);
                if (k == 3 && !(state[0] & (RTG3D_PERSPECTIVE | RTG3D_FOG))) { bits = 0x3f800000; }
                v3dStoreLe32(out + k * 4, bits);
            }
            unsigned color = state[0] & RTG3D_GOURAUD ? word(v + 24) : flat;
            for (unsigned k = 0; k < 4; k++) {
                unsigned shift = k == 3 ? 24 : 16 - k * 8;
#if PI5_V3D
                v3dStoreLe32(out + 16 + k * 4, channel_float[(color >> shift) & 255]);
#else
                v3dStoreLe32(out + 16 + k * 4, v3dFloatRatio((color >> shift) & 255, 255));
#endif
            }
            v3dStoreLe32(out + 32, word(v + 16));
            v3dStoreLe32(out + 36, word(v + 20));
            if (factor) {
                v3dStoreLe32(out + 40, 0); v3dStoreLe32(out + 44, 0); v3dStoreLe32(out + 48, 0x3f800000);
                v3dStoreLe32(out + 52, word(v + 28));
            }
            if (dual) {
                v3dStoreLe32(out + 40, word(v + 32)); v3dStoreLe32(out + 44, word(v + 36));
                v3dStoreLe32(out + 48, state[0] & RTG3D_PERSPECTIVE ? word(v + 40) : 0x3f800000);
            }
        }
#if PI5_V3D
        range += 3;
#else
        v3dJobDraw(v3d_guest_io.arena, &job, state, tex, first, 3);
        count(2, 1);
#endif
        if (state[0] & RTG3D_TEXTURE) { cpu->referenced[(state[1]-1)/32] |= 1u << ((state[1]-1)&31); }
        if (dual) { cpu->referenced[(job.combine[0]-1)/32] |= 1u << ((job.combine[0]-1)&31); }
        count(5, gpuTicks() - start);
        job.pressure += pressure;
    }
#if PI5_V3D
    finishRange(tex, range);
#endif
    return 0;
}

static unsigned stencilIo(const uint32_t* a)
{
    if (!target.width) { return RTG3D_NO_TARGET; }
    if (!rtg3dStencilIoValid(a, target.width, target.height)) { return RTG3D_BAD_VALUE; }
    unsigned n = a[3] * a[4], bytes = n * (a[5]/8);
    if (!n) { return 0; }
    if (n > work_left) { return RTG3D_WORK_EXCEEDED; }
    if (a[0]) {
        for (unsigned kind = 0; kind < 2; kind++) {
            unsigned ea = a[6+kind], length = kind ? (a[7] ? n : 0) : bytes;
            for (unsigned at = 0; at < length;) {
                if (!guest_map(ea+at, !kind && a[0] == 2)) { return RTG3D_UNMAPPED; }
                at += min(length-at, 4096-((ea+at)&4095));
            }
        }
    }
    unsigned error = flush(STENCIL); if (error) { return error; }
    work_left -= n;
    for (unsigned i = 0; i < 9; i++) { v3d_guest_io.stencil_io[i] = a[i]; }
    if (!a[0]) { return worker(4); }
    uint8_t* scratch = v3d_guest_io.arena + G_STENCIL_IO;
    v3d_guest_io.stencil_io[4] = 1;
    // one bounded worker transaction per row; span access is infrequent, never exposes guest pointers.
    for (unsigned y = 0; y < a[4]; y++) {
        v3d_guest_io.stencil_io[2] = a[2]+y;
        if (a[0] == 1) {
            for (unsigned x = 0; x < a[3]; x++) {
                unsigned ea = a[6]+(y*a[3]+x)*(a[5]/8)+a[5]/8-1;
                scratch[x] = *(const uint8_t*)guest_map(ea, 0);
                scratch[RTG3D_MAX_WIDTH+x] = !a[7] || *(const uint8_t*)guest_map(a[7]+y*a[3]+x, 0);
            }
        }
        error = worker(4); if (error) { target.width = 0; return error; }
        if (a[0] == 2) {
            for (unsigned x = 0; x < a[3]; x++) {
                unsigned ea = a[6]+(y*a[3]+x)*4;
                for (unsigned k = 0; k < 4; k++) { *(uint8_t*)guest_map(ea+k, 1) = k == 3 ? scratch[x] : 0; }
            }
        }
    }
    return 0;
}

uint32_t rtg3dV3dExecute(uint32_t ea, uint32_t bytes, Rtg3dMap map, uint8_t* const* pages)
{
    unsigned expected = 0;
    if (!__atomic_compare_exchange_n(&active, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return RTG3D_BUSY;
    }
    submitCount(0, 1); submitCount(1, bytes);
    uint64_t before_jobs = __atomic_load_n(&counters[0], __ATOMIC_RELAXED);
    uint64_t before_draws = __atomic_load_n(&counters[1], __ATOMIC_RELAXED);
    unsigned error = 0, index = 0;
    uint64_t start = gpuTicks(), before_bin = __atomic_load_n(&counters[6], __ATOMIC_RELAXED);
    uint64_t before_render = __atomic_load_n(&counters[7], __ATOMIC_RELAXED);
    uint64_t before_copy = __atomic_load_n(&counters[9], __ATOMIC_RELAXED);
    uint64_t before_build = __atomic_load_n(&counters[5], __ATOMIC_RELAXED);
    if (!bytes || bytes > RTG3D_MAX_COMMAND_BYTES || (bytes | ea) & 3) {
        error = RTG3D_BAD_LENGTH;
    } else if (!map || !pages) {
        error = RTG3D_BAD_VALUE;
    } else {
        guest_map = map; video = pages;
        work_left = RTG3D_WORK_LIMIT;
        error = initialize();
        if (!error) { error = copyGuest(cpu->commands, ea, bytes); }
    }
    for (unsigned at = 0; !error && at < bytes; index++) {
        AUDIO_YIELD();
        if (bytes - at < 8) { error = RTG3D_BAD_LENGTH; break; }
        unsigned op = word(cpu->commands + at), words = word(cpu->commands + at + 4);
        const uint8_t lengths[] = { 0, 7, 9, 9, 11, 3, 19, 7, 2, 7, 28, 7, 10, 11 };
        if (!op || op > RTG3D_STENCIL_IO) { error = RTG3D_BAD_COMMAND; break; }
        if (words != lengths[op] || words > (bytes - at) / 4) { error = RTG3D_BAD_LENGTH; break; }
        uint32_t a[RTG3D_COMBINE_WORDS];
        for (unsigned i = 0; i < words - 2; i++) { a[i] = word(cpu->commands + at + 8 + i * 4); }
        switch (op) {
            case RTG3D_SET_TARGET: error = setTarget(a); break;
            case RTG3D_CLEAR: error = clear(a); break;
            case RTG3D_SET_STATE: error = setState(a); break;
            case RTG3D_DRAW: case RTG3D_DRAW_DUAL: error = draw(a, op == RTG3D_DRAW_DUAL); break;
            case RTG3D_FLUSH: error = flush(FENCE); break;
            case RTG3D_SET_FOG:
                if (!rtg3dFogValid(a)) { error = RTG3D_BAD_VALUE; }
                else { for (unsigned i = 0; i < 5; i++) { job.fog[i] = a[i]; } }
                break;
            case RTG3D_SET_COMBINE:
                if (!rtg3dCombineValid(a)) { error = RTG3D_BAD_VALUE; }
                else { for (unsigned i = 0; i < RTG3D_COMBINE_WORDS; i++) { job.combine[i] = a[i]; } }
                break;
            case RTG3D_SET_STENCIL:
                if (!rtg3dStencilValid(a)) { error = RTG3D_BAD_VALUE; }
                else { for (unsigned i = 0; i < 8; i++) { job.stencil[i] = a[i]; } }
                break;
            case RTG3D_STENCIL_IO: error = stencilIo(a); break;
            default: error = texture(op, a); break;
        }
        if (error == RTG3D_UNSUPPORTED) { __atomic_fetch_add(&unsupported[op], 1, __ATOMIC_RELAXED); }
        at += words * 4;
        if (error) { break; }
    }
    uint64_t gpu = __atomic_load_n(&counters[6], __ATOMIC_RELAXED) - before_bin +
                   __atomic_load_n(&counters[7], __ATOMIC_RELAXED) - before_render;
    uint64_t elapsed = gpuTicks() - start;
    if (!error && pending && __atomic_load_n(&counters[0], __ATOMIC_RELAXED) == before_jobs &&
        __atomic_load_n(&counters[1], __ATOMIC_RELAXED) != before_draws) {
        submitCount(2, 1); submitCount(3, elapsed);
    }
    uint64_t measured = gpu + __atomic_load_n(&counters[9], __ATOMIC_RELAXED) - before_copy +
                         __atomic_load_n(&counters[5], __ATOMIC_RELAXED) - before_build;
    count(10, elapsed > measured ? elapsed - measured : 0); // Validation/upload/queue/cache/init, not hidden from totals.
    __atomic_store_n(&active, 0, __ATOMIC_RELEASE);
    return error ? (index << 8) | error : 0;
}
#if PI5_V3D
#include "rtg_composite.h"
#endif
void rtg3dV3dReset(void)
{
    unsigned expected = 0;
    if (!__atomic_compare_exchange_n(&active, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) { return; }
    if (!ready || poisoned) { __atomic_store_n(&active, 0, __ATOMIC_RELEASE); return; }
    // Reset discards pending lists. No GPU is in flight after a synchronous register call returns.
    zeroBytes(cpu, sizeof(*cpu));
    zeroBytes(&target, sizeof(target));
    zeroBytes(&job, sizeof(job));
    rtg3dCombineDefault(job.combine);
    job.fog[0] = 1; job.fog[2] = 0x3f800000;
    defaultState();
    texture_dirty = 0; texture_start = RTG3D_TEXTURE_BYTES; texture_end = 0;
    __atomic_store_n(&pending, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&active, 0, __ATOMIC_RELEASE);
}
uint32_t rtg3dV3dQuery(uint32_t selector)
{
#if PI5_V3D
#ifndef V3D_HOST_TEST
#if PI5_RTG_PROFILE || PI5_SCAN_AB
    extern unsigned pi5_scan_query(unsigned);
    if (selector >= 0x7200 && selector <= 0x7301) return pi5_scan_query(selector - 0x7200);
#if PI5_SCAN_AB
    if (selector >= 0x7400 && selector < 0x7500) return pi5_scan_query(selector - 0x7200);
#endif
#endif
    extern unsigned v71Query(unsigned);
    if (selector >= 0x7110 && selector < 0x7118) return v71Query(selector - 0x7100);
    if (selector >= 0x7100 && selector < 0x7110) return v71Query(selector - 0x7100);
#endif
#if PI5_QPU_GEO
    if (selector == GEO_DRAW_QUERY) return GEO_DRAW_ID;
    if (selector == GEO_OVERLAP_CAP) return GEO_DRAW_ID;
    if (selector == GEO_OVERLAP_QUERY) return overlapped_jobs;
#endif
    if (selector >= 0x7120 && selector < 0x7130) return (unsigned)counters[selector-0x7120];
    if (selector >= 0x7130 && selector < 0x713c) return (unsigned)submission[selector-0x7130];
    if (selector >= 0x7150 && selector < 0x715c) return comp_stats[selector-0x7150];
#if PI5_RTG_PROFILE
    if (selector >= 0x7160 && selector < 0x7169) return comp_phase[selector - 0x7160];
#endif
    if (selector == 0x7140) return rendered_records;
    if (selector == 0x7141) return v3d_guest_io.frequency;
#if PI5_TILE_IO
    if (selector >= 0x7142 && selector < 0x7145) return tile_stats[selector - 0x7142];
#endif
#endif
    const uint32_t values[] = { RTG3D_VERSION, RTG3D_MAX_WIDTH, RTG3D_MAX_HEIGHT, RTG3D_HANDLES,
        RTG3D_MAX_TEXTURE, RTG3D_TEXTURE_BYTES, RTG3D_LEVELS, RTG3D_MAX_COMMAND_BYTES,
        RTG3D_MAX_VERTICES, RTG3D_MAX_INDICES, RTG3D_WORK_LIMIT, RTG3D_VIDEO_BYTES,
        /* the card's 16-bit bitmaps are R5G6B5PC (little-endian), measured with w3dtest on hardware */
        RTG3D_CAP_GPU | RTG3D_CAP_FLUSH | RTG3D_CAP_ALPHA | RTG3D_CAP_ENV | RTG3D_CAP_MIP | RTG3D_CAP_FOG | RTG3D_CAP_MULTITEXTURE | RTG3D_CAP_STENCIL | RTG3D_CAP_FOG_FACTOR };
    return selector < sizeof(values)/sizeof(values[0]) ? values[selector] : 0;
}
void rtg3dV3dDirect(unsigned enable)
{
    __atomic_store_n(&direct_enabled, !!enable, __ATOMIC_RELEASE);
    kprintf("[V3D] DIRECT enabled=%u full-bitmap-clear aligned-64-only; applies-at-next-flush\n", !!enable);
}

void rtg3dV3dStats(void)
{
    uint64_t v[16];
    for (unsigned i = 0; i < 16; i++) { v[i] = __atomic_load_n(&counters[i], __ATOMIC_RELAXED); }
    uint64_t hz = v3d_guest_io.frequency ? v3d_guest_io.frequency : 1;
    kprintf("[V3D] BACKEND jobs=%llu draws=%llu triangles=%llu flushes=%llu copies=%llu errors=%llu\n",
            v[0], v[1], v[2], v[3], v[4], v[8]);
    kprintf("[V3D] BACKEND build_us=%llu bin_us=%llu render_us=%llu copy_us=%llu other_us=%llu\n",
            v[5]*1000000/hz, v[6]*1000000/hz, v[7]*1000000/hz, v[9]*1000000/hz, v[10]*1000000/hz);
    kprintf("[V3D] BACKEND clears_full=%llu clears_rect=%llu pixels_in=%llu pixels_out=%llu\n",
            v[11], v[12], v[13], v[14]);
    kprintf("[V3D] BACKEND cpu_clear_flushes=%llu\n", v[15]);
    uint64_t direct = __atomic_load_n(&direct_jobs, __ATOMIC_RELAXED);
    kprintf("[V3D] BACKEND direct_jobs=%llu copied_jobs=%llu direct_enabled=%u\n", direct, v[4],
            __atomic_load_n(&direct_enabled, __ATOMIC_ACQUIRE));
    uint64_t sub[12];
    for (unsigned i = 0; i < 12; i++) { sub[i] = __atomic_load_n(&submission[i], __ATOMIC_RELAXED); }
    kprintf("[V3D] SUBMIT buffers=%llu bytes=%llu deferred_buffers=%llu deferred_us=%llu texture_deferred=%llu empty_flushes=%llu\n",
            sub[0], sub[1], sub[2], sub[3]*1000000/hz, sub[4], sub[5]);
    kprintf("[V3D] FORCED fence=%llu target=%llu texture=%llu capacity=%llu clear=%llu stencil=%llu\n",
            sub[6], sub[7], sub[8], sub[9], sub[10], sub[11]);
    for (unsigned op = 1; op <= RTG3D_STENCIL_IO; op++) {
        kprintf("[V3D] UNSUPPORTED command=%u count=%llu\n", op,
                __atomic_load_n(&unsupported[op], __ATOMIC_RELAXED));
    }
    kprintf("[V3D] BACKEND pending=%u poisoned=%u owner=%u\n",
            __atomic_load_n(&pending, __ATOMIC_ACQUIRE), __atomic_load_n(&poisoned, __ATOMIC_ACQUIRE),
            __atomic_load_n(&v3d_guest_io.claim, __ATOMIC_ACQUIRE));
}
#endif
