/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/.
 * BCM2712 synchronous V3D 7.1 queues. Derived from the Pi 4 guest path.
 * No Pi 4 reset, mailbox or physical addresses. The platform owns reset.
 */
#include "config.h"
#if PI5_V3D
#include "../boards/rtg3d_v3d.h"
#include "tlsf.h"
#include "v71_bin.h"
extern void kprintf(const char *format, ...);

extern void *tlsf;
extern uintptr_t mmu_virt2phys(uintptr_t);
extern void arm_flush_cache(uintptr_t, uint32_t);
extern void arm_dcache_invalidate(uintptr_t, uint32_t);

#define V3D_MAP_BASE UINT64_C(0xf2c00000)
#define V3D_CORE (V3D_MAP_BASE + 0x4000)
#define audioFlush arm_flush_cache
#define audioInvalidate arm_dcache_invalidate
#define MMU_ERRORS ((1u << 27) | (1u << 20) | (1u << 12))
#define MMU_SETTINGS ((1u << 26) | (1u << 25) | (1u << 19) | (1u << 18) | \
                      (1u << 16) | (1u << 11) | (1u << 10) | 1u)
enum {
    INT_STS = 0x050, INT_CLR = 0x058, MMUC_CONTROL = 0x1000,
    MMU_CTL = 0x1200, MMU_PT_PA_BASE = 0x1204, MMU_ILLEGAL_ADDR = 0x1230,
    CTL_SLCACTL = 0x024, CTL_L2TCACTL = 0x030, CTL_L2TFLSTA = 0x034, CTL_L2TFLEND = 0x038,
    CLE_CT1QBA = 0x164, CLE_CT1QEA = 0x16c, CLE_RFC = 0x138, CLE_BFC = 0x134,
    CLE_CT0QTS = 0x15c, CLE_CT0QBA = 0x160, CLE_CT0QEA = 0x168, CLE_CT0QMA = 0x170, CLE_CT0QMS = 0x174,
    PTB_BPOA = 0x308, PTB_BPOS = 0x30c, ERR_STAT = 0xf20,
    MMIO_TIMEOUT_US = 100000, RENDER_TIMEOUT_US = 500000
};

struct V3dGuestIo v3d_guest_io;
unsigned v71_revision;
static unsigned diag[24] = { 0x56334437 };
static struct {
    uint8_t *page_table, *scratch;
    uint64_t pt_phys, scratch_phys, frequency;
    unsigned failed;
} gpu;

#if PI5_WATCH_HOST
unsigned pi5_watch_gpu(void)
{
    return __atomic_load_n(&diag[1],__ATOMIC_RELAXED) |
           (__atomic_load_n(&diag[15],__ATOMIC_RELAXED)<<8);
}
#endif
unsigned v71Query(unsigned i) { return i < 24 ? diag[i] : 0; }

static void barrier(void)
{
    __asm__ volatile("dsb sy" ::: "memory");
}

static uint64_t ticks(void)
{
    uint64_t value;
    __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(value));
    return value;
}

static uint64_t deadline(unsigned us)
{
    return ticks() + (gpu.frequency * us + 999999) / 1000000;
}

static uint32_t readRegister(uintptr_t address)
{
    uint32_t value = v3dLe32(*(volatile uint32_t*)address);
    barrier();
    return value;
}

static void writeRegister(uintptr_t address, uint32_t value)
{
    barrier();
    *(volatile uint32_t*)address = v3dLe32(value);
    barrier();
}


static int waitBits(uintptr_t address, unsigned mask)
{
    uint64_t end = deadline(MMIO_TIMEOUT_US);
    do {
        if (!(readRegister(address) & mask)) return 0;
    } while (ticks() < end);
    return -1;
}

static int errors(void)
{
    return (readRegister(V3D_MAP_BASE + INT_STS) & 0x38) ||
           (readRegister(V3D_MAP_BASE + MMU_CTL) & MMU_ERRORS) ||
           (readRegister(V3D_CORE + INT_STS) & 0x3c);
}

static int startGpu(void);
static int initGpu(void)
{
    __atomic_store_n(&diag[1], 1, __ATOMIC_RELAXED);
    diag[2] = readRegister(V3D_MAP_BASE + 12);
    diag[3] = readRegister(V3D_MAP_BASE + 20);
    v71_revision = (diag[3] >> 8) & 255;
    if ((diag[2] & 15) != 7) return -1;
    diag[4] = readRegister(V3D_CORE);
    diag[5] = readRegister(V3D_CORE + 4);
    if ((diag[4] >> 24) != 7 || (diag[5] & 15) != 1 || v71_revision < 5) return -1;
    __atomic_store_n(&diag[1], 2, __ATOMIC_RELAXED);
    gpu.page_table = tlsf_malloc_aligned(tlsf, V3D_PT_BYTES, 4096);
    gpu.scratch = tlsf_malloc_aligned(tlsf, 4096, 4096);
    uint8_t* arena = tlsf_malloc_aligned(tlsf, V3D_GUEST_BYTES, 4096);
    v3d_guest_io.cpu = tlsf_malloc_aligned(tlsf, v3d_guest_io.cpu_bytes, 4096);
    if (!gpu.page_table || !gpu.scratch || !arena || !v3d_guest_io.cpu) return -1;
    v3d_guest_io.arena = arena;
    __atomic_store_n(&diag[1], 3, __ATOMIC_RELAXED);
    gpu.pt_phys = mmu_virt2phys((uintptr_t)gpu.page_table);
    gpu.scratch_phys = mmu_virt2phys((uintptr_t)gpu.scratch);
    if ((gpu.pt_phys | gpu.scratch_phys) & 4095 ||
        gpu.pt_phys >= (UINT64_C(1)<<36)-V3D_PT_BYTES ||
        gpu.scratch_phys >= (UINT64_C(1)<<36)) return -1;
    for (unsigned i=0; i<V3D_PT_BYTES; i+=4096)
        if (mmu_virt2phys((uintptr_t)gpu.page_table+i) != gpu.pt_phys+i) return -1;
    for (unsigned i=0; i<V3D_PT_BYTES; i+=8) *(uint64_t*)(gpu.page_table+i) = 0;
    for (unsigned i=0; i<4096; i+=8) *(uint64_t*)(gpu.scratch+i) = 0;
    for (unsigned i=0; i<V3D_GUEST_BYTES; i+=8) *(uint64_t*)(arena+i) = 0;
    for (unsigned i=0; i<V3D_GUEST_BYTES; i+=4096) {
        uint64_t pa = mmu_virt2phys((uintptr_t)arena+i);
        if (!pa || v3dEncodePte(gpu.page_table+((V3D_GUEST_VA+i)>>12)*4, pa, 1)) return -1;
    }
    __atomic_store_n(&diag[1], 4, __ATOMIC_RELAXED);
    audioFlush((uintptr_t)arena, V3D_GUEST_BYTES);
    audioFlush((uintptr_t)gpu.page_table, V3D_PT_BYTES);
    audioFlush((uintptr_t)gpu.scratch, 4096);
    return startGpu();
}

/* The GPU's registers for the tables and the arena initGpu() made: at the start, and again after the user host
   (aarch64/user_host.c) had the GPU for one of its programs and left it reset with tables of its own. */
static int startGpu(void)
{
    writeRegister(V3D_MAP_BASE + INT_CLR, UINT32_MAX);
    writeRegister(V3D_CORE + INT_CLR, UINT32_MAX);
    writeRegister(V3D_MAP_BASE + MMU_PT_PA_BASE, (uint32_t)(gpu.pt_phys >> 12));
    writeRegister(V3D_MAP_BASE + MMU_ILLEGAL_ADDR, (uint32_t)(gpu.scratch_phys >> 12) | (1u<<31));
    writeRegister(V3D_MAP_BASE + MMU_CTL, MMU_SETTINGS);
    writeRegister(V3D_MAP_BASE + MMUC_CONTROL, 1);
    if (waitBits(V3D_MAP_BASE + MMU_CTL, 128)) return -1;
    writeRegister(V3D_MAP_BASE + MMU_CTL, MMU_SETTINGS | 4);
    writeRegister(V3D_MAP_BASE + MMUC_CONTROL, 3);
    if (waitBits(V3D_MAP_BASE + MMU_CTL, 128) || waitBits(V3D_MAP_BASE + MMUC_CONTROL, 4)
        || readRegister(V3D_MAP_BASE + MMU_PT_PA_BASE) != gpu.pt_phys >> 12 || errors()) return -1;
    __atomic_store_n(&diag[1], 5, __ATOMIC_RELAXED);
    return 0;
}

static int prepareTriangleJob(void)
{
    writeRegister(V3D_CORE + CTL_L2TFLSTA, 0);
    writeRegister(V3D_CORE + CTL_L2TFLEND, UINT32_MAX);
    if (waitBits(V3D_CORE + CTL_L2TCACTL, 1)) return -1;
    writeRegister(V3D_CORE + CTL_L2TCACTL, 1);
    writeRegister(V3D_CORE + CTL_SLCACTL, 0x0f0f0f0f);
    if (waitBits(V3D_CORE + CTL_L2TCACTL, 1)) return -1;
    writeRegister(V3D_CORE + INT_CLR, UINT32_MAX);
    return errors() ? -1 : 0;
}

static int waitTriangleJob(int bin, unsigned previous)
{
    uint64_t end = deadline(RENDER_TIMEOUT_US);
    struct BinState state = {0};
    do {
        unsigned irq = readRegister(V3D_CORE + INT_STS);
        if ((readRegister(V3D_MAP_BASE + INT_STS) & 0x38) ||
            (readRegister(V3D_MAP_BASE + MMU_CTL) & MMU_ERRORS)) return -1;
        if (!bin) {
            if (irq & 0x3c) return -1;
            if (!(irq & 1)) continue;
            if ((readRegister(V3D_CORE + CLE_RFC) & 255) != ((previous+1)&255)) return -1;
            diag[7]++;
            return 0;
        }
        if (!(irq & 0x3e)) continue;
        unsigned addr = 0;
        unsigned count = readRegister(V3D_CORE + CLE_BFC) & 255;
        if (irq & 4) diag[16]++;
        switch (binStep(&state, irq, previous, count, &addr)) {
        case BIN_WAIT: break;
        case BIN_FEED:
            writeRegister(V3D_CORE + INT_CLR, 4);
            writeRegister(V3D_CORE + PTB_BPOA, addr);
            writeRegister(V3D_CORE + PTB_BPOS, V71_BLOCK);
            diag[17]++;
            break;
        case BIN_DROP:
            writeRegister(V3D_CORE + INT_CLR, 14);
            diag[6]++;
            diag[18]++;
            return 1;
        case BIN_RENDER:
            diag[6]++;
            return 0;
        case BIN_FAULT:
            if ((irq & 0x36)==4 && state.used) diag[19]++;
            return -1;
        }
    } while (ticks() < end);
    diag[20]++;
    return -1;
}

static void guestColorCache(int invalidate)
{
    uintptr_t address = (uintptr_t)v3d_guest_io.arena + G_COLOR +
                        v3d_guest_io.color_y * v3d_guest_io.color_pitch +
                        v3d_guest_io.color_x * v3d_guest_io.color_bpp;
    unsigned rows = v3d_guest_io.color_h;
    unsigned bytes = v3d_guest_io.color_w * v3d_guest_io.color_bpp;
    // Full native rows are contiguous; avoid one DSB pair per scanline for fullscreen jobs.
    if (!v3d_guest_io.color_x && bytes == v3d_guest_io.color_pitch) {
        bytes *= rows;
        rows = 1;
    }
    for (unsigned row = 0; row < rows; row++) {
        if (invalidate) { audioInvalidate(address, bytes); }
        else { audioFlush(address, bytes); }
        address += v3d_guest_io.color_pitch;
    }
}

static void guestDepthCache(uintptr_t address, unsigned bytes, int clean)
{
    if (clean) { audioFlush(address, bytes); }
    else { audioInvalidate(address, bytes); }
}


void v3dGuestService(void)
{
    unsigned result = RTG3D_GPU_ERROR;
    unsigned tile_head = 0;
    if (gpu.failed) goto done;
#if USER_HOST
    {   /* One user of the GPU at a time (see user_host.c). While a program of the host has it, a call ends as a batch
           that was dropped: nothing went to the GPU, and nothing is held against the driver. */
        extern volatile int user_gpu_taken, user_gpu_other, user_gpu_lost;
        extern void bcm2712_v3d_reset(void);

        __atomic_store_n(&user_gpu_other, 1, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&user_gpu_taken, __ATOMIC_SEQ_CST)) {
            result = V71_DRAINED;
            goto done;
        }
        if (__atomic_exchange_n(&user_gpu_lost, 0, __ATOMIC_SEQ_CST)) {
            bcm2712_v3d_reset();
            if (v3d_guest_io.op != 1 && gpu.page_table) {       /* op 1 sets it up itself below */
                if (startGpu()) goto fault;
                kprintf("[V3D] BCM2712 set up again after a program of the user host\n");
            }
        }
    }
#endif
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(gpu.frequency));
    v3d_guest_io.frequency = gpu.frequency;
    v3d_guest_io.bin_ticks = v3d_guest_io.render_ticks = 0;
    if (v3d_guest_io.op == 1) {
        if (!gpu.frequency || initGpu()) goto fault;
    } else if (v3d_guest_io.op == 4) {
        v3dStencilIo(&v3d_guest_io, guestDepthCache);
    } else if (v3d_guest_io.op == 3) {
        v3dClearDepth(&v3d_guest_io, guestDepthCache);
    } else {
        uint8_t* a = v3d_guest_io.arena;
        if (v3d_guest_io.direct_count || !a) goto fault;
#if PI5_QPU_GEO
        if (v3d_guest_io.import_color && !v3d_guest_io.bcl_bytes) goto fault;
        if (!v3d_guest_io.import_color)
#endif
            guestColorCache(0);
        __atomic_store_n(&diag[1], 6, __ATOMIC_RELAXED);
        // CPU clear fences already cleaned their depth writes. Never clean stale ARM lines over GPU Z.
        audioFlush((uintptr_t)a + G_BCL, v3d_guest_io.bcl_bytes);
        audioFlush((uintptr_t)a + G_RCL, v3d_guest_io.rcl_bytes);
        tile_head = v71TileHead(a);
        audioFlush((uintptr_t)a + G_TILE, 128);
        if (v3d_guest_io.code_dirty) {
            audioFlush((uintptr_t)a + G_CODE, G_CODE_BYTES);
            audioFlush((uintptr_t)a + G_FOG_CODE, G_FOG_CODE_BYTES);
            audioFlush((uintptr_t)a + G_MT_VS, 4096);
        }
        else { audioFlush((uintptr_t)a + G_UNIFORM, 128); }
        if (v3d_guest_io.fog_used) { audioFlush((uintptr_t)a + G_FOG_UNIFORM, v3d_guest_io.draws * 128); }
        if (v3d_guest_io.factor_used) {
            audioFlush((uintptr_t)a + G_FACTOR_VERTEX, v3d_guest_io.vertices * 56);
        }
        if (v3d_guest_io.mt_used) {
            audioFlush((uintptr_t)a + G_MT_CODE, v3d_guest_io.mt_code_bytes);
            audioFlush((uintptr_t)a + G_MT_UNIFORM, v3d_guest_io.draws * 128);
            audioFlush((uintptr_t)a + G_MT_VERTEX, v3d_guest_io.vertices * 52);
        }
        audioFlush((uintptr_t)a + G_RECORD, v3d_guest_io.draws * 256);
        audioFlush((uintptr_t)a + G_VERTEX, v3d_guest_io.vertices * 40);
        if (v3d_guest_io.texture_dirty) {
            audioFlush((uintptr_t)a + G_TEXTURE + v3d_guest_io.texture_start, v3d_guest_io.texture_bytes);
        }
        if (__atomic_load_n(&v3d_guest_io.abandoned, __ATOMIC_ACQUIRE)) { goto fault; }
        if (prepareTriangleJob()) { goto fault; }
        if (v3d_guest_io.bcl_bytes) {
            __atomic_store_n(&diag[1], 7, __ATOMIC_RELAXED);
            unsigned bfc = readRegister(V3D_CORE + CLE_BFC) & 255;
            writeRegister(V3D_CORE + PTB_BPOA, 0);
            writeRegister(V3D_CORE + PTB_BPOS, 0);
            writeRegister(V3D_CORE + CLE_CT0QMA, V3D_GUEST_VA + G_POOL);
#if PI5_TEST_BIN_LIMIT
            static unsigned used;
            unsigned bytes = testBinBytes(v3d_guest_io.vertices, &used);
            if (bytes == 65536) kprintf("[V3D] BCM2712 CT0 diagnostic 65536 bytes\n");
            writeRegister(V3D_CORE + CLE_CT0QMS, bytes);
#else
            writeRegister(V3D_CORE + CLE_CT0QMS, 2 * 1024 * 1024);
#endif
            writeRegister(V3D_CORE + CLE_CT0QTS, (V3D_GUEST_VA + G_TSDA) | 2);
            uint64_t start = ticks();
            writeRegister(V3D_CORE + CLE_CT0QBA, V3D_GUEST_VA + G_BCL);
            writeRegister(V3D_CORE + CLE_CT0QEA, V3D_GUEST_VA + G_BCL + v3d_guest_io.bcl_bytes);
#if PI5_QPU_GEO
            /* The binner accesses code, vertices and tile lists, not G_COLOR.
             * Import guest pixels on the submitting core while CT0 runs.
             * Clean ARM writes before the second prepare and CT1 launch.
             * bin_ticks now measures exposed wait, excluding the import. */
            if (v3d_guest_io.import_color) {
                v3d_guest_io.import_color(0);
                guestColorCache(0);
                start = ticks();
            }
#endif
            diag[21] = bfc;
            int bin = waitTriangleJob(1, bfc);
#if PI5_TEST_BIN_LIMIT
            if (bytes == 65536)
                kprintf("[V3D] BCM2712 CT0 diagnostic result=%d bpca=%08x bpcs=%08x\n",
                        bin, readRegister(V3D_CORE + 0x300), readRegister(V3D_CORE + 0x304));
#endif
            if (bin < 0) goto fault;
            if (bin > 0) {
                /* No CT1, no copyback. Only a fenced CT0 may release the arena. */
                result = V71_DRAINED;
                __atomic_store_n(&diag[1], 10, __ATOMIC_RELAXED);
                kprintf("[V3D] BCM2712 drop oom=%u feeds=%u drops=%u\n",
                        diag[16], diag[17], diag[18]);
                goto done;
            }
            v3d_guest_io.bin_ticks = ticks() - start;
            if (prepareTriangleJob()) { goto fault; }
        }
        if (__atomic_load_n(&v3d_guest_io.abandoned, __ATOMIC_ACQUIRE)) { goto fault; }
        __atomic_store_n(&diag[1], 8, __ATOMIC_RELAXED);
        unsigned rfc = readRegister(V3D_CORE + CLE_RFC) & 255;
        uint64_t start = ticks();
        writeRegister(V3D_CORE + CLE_CT1QBA, V3D_GUEST_VA + G_RCL);
        writeRegister(V3D_CORE + CLE_CT1QEA, V3D_GUEST_VA + G_RCL + v3d_guest_io.rcl_bytes);
        if (waitTriangleJob(0, rfc)) { goto fault; }
        v3d_guest_io.render_ticks = ticks() - start;

        guestColorCache(1);
        __atomic_store_n(&diag[1], 9, __ATOMIC_RELAXED);
    }
    result = RTG3D_OK;
    goto done;
fault:
    // The failed arena and page table stay pinned until cold reset. Never
    // submit again or allow a late GPU write to reach an Amiga bitmap.
    gpu.failed = 1;
    diag[8] = readRegister(V3D_MAP_BASE + INT_STS);
    diag[9] = readRegister(V3D_MAP_BASE + MMU_CTL);
    diag[10] = readRegister(V3D_MAP_BASE + 0x1234);
    if (diag[4]) {
        diag[11] = readRegister(V3D_CORE + INT_STS);
        diag[12] = readRegister(V3D_CORE + ERR_STAT);
        diag[13] = readRegister(V3D_CORE + 0x110);
        diag[14] = readRegister(V3D_CORE + 0x114);
    }
    __atomic_store_n(&diag[15], 1, __ATOMIC_RELAXED);
    if (diag[4]) {
        if (diag[1] == 8 && v3d_guest_io.op == 2 && v3d_guest_io.arena) {
            kprintf("[V3D] BCM2712 tile before=%04x after=%04x width=%u height=%u rcl=%u rfc=%u\n",
                    tile_head, v71TileHead(v3d_guest_io.arena),
                    v3d_guest_io.width, v3d_guest_io.height, v3d_guest_io.rcl_bytes,
                    readRegister(V3D_CORE + CLE_RFC)&255);
        }
        diag[22] = readRegister(V3D_CORE + CLE_BFC) & 255;
        diag[23] = readRegister(V3D_CORE + CLE_RFC) & 255;
        kprintf("[V3D] BCM2712 fault stage=%u irq=%08x err=%08x ca=%08x/%08x bfc=%u/%u rfc=%u timeout=%u oom=%u refused=%u bcl=%u\n",
                diag[1], diag[11], diag[12], diag[13], diag[14], diag[21], diag[22],
                diag[23], diag[20], diag[16], diag[19], v3d_guest_io.bcl_bytes);
    }
done:
#if USER_HOST
    {
        extern volatile int user_gpu_other;
        __atomic_store_n(&user_gpu_other, 0, __ATOMIC_SEQ_CST);
    }
#endif
    v3d_guest_io.result = result;
    __atomic_store_n(&v3d_guest_io.request, 3, __ATOMIC_RELEASE);
}
#endif
