/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

    PM reset release / ASB enable adapted from Random06457, src/device/pm.cpp,
    a4f74ff75963cf387fe5a42b6c6aeb2d67923c5f. The rest is an independent,
    single-owner hardware experiment. No Linux driver code is included.

    Copyright (c) 2022 Random06457
    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:
    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.
    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.
*/
#include "v3d.h"
#include "config.h"
#include "hdmi_audio_yield.h"
#include "audio_perf.h"
#if PPC_PAULA_HDMI
#include "paula_hdmi.h"
#endif

#if PPC_BOARD && PPC_V3D
#include <stdbool.h>
#include <stdint.h>

#include "v3d_encode.h"
#include "v3d_scene.h"
#include "v3d_job.h"
#include "../boards/rtg3d_v3d.h"
#include "support.h"
#include "mmu.h"
#include "devicetree.h"
#include "tlsf.h"
#include "ppc_diagnostics.h"
#include "mailbox_lock.h"

// Hardware facts, not Linux helpers. Sources and bit positions: docs/ARCHITECTURE.md.
enum {
    HUB_IDENT0 = 0x008, HUB_IDENT1 = 0x00c, HUB_IDENT2 = 0x010, HUB_IDENT3 = 0x014,
    INT_STS = 0x050, INT_CLR = 0x058, INT_MSK_SET = 0x060,
    MMUC_CONTROL = 0x1000, MMU_CTL = 0x1200, MMU_PT_PA_BASE = 0x1204,
    MMU_ILLEGAL_ADDR = 0x1230, MMU_VIO_ADDR = 0x1234, MMU_VIO_ID = 0x122c, MMU_DEBUG_INFO = 0x1238,
    CTL_IDENT0 = 0x000, CTL_IDENT1 = 0x004, CTL_IDENT2 = 0x008,
    CTL_SLCACTL = 0x024, CTL_L2TCACTL = 0x030, CTL_L2TFLSTA = 0x034, CTL_L2TFLEND = 0x038,
    CLE_CT1CS = 0x104, CLE_CT1EA = 0x10c, CLE_CT1CA = 0x114, CLE_CT1RA = 0x11c,
    CLE_CT1LC = 0x124, CLE_CT1PC = 0x12c, CLE_RFC = 0x138, CLE_CT1QBA = 0x164, CLE_CT1QEA = 0x16c,
    CLE_CT0CS = 0x100, CLE_CT0EA = 0x108, CLE_CT0CA = 0x110, CLE_BFC = 0x134,
    CLE_CT0QTS = 0x15c, CLE_CT0QBA = 0x160, CLE_CT0QEA = 0x168, CLE_CT0QMA = 0x170, CLE_CT0QMS = 0x174,
    PTB_BPCA = 0x300, PTB_BPCS = 0x304, PTB_BPOA = 0x308, PTB_BPOS = 0x30c,
    ERR_STAT = 0xf20,
    PM_GRAFX = 0x10c, PM_V3DRSTN = 1u << 6, ASB_V3D_S_CTRL = 0x008, ASB_V3D_M_CTRL = 0x00c,
    ASB_REQ_STOP = 1, ASB_ACK = 2,
    MBOX_READ = 0x00, MBOX_PEEK = 0x10, MBOX_RX_STATUS = 0x18, MBOX_WRITE = 0x20, MBOX_TX_STATUS = 0x38,
    GET_CLOCK_STATE = 0x30001, SET_CLOCK_STATE = 0x38001, GET_CLOCK_RATE = 0x30002,
    GET_DOMAIN_STATE = 0x30030, SET_DOMAIN_STATE = 0x38030,
    V3D_CLOCK = 5, V3D_DOMAIN = 11,
    RCL_VA = 0x10000, TILE_VA = 0x11000, TARGET_VA = 0x21000,
    DRAW_VA = 0x30000, TSDA_VA = 0x40000, POOL_VA = 0x100000,
    GUARD_BYTES = 4096, TARGET_ALLOCATION = V3D_IMAGE_BYTES + 2 * GUARD_BYTES,
    MMIO_TIMEOUT_US = 100000, MAILBOX_TIMEOUT_US = 500000, RENDER_TIMEOUT_US = 1000000
};

#define V3D_HUB_PHYS UINT64_C(0xfec00000)
#define V3D_ASB_PHYS UINT64_C(0xfec11000)
#define V3D_PM_PHYS UINT64_C(0xfe100000)
#define V3D_MAP_BASE UINT64_C(0xffffff8100000000)
#define V3D_CORE (V3D_MAP_BASE + 0x4000)
#define V3D_ASB (V3D_MAP_BASE + 0x10000)
#define V3D_PM (V3D_MAP_BASE + 0x20000)
#define V3D_MAILBOX UINT64_C(0xf200b880)
#define PM_PASSWORD UINT32_C(0x5a000000)
#define MMU_ERRORS ((1u << 27) | (1u << 20) | (1u << 12))
#define MMU_SETTINGS ((1u << 26) | (1u << 25) | (1u << 19) | (1u << 18) | \
                      (1u << 16) | (1u << 11) | (1u << 10) | 1u)

struct V3dExperiment {
    uint8_t* mailbox;
    uint8_t* page_table;
    uint8_t* scratch;
    uint8_t* rcl;
    uint8_t* tile;
    uint8_t* target;
    uint8_t* draw;
    uint8_t* tile_state;
    uint8_t* tile_pool;
    uint8_t* scene_draw;
    uint8_t* scene_target;
    uint8_t* scene_state;
    uint8_t* scene_pool;
    uint8_t* scene_texture;
    bool scene_ready;
    uint64_t pt_phys;
    uint64_t scratch_phys;
    uint64_t frequency;
    bool mapped;
    bool identified;
    bool mmu_ready;
    bool mailbox_poisoned;
    bool reset_failed;
};

// one owner, one allocation per boot, retained even on failure. No large .bss and no DMA use-after-free.
static struct V3dExperiment experiment;

#if PPC_HDMI_AUDIO
static void audioCache(uintptr_t address, unsigned bytes, int invalidate)
{
    while (bytes) {
        unsigned n=bytes>32768?32768:bytes;
        if (invalidate) { arm_dcache_invalidate(address,n); }
        else { arm_flush_cache(address,n); }
        address+=n; bytes-=n; AUDIO_YIELD();
    }
}
static void audioFlush(uintptr_t address,unsigned bytes) { audioCache(address,bytes,0); }
static void audioInvalidate(uintptr_t address,unsigned bytes) { audioCache(address,bytes,1); }
#else
#define audioFlush arm_flush_cache
#define audioInvalidate arm_dcache_invalidate
#endif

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
    return ticks() + (experiment.frequency * us + 999999) / 1000000;
}

static uint32_t readRegister(uintptr_t address)
{
    AUDIO_YIELD();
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

static int fail(const char* reason)
{
    kprintf("[V3D] ERROR %s\n", reason);
    return -1;
}

static int waitBits(uintptr_t address, uint32_t mask, uint32_t expected, const char* name)
{
    const uint64_t end = deadline(MMIO_TIMEOUT_US);
    do {
        uint32_t value = readRegister(address);
        if ((value & mask) == expected) {
            return 0;
        }
        if (ticks() >= end) {
            kprintf("[V3D] TIMEOUT %s value=%08x mask=%08x expected=%08x\n", name, value, mask, expected);
            return fail(name);
        }
    } while (1);
}

static int isBcm2711(void)
{
    of_node_t* root = dt_find_node("/");
    of_property_t* compatible = root ? dt_find_property(root, "compatible") : NULL;
    if (!compatible || !compatible->op_value) {
        return 0;
    }
    const char* data = compatible->op_value;
    const char match[] = "brcm,bcm2711";
    for (uint32_t i = 0; i + sizeof(match) <= compatible->op_length; i++) {
        if ((i == 0 || data[i - 1] == 0) && !strncmp(data + i, match, sizeof(match))) {
            return 1;
        }
    }
    return 0;
}

static int mapBlock(uintptr_t physical, uintptr_t virtual, unsigned size)
{
    for (unsigned offset = 0; offset < size; offset += V3D_PAGE_BYTES) {
        if (mmu_virt2phys(virtual + offset) != UINTPTR_MAX) {
            return fail("mmio-va-occupied");
        }
    }
    mmu_map(physical, virtual, size, MMU_ACCESS | MMU_ATTR_DEVICE, 0);
    for (unsigned offset = 0; offset < size; offset += V3D_PAGE_BYTES) {
        if (mmu_virt2phys(virtual + offset) != physical + offset) {
            return fail("mmio-map");
        }
    }
    return 0;
}

static int prepare(void)
{
    if (!isBcm2711()) {
        return fail("not-bcm2711");
    }
    if (!experiment.mapped) {
        if (ppcHostFaults()) {
            return fail("host-fault-unprepared"); // Never take a possibly abandoned MMU/heap lock.
        }
        if (mapBlock(V3D_HUB_PHYS, V3D_MAP_BASE, 0x8000) ||
            mapBlock(V3D_ASB_PHYS, V3D_ASB, 0x1000) || mapBlock(V3D_PM_PHYS, V3D_PM, 0x1000)) {
            return -1;
        }
        experiment.mapped = true;
        kprintf("[V3D] MAP hub=fec00000 core=fec04000 asb=fec11000 pm=fe100000 (Device)\n");
    }
    if (mmu_virt2phys(V3D_MAILBOX) != 0xfe00b880) {
        return fail("mailbox-map");
    }
    if (!experiment.mailbox) {
        if (ppcHostFaults()) {
            return fail("host-fault-unprepared");
        }
        // keep the hardware-proven low mailbox buffer, NOT the relocated heap (PA ~0x764xxxxx).
        // BPPCInit reserves 512 B behind card RAM; the last 64 B are reserved for this experiment.
        // The common transaction reservation serializes firmware access with other FBReq users.
        extern uint32_t* FBReq;
        experiment.mailbox = (uint8_t*)FBReq + 448;
    }
    const uintptr_t physical = mmu_virt2phys((uintptr_t)experiment.mailbox);
    // firmware alias covers only the first GiB. Never truncate a relocated heap address.
    if (physical >= 0x40000000 || (physical & 63) ||
        mmu_virt2phys((uintptr_t)experiment.mailbox + 63) != physical + 63) {
        kprintf("[V3D] MAILBOX PA=%08x%08x; FBReq tail must be aligned, contiguous and below 1 GiB\n",
                (uint32_t)(physical >> 32), (uint32_t)physical);
        return fail("mailbox-address");
    }
    return 0;
}

static int property(uint32_t tag, uint32_t id, uint32_t argument, uint32_t* result)
{
    if (experiment.mailbox_poisoned) {
        return fail("mailbox-poisoned-reboot");
    }
    // Legacy framebuffer/clock clients use the same transaction reservation. Never wait on a dead owner.
    if (!rpiMailboxTryAcquire()) {
        return fail("mailbox-busy");
    }
    // Own buffer, exact response address, and never consume another user's queued response.
    if (!(readRegister(V3D_MAILBOX + MBOX_RX_STATUS) & (1u << 30))) {
        rpiMailboxRelease();
        return fail("mailbox-not-idle");
    }
    uint8_t* buffer = experiment.mailbox;
    memset(buffer, 0, 64);
    v3dStoreLe32(buffer, 32);
    v3dStoreLe32(buffer + 8, tag);
    v3dStoreLe32(buffer + 12, 8);
    v3dStoreLe32(buffer + 20, id);
    v3dStoreLe32(buffer + 24, argument);
    audioFlush((uintptr_t)buffer, 64); // DC CIVAC + DSB SY: firmware owns these cache lines now.
    const uint32_t request = (uint32_t)mmu_virt2phys((uintptr_t)buffer) | 0xc0000008u;
    const uint64_t end = deadline(MAILBOX_TIMEOUT_US);
    while (readRegister(V3D_MAILBOX + MBOX_TX_STATUS) & (1u << 31)) {
        if (ticks() >= end) {
            rpiMailboxRelease();
            return fail("mailbox-tx-timeout");
        }
    }
    writeRegister(V3D_MAILBOX + MBOX_WRITE, request);
    while (readRegister(V3D_MAILBOX + MBOX_RX_STATUS) & (1u << 30)) {
        if (ticks() >= end) {
            // retain both buffer AND mailbox reservation until reboot; a late reply is unsafe.
            experiment.mailbox_poisoned = true;
            return fail("mailbox-rx-timeout-reboot");
        }
    }
    if (readRegister(V3D_MAILBOX + MBOX_PEEK) != request) {
        experiment.mailbox_poisoned = true;
        return fail("mailbox-foreign-response-reboot");
    }
    (void)readRegister(V3D_MAILBOX + MBOX_READ);
    audioInvalidate((uintptr_t)buffer, 64);
    rpiMailboxRelease(); // Response consumed; only our private buffer is read below.
    if (v3dLoadLe32(buffer + 4) != 0x80000000u || v3dLoadLe32(buffer + 8) != tag ||
        v3dLoadLe32(buffer + 16) != 0x80000008u || v3dLoadLe32(buffer + 20) != id) {
        kprintf("[V3D] MAILBOX bad tag=%08x status=%08x length=%08x id=%08x\n", tag,
                v3dLoadLe32(buffer + 4), v3dLoadLe32(buffer + 16), v3dLoadLe32(buffer + 20));
        return fail("mailbox-rejected");
    }
    *result = v3dLoadLe32(buffer + 24);
    kprintf("[V3D] MBOX tag=%08x id=%u in=%08x out=%08x\n", tag, id, argument, *result);
    return 0;
}

static int clockState(unsigned enabled)
{
    uint32_t state;
    if (property(SET_CLOCK_STATE, V3D_CLOCK, enabled, &state) ||
        property(GET_CLOCK_STATE, V3D_CLOCK, 0, &state)) {
        return -1;
    }
    return (state & 3) == enabled ? 0 : fail("clock-state");
}

static int bridgeState(unsigned reg, bool stop)
{
    const uintptr_t address = V3D_ASB + reg;
    uint32_t value = readRegister(address) & 0x00ffffff;
    value = stop ? value | ASB_REQ_STOP : value & ~ASB_REQ_STOP;
    writeRegister(address, PM_PASSWORD | value);
    return waitBits(address, ASB_ACK, stop ? ASB_ACK : 0,
                    reg == ASB_V3D_S_CTRL ? "asb-slave" : "asb-master");
}

static int resetBlock(void)
{
    experiment.mmu_ready = false;
    experiment.scene_ready = false;
    experiment.identified = false;
    experiment.reset_failed = true;
    // Isolate only V3D; PM_GRAFX is read/modify/write, no HVS/HDMI or global domain power-off.
    if (bridgeState(ASB_V3D_S_CTRL, true) || bridgeState(ASB_V3D_M_CTRL, true) || clockState(0)) {
        return -1;
    }
    uint32_t graphics = readRegister(V3D_PM + PM_GRAFX) & 0x00ffffff;
    writeRegister(V3D_PM + PM_GRAFX, PM_PASSWORD | (graphics & ~PM_V3DRSTN));
    if (clockState(1)) {
        return -1;
    }
    // More than 32 cycles at any accepted clock >= 1 MHz; finite time-based delay.
    const uint64_t settle = deadline(100);
    while (ticks() < settle) {
        __asm__ volatile("yield");
    }
    if (clockState(0)) {
        return -1;
    }
    writeRegister(V3D_PM + PM_GRAFX, PM_PASSWORD | (graphics | PM_V3DRSTN));
    if (clockState(1) || bridgeState(ASB_V3D_M_CTRL, false) || bridgeState(ASB_V3D_S_CTRL, false)) {
        return -1;
    }
    if (!(readRegister(V3D_PM + PM_GRAFX) & PM_V3DRSTN)) {
        return fail("reset-not-released");
    }
    experiment.reset_failed = false;
    kprintf("[V3D] RESET released PM_GRAFX=%08x ASB_M=%08x ASB_S=%08x\n",
            readRegister(V3D_PM + PM_GRAFX), readRegister(V3D_ASB + ASB_V3D_M_CTRL),
            readRegister(V3D_ASB + ASB_V3D_S_CTRL));
    return 0;
}

static int identify(void)
{
    kprintf("[V3D] STEP 1 ident\n");
    experiment.identified = false;
    experiment.mmu_ready = false;
    experiment.scene_ready = false;
    if (prepare()) {
        return -1;
    }
    uint32_t state, rate;
    /*
        On the BCM2711 the device tree powers V3D from the power manager block (the graphics domain), not from a
        firmware domain, and this firmware rejects the domain request (seen on hardware: the reply does not carry
        the id). The request is tried and its failure is only logged; PM_GRAFX is shown before anything is touched.
    */
    if (property(GET_DOMAIN_STATE, V3D_DOMAIN, 0, &state) == 0 && state != 1) {
        (void)property(SET_DOMAIN_STATE, V3D_DOMAIN, 1, &state);
    }
    kprintf("[V3D] PM_GRAFX=%08x before reset\n", readRegister(V3D_PM + PM_GRAFX));
    if (clockState(1) || property(GET_CLOCK_RATE, V3D_CLOCK, 0, &rate) || rate < 1000000) {
        return fail("clock-rate");
    }
    kprintf("[V3D] POWER clock=5 rate=%u Hz; domain=11 optional, PM/ASB reset path\n", rate);
    if (resetBlock()) {
        return -1;
    }
    // Clock/reset/bridge checks precede hub/core access; firmware domain 11 is optional on this board.
    uint32_t hub0 = readRegister(V3D_MAP_BASE + HUB_IDENT0);
    uint32_t hub1 = readRegister(V3D_MAP_BASE + HUB_IDENT1);
    uint32_t hub2 = readRegister(V3D_MAP_BASE + HUB_IDENT2);
    uint32_t hub3 = readRegister(V3D_MAP_BASE + HUB_IDENT3);
    uint32_t core0 = readRegister(V3D_CORE + CTL_IDENT0);
    uint32_t core1 = readRegister(V3D_CORE + CTL_IDENT1);
    uint32_t core2 = readRegister(V3D_CORE + CTL_IDENT2);
    kprintf("[V3D] HUB IDENT0=%08x IDENT1=%08x IDENT2=%08x IDENT3=%08x\n", hub0, hub1, hub2, hub3);
    kprintf("[V3D] CORE IDENT0=%08x IDENT1=%08x IDENT2=%08x\n", core0, core1, core2);
    kprintf("[V3D] version=%u.%u revision=%u cores=%u MMU=%u slices=%u QPU/slice=%u\n",
            core0 >> 24, core1 & 15, (hub3 >> 8) & 255, (hub1 >> 8) & 15,
            (hub2 >> 8) & 1, (core1 >> 4) & 15, (core1 >> 8) & 15);
    // do not invent undocumented V3D 4.2 tile-buffer feature bit meanings from the VC4 PDF.
    kprintf("[V3D] tile-features CTL_IDENT2=%08x (raw); test=64x64 32bpp noMSAA\n", core2);
    if ((core0 >> 24) != 4 || (core1 & 15) != 2 || (hub1 & 15) != 4 ||
        ((hub1 >> 8) & 15) != 1 || !(hub2 & (1u << 8)) || (core0 & 0xffffff) != 0x443356) {
        return fail("not-v3d-4.2-single-core-mmu");
    }
    writeRegister(V3D_MAP_BASE + INT_MSK_SET, UINT32_MAX);
    writeRegister(V3D_CORE + INT_MSK_SET, UINT32_MAX);
    writeRegister(V3D_MAP_BASE + INT_CLR, UINT32_MAX);
    writeRegister(V3D_CORE + INT_CLR, UINT32_MAX);
    experiment.identified = true;
    kprintf("[V3D] PASS ident\n");
    return 0;
}

static void status(void)
{
    kprintf("[V3D] STATUS hub_irq=%08x core_irq=%08x ERR_STAT=%08x RFC=%08x\n",
            readRegister(V3D_MAP_BASE + INT_STS), readRegister(V3D_CORE + INT_STS),
            readRegister(V3D_CORE + ERR_STAT), readRegister(V3D_CORE + CLE_RFC));
    kprintf("[V3D] CT0 CS=%08x CA=%08x EA=%08x BFC=%08x\n",
            readRegister(V3D_CORE + CLE_CT0CS), readRegister(V3D_CORE + CLE_CT0CA),
            readRegister(V3D_CORE + CLE_CT0EA), readRegister(V3D_CORE + CLE_BFC));
    kprintf("[V3D] POOL BPCA=%08x BPCS=%08x BPOA=%08x BPOS=%08x QMA=%08x QMS=%08x QTS=%08x\n",
            readRegister(V3D_CORE + PTB_BPCA), readRegister(V3D_CORE + PTB_BPCS),
            readRegister(V3D_CORE + PTB_BPOA), readRegister(V3D_CORE + PTB_BPOS),
            readRegister(V3D_CORE + CLE_CT0QMA), readRegister(V3D_CORE + CLE_CT0QMS),
            readRegister(V3D_CORE + CLE_CT0QTS));
    kprintf("[V3D] CT1 CS=%08x CA=%08x EA=%08x RA=%08x LC=%08x PC=%08x\n",
            readRegister(V3D_CORE + CLE_CT1CS), readRegister(V3D_CORE + CLE_CT1CA),
            readRegister(V3D_CORE + CLE_CT1EA), readRegister(V3D_CORE + CLE_CT1RA),
            readRegister(V3D_CORE + CLE_CT1LC), readRegister(V3D_CORE + CLE_CT1PC));
    kprintf("[V3D] MMU CTL=%08x PT=%08x MMUC=%08x VIO_ADDR=%08x VIO_ID=%08x DEBUG=%08x\n",
            readRegister(V3D_MAP_BASE + MMU_CTL), readRegister(V3D_MAP_BASE + MMU_PT_PA_BASE),
            readRegister(V3D_MAP_BASE + MMUC_CONTROL), readRegister(V3D_MAP_BASE + MMU_VIO_ADDR),
            readRegister(V3D_MAP_BASE + MMU_VIO_ID), readRegister(V3D_MAP_BASE + MMU_DEBUG_INFO));
}

static int errors(void)
{
    return (readRegister(V3D_MAP_BASE + INT_STS) & 0x38) ||
           (readRegister(V3D_MAP_BASE + MMU_CTL) & MMU_ERRORS) ||
           (readRegister(V3D_CORE + INT_STS) & 0x3c) ||
           // preserve hardware observation: bit 12 is set on idle/reset and on a passing clear job.
           (readRegister(V3D_CORE + ERR_STAT) & ~(1u << 12));
}

static int allocate(uint8_t** pointer, unsigned bytes)
{
    if (!*pointer) {
        if (ppcHostFaults()) {
            return fail("host-fault-unprepared");
        }
        *pointer = tlsf_malloc_aligned(tlsf, bytes, V3D_PAGE_BYTES);
    }
    if (!*pointer) {
        kprintf("[V3D] ALLOC failed bytes=%u\n", bytes);
        return fail("heap-exhausted");
    }
    return 0;
}

static int physicalRange(uint8_t* pointer, unsigned bytes, uint64_t* base)
{
    *base = mmu_virt2phys((uintptr_t)pointer);
    if ((*base & 4095) || *base >= (UINT64_C(1) << 36) - bytes) {
        return fail("physical-range");
    }
    for (unsigned offset = 0; offset < bytes; offset += V3D_PAGE_BYTES) {
        if (mmu_virt2phys((uintptr_t)pointer + offset) != *base + offset) {
            return fail("physical-not-contiguous");
        }
    }
    return 0;
}

static int mapGpu(uint8_t* pointer, unsigned bytes, uint32_t gpu_va, int writable)
{
    for (unsigned offset = 0; offset < bytes; offset += V3D_PAGE_BYTES) {
        uint64_t physical = mmu_virt2phys((uintptr_t)pointer + offset);
        if (v3dEncodePte(experiment.page_table + ((gpu_va + offset) >> 12) * 4, physical, writable)) {
            return fail("pte-address");
        }
    }
    kprintf("[V3D] BUFFER VA=%08x PA=%08x%08x bytes=%u %s\n", gpu_va,
            (uint32_t)(mmu_virt2phys((uintptr_t)pointer) >> 32),
            (uint32_t)mmu_virt2phys((uintptr_t)pointer), bytes, writable ? "RW" : "RO");
    return 0;
}

static int programMmu(void)
{
    writeRegister(V3D_MAP_BASE + INT_CLR, UINT32_MAX);
    writeRegister(V3D_CORE + INT_CLR, UINT32_MAX);
    audioFlush((uintptr_t)experiment.page_table, V3D_PT_BYTES);
    audioFlush((uintptr_t)experiment.scratch, V3D_PAGE_BYTES);
    writeRegister(V3D_MAP_BASE + MMU_PT_PA_BASE, (uint32_t)(experiment.pt_phys >> 12));
    writeRegister(V3D_MAP_BASE + MMU_ILLEGAL_ADDR, (uint32_t)(experiment.scratch_phys >> 12) | (1u << 31));
    writeRegister(V3D_MAP_BASE + MMU_CTL, MMU_SETTINGS);
    writeRegister(V3D_MAP_BASE + MMUC_CONTROL, 1);
    if (waitBits(V3D_MAP_BASE + MMU_CTL, 1u << 7, 0, "mmu-preflush")) {
        return -1;
    }
    writeRegister(V3D_MAP_BASE + MMU_CTL, MMU_SETTINGS | (1u << 2));
    writeRegister(V3D_MAP_BASE + MMUC_CONTROL, 3);
    if (waitBits(V3D_MAP_BASE + MMU_CTL, 1u << 7, 0, "mmu-tlb") ||
        waitBits(V3D_MAP_BASE + MMUC_CONTROL, 1u << 2, 0, "mmuc-flush")) {
        return -1;
    }
    if (readRegister(V3D_MAP_BASE + MMU_PT_PA_BASE) != (uint32_t)(experiment.pt_phys >> 12) ||
        !(readRegister(V3D_MAP_BASE + MMU_CTL) & 1) ||
        !(readRegister(V3D_MAP_BASE + MMUC_CONTROL) & 1) || errors()) {
        return fail("mmu-readback");
    }
    experiment.mmu_ready = true;
    return 0;
}

static void recover(void)
{
    status();
    kprintf("[V3D] RECOVER resetting V3D; allocations retained\n");
    if (resetBlock()) {
        fail("recovery-failed-reboot");
        return;
    }
    // Step 1 will validate identification again; no automatic replay of any job.
    kprintf("[V3D] RECOVER reset complete; repeat 1,2,then failed step (or 0)\n");
}

static int setupMmu(void)
{
    kprintf("[V3D] STEP 2 mmu\n");
    if (!experiment.identified || experiment.reset_failed) {
        return fail("run-ident-first");
    }
    experiment.mmu_ready = false;
    experiment.scene_ready = false;
    if (allocate(&experiment.page_table, V3D_PT_BYTES) || allocate(&experiment.scratch, V3D_PAGE_BYTES) ||
        allocate(&experiment.rcl, V3D_PAGE_BYTES) || allocate(&experiment.tile, V3D_PAGE_BYTES) ||
        allocate(&experiment.target, TARGET_ALLOCATION) || allocate(&experiment.draw, V3D_DRAW_BYTES) ||
        allocate(&experiment.tile_state, V3D_PAGE_BYTES) || allocate(&experiment.tile_pool, V3D_POOL_BYTES)) {
        return -1;
    }
    if (physicalRange(experiment.page_table, V3D_PT_BYTES, &experiment.pt_phys) ||
        physicalRange(experiment.scratch, V3D_PAGE_BYTES, &experiment.scratch_phys)) {
        return -1;
    }
    // No commands are outstanding. Invalidate previous translations before rebuilding the table.
    writeRegister(V3D_MAP_BASE + MMU_CTL, 0);
    memset(experiment.page_table, 0, V3D_PT_BYTES);
    memset(experiment.scratch, 0, V3D_PAGE_BYTES);
    if (mapGpu(experiment.rcl, V3D_PAGE_BYTES, RCL_VA, 0) ||
        mapGpu(experiment.tile, V3D_PAGE_BYTES, TILE_VA, 0) ||
        mapGpu(experiment.target, TARGET_ALLOCATION, TARGET_VA - GUARD_BYTES, 1) ||
        mapGpu(experiment.draw, V3D_DRAW_BYTES, DRAW_VA, 0) ||
        mapGpu(experiment.tile_state, V3D_PAGE_BYTES, TSDA_VA, 1) ||
        mapGpu(experiment.tile_pool, V3D_POOL_BYTES, POOL_VA, 1)) {
        return -1;
    }
    kprintf("[V3D] PT PA=%08x%08x bytes=%u scratch=%08x%08x\n",
            (uint32_t)(experiment.pt_phys >> 32), (uint32_t)experiment.pt_phys, V3D_PT_BYTES,
            (uint32_t)(experiment.scratch_phys >> 32), (uint32_t)experiment.scratch_phys);
    if (programMmu()) {
        recover();
        return -1;
    }
    status();
    kprintf("[V3D] PASS mmu\n");
    return 0;
}

static int clearImage(void)
{
    kprintf("[V3D] STEP 3 clear\n");
    if (!experiment.identified || !experiment.mmu_ready || experiment.reset_failed) {
        return fail("run-mmu-first");
    }
    struct V3dClearLists sizes;
    memset(experiment.rcl, 0, V3D_PAGE_BYTES); // 256-byte CLE read-ahead stays in our mapped allocation.
    memset(experiment.tile, 0, V3D_PAGE_BYTES);
    memset(experiment.target, 0xa5, TARGET_ALLOCATION);
    memset(experiment.target + GUARD_BYTES, 0xcd, V3D_IMAGE_BYTES);
    if (v3dEncodeClear(experiment.rcl, V3D_PAGE_BYTES, experiment.tile, V3D_PAGE_BYTES,
                       TILE_VA, TARGET_VA, V3D_CLEAR_COLOR, &sizes)) {
        return fail("encode-clear");
    }
    audioFlush((uintptr_t)experiment.rcl, V3D_PAGE_BYTES);
    audioFlush((uintptr_t)experiment.tile, V3D_PAGE_BYTES);
    audioFlush((uintptr_t)experiment.target, TARGET_ALLOCATION);
    writeRegister(V3D_CORE + CTL_L2TFLSTA, 0);
    writeRegister(V3D_CORE + CTL_L2TFLEND, UINT32_MAX);
    if (waitBits(V3D_CORE + CTL_L2TCACTL, 1, 0, "l2t-before")) {
        recover();
        return -1;
    }
    writeRegister(V3D_CORE + CTL_L2TCACTL, 1); // FLM=0 flush, L2TFLS=1.
    writeRegister(V3D_CORE + CTL_SLCACTL, 0x0f0f0f0f);
    if (waitBits(V3D_CORE + CTL_L2TCACTL, 1, 0, "l2t-flush")) {
        recover();
        return -1;
    }
    writeRegister(V3D_MAP_BASE + INT_CLR, UINT32_MAX);
    writeRegister(V3D_CORE + INT_CLR, UINT32_MAX);
    if ((readRegister(V3D_CORE + INT_STS) & 1) || errors()) {
        fail("stale-status");
        recover();
        return -1;
    }
    uint32_t previous_rfc = readRegister(V3D_CORE + CLE_RFC) & 255;
    kprintf("[V3D] SUBMIT RCL=%08x..%08x bytes=%u tile=%08x bytes=%u target=%08x RGBA=12,34,56,ff\n",
            RCL_VA, RCL_VA + (uint32_t)sizes.rcl_bytes, (uint32_t)sizes.rcl_bytes,
            TILE_VA, (uint32_t)sizes.tile_bytes, TARGET_VA);
    const uint64_t end = deadline(RENDER_TIMEOUT_US);
    writeRegister(V3D_CORE + CLE_CT1QBA, RCL_VA);
    writeRegister(V3D_CORE + CLE_CT1QEA, RCL_VA + (uint32_t)sizes.rcl_bytes);
    while (!(readRegister(V3D_CORE + INT_STS) & 1)) {
        if (errors() || ticks() >= end) {
            fail(ticks() >= end ? "render-timeout" : "render-error");
            recover();
            return -1;
        }
    }
    if (errors() || (readRegister(V3D_CORE + CLE_RFC) & 255) != ((previous_rfc + 1) & 255)) {
        fail("render-completion");
        recover();
        return -1;
    }
    status();
    barrier();
    audioInvalidate((uintptr_t)experiment.target, TARGET_ALLOCATION); // DC IVAC: never clean stale pixels.
    unsigned mismatches = 0, guards = 0;
    for (unsigned i = 0; i < V3D_IMAGE_BYTES / 4; i++) {
        uint32_t got = v3dLoadLe32(experiment.target + GUARD_BYTES + i * 4);
        if (got != V3D_CLEAR_COLOR) {
            if (mismatches < 8) {
                kprintf("[V3D] PIXEL x=%u y=%u got=%08x expected=%08x\n", i % 64, i / 64, got, V3D_CLEAR_COLOR);
            }
            mismatches++;
        }
    }
    for (unsigned i = 0; i < GUARD_BYTES; i++) {
        if (experiment.target[i] != 0xa5 || experiment.target[GUARD_BYTES + V3D_IMAGE_BYTES + i] != 0xa5) {
            if (guards < 8) {
                kprintf("[V3D] GUARD offset=%u before=%02x after=%02x expected=a5\n", i,
                        experiment.target[i], experiment.target[GUARD_BYTES + V3D_IMAGE_BYTES + i]);
            }
            guards++;
        }
    }
    if (mismatches || guards) {
        kprintf("[V3D] VERIFY pixels_bad=%u guard_offsets_bad=%u\n", mismatches, guards);
        fail("verify");
        recover();
        return -1;
    }
    kprintf("[V3D] PASS clear pixels=4096 guards=8192 color=ff563412\n");
    return 0;
}

// Stage 2 deliberately uses separate, serialized CT0 then CT1 jobs. No semaphore/IRQ dependency.
static int prepareTriangleJob(void)
{
    writeRegister(V3D_CORE + CTL_L2TFLSTA, 0);
    writeRegister(V3D_CORE + CTL_L2TFLEND, UINT32_MAX);
    if (waitBits(V3D_CORE + CTL_L2TCACTL, 1, 0, "triangle-l2t-before")) {
        return -1;
    }
    writeRegister(V3D_CORE + CTL_L2TCACTL, 1);
    writeRegister(V3D_CORE + CTL_SLCACTL, 0x0f0f0f0f);
    if (waitBits(V3D_CORE + CTL_L2TCACTL, 1, 0, "triangle-l2t-flush")) {
        return -1;
    }
    writeRegister(V3D_MAP_BASE + INT_CLR, UINT32_MAX);
    writeRegister(V3D_CORE + INT_CLR, UINT32_MAX);
    return ((readRegister(V3D_CORE + INT_STS) & 3) || errors()) ? fail("triangle-stale-status") : 0;
}

static int waitTriangleJob(int binning, uint32_t previous_count)
{
    const uint32_t done = binning ? 2 : 1;
    const uint64_t end = deadline(RENDER_TIMEOUT_US);
    for (;;) {
        uint32_t irq = readRegister(V3D_CORE + INT_STS);
        if (irq & 4) {
            return fail("bin-out-of-memory"); // no dynamic overflow refill; stage2 has 64 KiB, stage3 has 2 MiB.
        }
        if (errors()) {
            return fail(binning ? "bin-error" : "triangle-render-error");
        }
        if (irq & done) {
            uint32_t count = readRegister(V3D_CORE + (binning ? CLE_BFC : CLE_RFC)) & 255;
            return count == ((previous_count + 1) & 255) ? 0 :
                   fail(binning ? "bin-completion" : "triangle-render-completion");
        }
        if (ticks() >= end) {
            return fail(binning ? "bin-timeout" : "triangle-render-timeout");
        }
    }
}

static int triangleImage(void)
{
    kprintf("[V3D] STEP 4 triangle\n");
    if (!experiment.identified || !experiment.mmu_ready || experiment.reset_failed) {
        return fail("run-mmu-first");
    }
    struct V3dTriangleLists sizes;
    memset(experiment.rcl, 0, V3D_PAGE_BYTES);
    memset(experiment.tile, 0, V3D_PAGE_BYTES);
    memset(experiment.tile_pool, 0, V3D_POOL_BYTES);
    memset(experiment.tile_state, 0, V3D_PAGE_BYTES);
    memset(experiment.target, 0xa5, TARGET_ALLOCATION);
    memset(experiment.target + GUARD_BYTES, 0xcd, V3D_IMAGE_BYTES);
    if (v3dEncodeTriangle(experiment.draw, V3D_DRAW_BYTES, experiment.rcl, V3D_PAGE_BYTES,
                          experiment.tile, V3D_PAGE_BYTES, DRAW_VA, TILE_VA, POOL_VA, TARGET_VA, &sizes)) {
        fail("encode-triangle");
        recover();
        return -1;
    }
    audioFlush((uintptr_t)experiment.draw, V3D_DRAW_BYTES);
    audioFlush((uintptr_t)experiment.rcl, V3D_PAGE_BYTES);
    audioFlush((uintptr_t)experiment.tile, V3D_PAGE_BYTES);
    audioFlush((uintptr_t)experiment.tile_pool, V3D_POOL_BYTES);
    audioFlush((uintptr_t)experiment.tile_state, V3D_PAGE_BYTES);
    audioFlush((uintptr_t)experiment.target, TARGET_ALLOCATION);
    if (prepareTriangleJob()) {
        recover();
        return -1;
    }
    uint32_t bfc = readRegister(V3D_CORE + CLE_BFC) & 255;
    kprintf("[V3D] BIN BCL=%08x..%08x bytes=%u pool=%08x bytes=%u TSDA=%08x\n",
            DRAW_VA, DRAW_VA + (uint32_t)sizes.bcl_bytes, (uint32_t)sizes.bcl_bytes,
            POOL_VA, V3D_POOL_BYTES, TSDA_VA);
    kprintf("[V3D] SHADERS record=%08x CS=%08x VS=%08x FS=%08x vertices=3 clip-w=1\n",
            DRAW_VA + V3D_RECORD_OFFSET, DRAW_VA + V3D_CS_OFFSET,
            DRAW_VA + V3D_VS_OFFSET, DRAW_VA + V3D_FS_OFFSET);
    writeRegister(V3D_CORE + PTB_BPOA, 0);
    writeRegister(V3D_CORE + PTB_BPOS, 0);
    writeRegister(V3D_CORE + CLE_CT0QMA, POOL_VA);
    writeRegister(V3D_CORE + CLE_CT0QMS, V3D_POOL_BYTES);
    writeRegister(V3D_CORE + CLE_CT0QTS, TSDA_VA | 2);
    writeRegister(V3D_CORE + CLE_CT0QBA, DRAW_VA);
    writeRegister(V3D_CORE + CLE_CT0QEA, DRAW_VA + (uint32_t)sizes.bcl_bytes);
    if (waitTriangleJob(1, bfc)) {
        recover();
        return -1;
    }
    status();
    kprintf("[V3D] PASS bin\n");
    if (prepareTriangleJob()) {
        recover();
        return -1;
    }
    uint32_t rfc = readRegister(V3D_CORE + CLE_RFC) & 255;
    kprintf("[V3D] TRIANGLE RCL=%08x..%08x bytes=%u tile=%08x bytes=%u target=%08x\n",
            RCL_VA, RCL_VA + (uint32_t)sizes.render.rcl_bytes, (uint32_t)sizes.render.rcl_bytes,
            TILE_VA, (uint32_t)sizes.render.tile_bytes, TARGET_VA);
    writeRegister(V3D_CORE + CLE_CT1QBA, RCL_VA);
    writeRegister(V3D_CORE + CLE_CT1QEA, RCL_VA + (uint32_t)sizes.render.rcl_bytes);
    if (waitTriangleJob(0, rfc)) {
        recover();
        return -1;
    }
    status();
    audioInvalidate((uintptr_t)experiment.target, TARGET_ALLOCATION);
    unsigned covered = 0, inside = 0, outside = 0, bad = 0, guards = 0;
    for (unsigned y = 0; y < 64; y++) {
        for (unsigned x = 0; x < 64; x++) {
            uint32_t color = v3dLoadLe32(experiment.target + GUARD_BYTES + 4 * (y * 64 + x));
            int region = v3dTriangleRegion(x, y);
            covered += color == V3D_TRIANGLE_COLOR;
            inside += region > 0;
            outside += region < 0;
            if ((color != V3D_TRIANGLE_COLOR && color != V3D_CLEAR_COLOR) ||
                (region > 0 && color != V3D_TRIANGLE_COLOR) || (region < 0 && color != V3D_CLEAR_COLOR)) {
                if (bad < 8) {
                    kprintf("[V3D] TRIANGLE PIXEL x=%u y=%u got=%08x region=%d\n", x, y, color, region);
                }
                bad++;
            }
        }
    }
    for (unsigned i = 0; i < GUARD_BYTES; i++) {
        if (experiment.target[i] != 0xa5 || experiment.target[GUARD_BYTES + V3D_IMAGE_BYTES + i] != 0xa5) {
            if (guards < 8) {
                kprintf("[V3D] GUARD offset=%u before=%02x after=%02x expected=a5\n", i,
                        experiment.target[i], experiment.target[GUARD_BYTES + V3D_IMAGE_BYTES + i]);
            }
            guards++;
        }
    }
    kprintf("[V3D] COVERAGE color_pixels=%u inside_checked=%u outside_checked=%u bad=%u guard_offsets_bad=%u\n",
            covered, inside, outside, bad, guards);
    if (bad || guards || covered < 1100 || covered > 1200) {
        fail("triangle-verify");
        recover();
        return -1;
    }
    kprintf("[V3D] PASS triangle color=ff0000ff clear=ff563412 guards=8192\n");
    return 0;
}

// stage 3 owns additional mappings, never the framebuffer or guest pages.
enum {
    SCENE_TARGET_VA = 0x401000, SCENE_DRAW_VA = 0x600000, SCENE_STATE_VA = 0x620000,
    SCENE_POOL_VA = 0x800000, SCENE_TEXTURE_VA = 0xa00000,
    SCENE_TARGET_BYTES = V3D_SCENE_IMAGE_BYTES + 2 * GUARD_BYTES
};

static int prepareScene(void)
{
    if (!experiment.identified || !experiment.mmu_ready || experiment.reset_failed) {
        return fail("run-mmu-first");
    }
    if (experiment.scene_ready) {
        return 0;
    }
    if (allocate(&experiment.scene_draw, V3D_SCENE_BYTES) ||
        allocate(&experiment.scene_target, SCENE_TARGET_BYTES) ||
        allocate(&experiment.scene_state, V3D_SCENE_STATE_BYTES) ||
        allocate(&experiment.scene_pool, V3D_SCENE_POOL_BYTES) ||
        allocate(&experiment.scene_texture, V3D_TEXTURE_BYTES)) {
        return -1;
    }
    // No job outstanding; extend our existing page table, never map unrelated ARM memory.
    writeRegister(V3D_MAP_BASE + MMU_CTL, 0);
    if (mapGpu(experiment.scene_draw, V3D_SCENE_BYTES, SCENE_DRAW_VA, 0) ||
        mapGpu(experiment.scene_target, SCENE_TARGET_BYTES, SCENE_TARGET_VA - GUARD_BYTES, 1) ||
        mapGpu(experiment.scene_state, V3D_SCENE_STATE_BYTES, SCENE_STATE_VA, 1) ||
        mapGpu(experiment.scene_pool, V3D_SCENE_POOL_BYTES, SCENE_POOL_VA, 1) ||
        mapGpu(experiment.scene_texture, V3D_TEXTURE_BYTES, SCENE_TEXTURE_VA, 0)) {
        recover();
        return -1;
    }
    memset(experiment.scene_state, 0, V3D_SCENE_STATE_BYTES);
    memset(experiment.scene_pool, 0, V3D_SCENE_POOL_BYTES);
    v3dTexture64(experiment.scene_texture);
    audioFlush((uintptr_t)experiment.scene_state, V3D_SCENE_STATE_BYTES);
    audioFlush((uintptr_t)experiment.scene_pool, V3D_SCENE_POOL_BYTES);
    audioFlush((uintptr_t)experiment.scene_texture, V3D_TEXTURE_BYTES);
    if (programMmu()) {
        recover();
        return -1;
    }
    experiment.scene_ready = true;
    kprintf("[V3D] SCENE 640x480 tiles=10x8 Z24 transient pool=2097152 TSDA=20480 texture=UIF64 no-XOR\n");
    return 0;
}

struct SceneTime { uint64_t build, bin, render, total; };

static int submitScene(const struct V3dScene* scene, struct SceneTime* timing)
{
    const struct V3dSceneAddress address = {
        SCENE_DRAW_VA, TILE_VA, SCENE_POOL_VA, SCENE_TARGET_VA, SCENE_TEXTURE_VA
    };
    struct V3dTriangleLists lists;
    uint64_t start = ticks();
    if (v3dEncodeScene(experiment.scene_draw, V3D_SCENE_BYTES, experiment.rcl, V3D_PAGE_BYTES,
                       experiment.tile, V3D_PAGE_BYTES, &address, scene, &lists)) {
        fail("encode-scene");
        recover();
        return -1;
    }
    timing->build = ticks() - start;
    audioFlush((uintptr_t)experiment.scene_draw, V3D_SCENE_BYTES);
    audioFlush((uintptr_t)experiment.rcl, V3D_PAGE_BYTES);
    audioFlush((uintptr_t)experiment.tile, V3D_PAGE_BYTES);
    // Same cache policy for first and steady-state frames: include it in total, never hide it in FPS.
    if (prepareTriangleJob()) {
        recover();
        return -1;
    }
    uint32_t bfc = readRegister(V3D_CORE + CLE_BFC) & 255;
    writeRegister(V3D_CORE + PTB_BPOA, 0);
    writeRegister(V3D_CORE + PTB_BPOS, 0);
    writeRegister(V3D_CORE + CLE_CT0QMA, SCENE_POOL_VA);
    writeRegister(V3D_CORE + CLE_CT0QMS, V3D_SCENE_POOL_BYTES);
    writeRegister(V3D_CORE + CLE_CT0QTS, SCENE_STATE_VA | 2);
    uint64_t bin_start = ticks();
    writeRegister(V3D_CORE + CLE_CT0QBA, SCENE_DRAW_VA);
    writeRegister(V3D_CORE + CLE_CT0QEA, SCENE_DRAW_VA + lists.bcl_bytes);
    if (waitTriangleJob(1, bfc)) {
        recover();
        return -1;
    }
    timing->bin = ticks() - bin_start;
    if (prepareTriangleJob()) {
        recover();
        return -1;
    }
    uint32_t rfc = readRegister(V3D_CORE + CLE_RFC) & 255;
    uint64_t render_start = ticks();
    writeRegister(V3D_CORE + CLE_CT1QBA, RCL_VA);
    writeRegister(V3D_CORE + CLE_CT1QEA, RCL_VA + lists.render.rcl_bytes);
    if (waitTriangleJob(0, rfc)) {
        recover();
        return -1;
    }
    timing->render = ticks() - render_start;
    timing->total = ticks() - start;
    return 0;
}

static void initializeSceneTarget(const struct V3dScene* scene)
{
    // Also guard the unused tail of the allocation when the store is RGB565 (half the RGBA size).
    memset(experiment.scene_target, 0xa5, SCENE_TARGET_BYTES);
    memset(experiment.scene_target + GUARD_BYTES, 0xcd, 640 * 480 * v3dScenePixelsBytes(scene));
    audioFlush((uintptr_t)experiment.scene_target, SCENE_TARGET_BYTES);
}

static int verifyScene(const struct V3dScene* scene)
{
    audioInvalidate((uintptr_t)experiment.scene_target, SCENE_TARGET_BYTES);
    unsigned bytes = v3dScenePixelsBytes(scene), bad = 0, checked = 0, changed = 0;
    // Interior probes span tiles and cover negative/positive texture coordinates at texel centres.
    // For texture, a second perspective pass explicitly tests varying W; filter oracle is rational.
    for (unsigned i = 0; i < 16; i++) {
        unsigned x, y;
        if (scene->kind == V3D_SCENE_TEXTURE && i < 10) {
            x = 68 + (i % 5) * 23;
            y = 69 + (i / 5) * 19;
        } else if (i < 10) {
            x = 96 + (i % 5) * 64;
            y = 96 + (i / 5) * 120;
        } else {
            x = i & 1 ? 639 : 0;
            y = i == 15 ? 479 : (i - 10) * 95;
        }
        uint8_t expected[4], actual[4];
        if (!v3dSceneReference(scene, x, y, expected)) {
            continue;
        }
        v3dSceneReadPixel(scene, experiment.scene_target + GUARD_BYTES + (640 * y + x) * bytes, actual);
        checked++;
        for (unsigned c = 0; c < (bytes == 2 ? 3u : 4u); c++) {
            int difference = (int)actual[c] - expected[c];
            unsigned tolerance = bytes == 2 ? (c == 1 ? 5 : 8) : 4;
            if (difference < -(int)tolerance || difference > (int)tolerance) {
                if (bad < 8) {
                    kprintf("[V3D] SCENE PIXEL x=%u y=%u channel=%u got=%u expected=%u tolerance=%u\n",
                            x, y, c, actual[c], expected[c], tolerance);
                }
                bad++;
            }
        }
    }
    // An untouched or clear-only target cannot pass just because a few probes happen to be outside.
    uint8_t clear[4];
    const struct V3dScene outside = { V3D_SCENE_BLEND, scene->format, 0, 0, 0, 0, 0, 0 };
    v3dSceneReference(&outside, 0, 0, clear);
    for (unsigned i = 0; i < 640 * 480; i++) {
        uint8_t actual[4];
        v3dSceneReadPixel(scene, experiment.scene_target + GUARD_BYTES + i * bytes, actual);
        if ((int)actual[0] - clear[0] > 12 || (int)clear[0] - actual[0] > 12 ||
            (int)actual[1] - clear[1] > 12 || (int)clear[1] - actual[1] > 12) {
            changed++;
        }
    }
    // reserve a full last tile row. Mesa warns stores can touch tiled padding.
    // Observe row480..511 without treating an in-allocation padding write as corruption.
    unsigned padding = 0;
    for (unsigned i = GUARD_BYTES + 640 * 480 * bytes; i < GUARD_BYTES + 640 * 512 * bytes; i++) {
        padding += experiment.scene_target[i] != 0xa5;
    }
    unsigned guards = 0, end = GUARD_BYTES + 640 * 512 * bytes;
    for (unsigned i = 0; i < SCENE_TARGET_BYTES; i++) {
        if ((i < GUARD_BYTES || i >= end) && experiment.scene_target[i] != 0xa5) {
            if (guards < 8) {
                kprintf("[V3D] SCENE GUARD offset=%u got=%02x expected=a5\n", i, experiment.scene_target[i]);
            }
            guards++;
        }
    }
    kprintf("[V3D] SCENE VERIFY probes=%u changed=%u bad=%u guards_bad=%u padding_bytes_changed=%u\n",
            checked, changed, bad, guards, padding);
    if (bad || guards || checked < 12 || changed < 1000) {
        fail("scene-verify");
        recover();
        return -1;
    }
    return 0;
}

static void printSceneTime(const char* label, const struct SceneTime* time, unsigned frames)
{
    uint64_t frequency = experiment.frequency;
    unsigned build_us = time->build * 1000000 / frequency / frames;
    unsigned bin_us = time->bin * 1000000 / frequency / frames;
    unsigned render_us = time->render * 1000000 / frequency / frames;
    unsigned total_us = time->total * 1000000 / frequency / frames;
    unsigned other_us = (time->total - time->build - time->bin - time->render) * 1000000 / frequency / frames;
    unsigned fps_milli = time->total ? (uint64_t)frames * frequency * 1000 / time->total : 0;
    kprintf("[V3D] TIMING %s frames=%u triangles=400 build_us=%u bin_us=%u render_us=%u other_us=%u total_us=%u fps=%u.%03u\n",
            label, frames, build_us, bin_us, render_us, other_us, total_us, fps_milli / 1000, fps_milli % 1000);
}

static int sceneBenchmark(void)
{
    struct V3dScene scene = { V3D_SCENE_BENCH, V3D_SCENE_BGRA, 0, 0, 0, 1, 0, 0 };
    struct SceneTime cold, warm = { 0, 0, 0, 0 };
    // A real reset/MMU reprogram makes "cold" precise. No fabricated performance estimate.
    if (resetBlock()) {
        recover();
        return -1;
    }
    // Same chip was identified by step1; reset does not change it. Allocations/PTEs are retained.
    experiment.identified = true;
    writeRegister(V3D_MAP_BASE + INT_MSK_SET, UINT32_MAX);
    writeRegister(V3D_CORE + INT_MSK_SET, UINT32_MAX);
    if (programMmu()) {
        recover();
        return -1;
    }
    experiment.scene_ready = true;
    uint32_t clock_before = 0, clock_after = 0;
    if (property(GET_CLOCK_RATE, V3D_CLOCK, 0, &clock_before)) {
        return fail("benchmark-clock");
    }
    initializeSceneTarget(&scene);
    if (submitScene(&scene, &cold) || verifyScene(&scene)) {
        return -1;
    }
    printSceneTime("cold-after-reset", &cold, 1);
    uint64_t minimum = UINT64_MAX, maximum = 0;
    uint64_t warm_start = ticks();
    for (unsigned frame = 0; frame < 100; frame++) {
        struct SceneTime measured;
        if (submitScene(&scene, &measured)) {
            kprintf("[V3D] BENCH aborted frame=%u; no FPS result for incomplete run\n", frame);
            return -1;
        }
        warm.build += measured.build;
        warm.bin += measured.bin;
        warm.render += measured.render;
        if (measured.total < minimum) {
            minimum = measured.total;
        }
        if (measured.total > maximum) {
            maximum = measured.total;
        }
    }
    warm.total = ticks() - warm_start; // Wall time includes loop/statistics overhead.
    if (verifyScene(&scene)) {
        return -1;
    }
    if (property(GET_CLOCK_RATE, V3D_CLOCK, 0, &clock_after)) {
        return fail("benchmark-clock");
    }
    kprintf("[V3D] BENCH clock_hz before=%u after=%u; no thermal telemetry\n", clock_before, clock_after);
    printSceneTime("warm", &warm, 100);
    kprintf("[V3D] TIMING warm min_us=%u max_us=%u timer_hz=%u; includes cache/submit/poll; excludes readback/log/init\n",
            (unsigned)(minimum * 1000000 / experiment.frequency),
            (unsigned)(maximum * 1000000 / experiment.frequency), (unsigned)experiment.frequency);
    kprintf("[V3D] PASS benchmark; compare measured total FPS with software reference 6.3 FPS (workload differs)\n");
    return 0;
}

static int sceneStep(unsigned step)
{
    kprintf("[V3D] STEP %u %s\n", step, step == 5 ? "depth-gouraud" : step == 6 ? "texture" :
            step == 7 ? "blend-formats" : "benchmark");
    if (prepareScene()) {
        return -1;
    }
    if (step == 8) {
        return sceneBenchmark();
    }
    unsigned count = step == 7 ? 4 : 8;
    for (unsigned test = 0; test < count; test++) {
        struct V3dScene scene = { 0 };
        scene.kind = step == 5 ? V3D_SCENE_DEPTH : step == 6 ? V3D_SCENE_TEXTURE : V3D_SCENE_BLEND;
        if (step == 5) {
            scene.reverse = test & 1;
            scene.lequal = (test >> 1) & 1;
            scene.equal_depth = test >> 2;
        } else if (step == 6) {
            scene.linear = test & 1;
            scene.clamp = (test >> 1) & 1;
            scene.perspective = test >> 2;
        } else {
            scene.format = test;
        }
        initializeSceneTarget(&scene);
        struct SceneTime timing;
        kprintf("[V3D] CASE step=%u test=%u format=%u reverse=%u lequal=%u equalZ=%u linear=%u clamp=%u perspective=%u\n",
                step, test, scene.format, scene.reverse, scene.lequal, scene.equal_depth,
                scene.linear, scene.clamp, scene.perspective);
        if (submitScene(&scene, &timing) || verifyScene(&scene)) {
            return -1;
        }
        kprintf("[V3D] PASS case step=%u test=%u\n", step, test);
    }
    kprintf("[V3D] PASS stage3 step=%u cases=%u\n", step, count);
    return 0;
}


struct V3dGuestIo v3d_guest_io;

#include "v3d_direct.h"
static uint64_t directPhysical(uintptr_t pointer) { return mmu_virt2phys(pointer); }
static int directTlb(void)
{
    audioFlush((uintptr_t)experiment.page_table + (V3D_DIRECT_VA/4096)*4,
                    v3d_guest_io.direct_count*4);
    if (waitBits(V3D_MAP_BASE + MMU_CTL, 1u << 7, 0, "direct-preflush")) { return -1; }
    writeRegister(V3D_MAP_BASE + MMU_CTL, MMU_SETTINGS | (1u << 2));
    writeRegister(V3D_MAP_BASE + MMUC_CONTROL, 3);
    return waitBits(V3D_MAP_BASE + MMU_CTL, 1u << 7, 0, "direct-tlb") ||
           waitBits(V3D_MAP_BASE + MMUC_CONTROL, 1u << 2, 0, "direct-mmuc");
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

#if USER_HOST
/* For the user host (aarch64/user_host.c): the GPU as after power-on, its registers mapped. The backend below
   resets it again at its first call after a program of the host and makes its own set-up anew. */
int raspi_v3d_reset(void)
{
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(experiment.frequency));
    if (prepare() || resetBlock())
        return -1;
    /* The host polls: no interrupt of the GPU may reach the Pi (seen: the PPC got no turn after the first job) */
    writeRegister(V3D_MAP_BASE + INT_MSK_SET, UINT32_MAX);
    writeRegister(V3D_CORE + INT_MSK_SET, UINT32_MAX);
    return 0;
}
#endif

void v3dGuestService(void)
{
    unsigned expected = 1;
    if (!__atomic_compare_exchange_n(&v3d_guest_io.request, &expected, 2, 0,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) { return; }
    unsigned perf_previous=audioPerfEnter(AP_V3D);
    unsigned result = RTG3D_GPU_ERROR, direct_mapped = 0;
    v3d_guest_io.bin_ticks = v3d_guest_io.render_ticks = 0;
#if USER_HOST
    {   /* One user of the GPU at a time (see user_host.c). While a program of the host has it, a batch is dropped:
           nothing goes to the GPU. The set-up (op 1) is refused, the caller has no backend then. */
        extern volatile int user_gpu_taken, user_gpu_other, user_gpu_lost;

        __atomic_store_n(&user_gpu_other, 1, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&user_gpu_taken, __ATOMIC_SEQ_CST)) {
            if (v3d_guest_io.op != 1) result = RTG3D_OK;
            goto done;
        }
        if (__atomic_exchange_n(&user_gpu_lost, 0, __ATOMIC_SEQ_CST)) {
            experiment.mmu_ready = false;       /* the calls below program the GPU's memory tables again */
            if (resetBlock()) goto done;
            kprintf("[V3D] reset after a program of the user host\n");
        }
    }
#endif
    if (__atomic_load_n(&v3d_guest_io.abandoned, __ATOMIC_ACQUIRE)) { goto done; }
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(experiment.frequency));
    v3d_guest_io.frequency = experiment.frequency;
    if (v3d_guest_io.op == 1) {
        if (!experiment.frequency || identify() || setupMmu()) { goto done; }
        if (allocate(&v3d_guest_io.arena, V3D_GUEST_BYTES) ||
            allocate(&v3d_guest_io.cpu, (v3d_guest_io.cpu_bytes + 4095) & ~4095u)) {
            result = RTG3D_NO_MEMORY;
            goto done;
        }
        memset(v3d_guest_io.arena, 0, V3D_GUEST_BYTES);
        audioFlush((uintptr_t)v3d_guest_io.arena, V3D_GUEST_BYTES);
        if (mapGpu(v3d_guest_io.arena, V3D_GUEST_BYTES, V3D_GUEST_VA, 1) || programMmu()) { goto fault; }
        kprintf("[V3D] BACKEND ready owner=housekeeper private_arena=%u depth=D32F\n", V3D_GUEST_BYTES);
    } else if (v3d_guest_io.op == 4) {
        v3dStencilIo(&v3d_guest_io, guestDepthCache);
    } else if (v3d_guest_io.op == 3) {
        v3dClearDepth(&v3d_guest_io, guestDepthCache);
    } else {
        if (!experiment.mmu_ready) {
            if (identify() || programMmu()) { goto fault; }
        }
        uint8_t* a = v3d_guest_io.arena;
        if (v3d_guest_io.direct_count) {
            if (__atomic_load_n(&v3d_guest_io.abandoned, __ATOMIC_ACQUIRE)) { goto done; }
            if (v3dDirectPtes(experiment.page_table, &v3d_guest_io, directPhysical, 1)) { goto fault; }
            direct_mapped = 1;
            if (directTlb()) { goto fault; }
            v3dDirectCache(&v3d_guest_io, guestDepthCache, 1);
        } else { guestColorCache(0); }
        // CPU clear fences already cleaned their depth writes. Never clean stale ARM lines over GPU Z.
        audioFlush((uintptr_t)a + G_BCL, v3d_guest_io.bcl_bytes);
        audioFlush((uintptr_t)a + G_RCL, v3d_guest_io.rcl_bytes);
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
            unsigned bfc = readRegister(V3D_CORE + CLE_BFC) & 255;
            writeRegister(V3D_CORE + PTB_BPOA, 0);
            writeRegister(V3D_CORE + PTB_BPOS, 0);
            writeRegister(V3D_CORE + CLE_CT0QMA, V3D_GUEST_VA + G_POOL);
            writeRegister(V3D_CORE + CLE_CT0QMS, 2 * 1024 * 1024);
            writeRegister(V3D_CORE + CLE_CT0QTS, (V3D_GUEST_VA + G_TSDA) | 2);
            uint64_t start = ticks();
            writeRegister(V3D_CORE + CLE_CT0QBA, V3D_GUEST_VA + G_BCL);
            writeRegister(V3D_CORE + CLE_CT0QEA, V3D_GUEST_VA + G_BCL + v3d_guest_io.bcl_bytes);
            if (waitTriangleJob(1, bfc)) { goto fault; }
            v3d_guest_io.bin_ticks = ticks() - start;
            if (prepareTriangleJob()) { goto fault; }
        }
        if (__atomic_load_n(&v3d_guest_io.abandoned, __ATOMIC_ACQUIRE)) { goto fault; }
        unsigned rfc = readRegister(V3D_CORE + CLE_RFC) & 255;
        uint64_t start = ticks();
        writeRegister(V3D_CORE + CLE_CT1QBA, V3D_GUEST_VA + G_RCL);
        writeRegister(V3D_CORE + CLE_CT1QEA, V3D_GUEST_VA + G_RCL + v3d_guest_io.rcl_bytes);
        if (waitTriangleJob(0, rfc)) { goto fault; }
        v3d_guest_io.render_ticks = ticks() - start;
        if (direct_mapped) {
            v3dDirectCache(&v3d_guest_io, guestDepthCache, 0);
            v3dDirectPtes(experiment.page_table, &v3d_guest_io, directPhysical, 0);
            direct_mapped = 0;
            if (directTlb()) { goto fault; }
        } else { guestColorCache(1); }
    }
    result = RTG3D_OK;
    goto done;
fault:
    recover();
    if (direct_mapped) {
        // Reset stops CT0/CT1 before removing the lease. Never replay a failed direct draw.
        v3dDirectCache(&v3d_guest_io, guestDepthCache, 0);
        v3dDirectPtes(experiment.page_table, &v3d_guest_io, directPhysical, 0);
        audioFlush((uintptr_t)experiment.page_table + (V3D_DIRECT_VA/4096)*4,
                        v3d_guest_io.direct_count*4);
    }
    experiment.mmu_ready = false;
done:
#if USER_HOST
    {
        extern volatile int user_gpu_other;
        __atomic_store_n(&user_gpu_other, 0, __ATOMIC_SEQ_CST);
    }
#endif
    audioPerfLeave(perf_previous);
    v3d_guest_io.result = result;
    __atomic_store_n(&v3d_guest_io.request, 3, __ATOMIC_RELEASE);
}

uint8_t v3dExperiment(unsigned step)
{
    uint64_t core;
    __asm__ volatile("mrs %0, MPIDR_EL1" : "=r"(core));
    if ((core & 255) != 2) {
        fail("housekeeper-core-2-required");
        return 1;
    }
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(experiment.frequency));
    if (step == 9) {
        rtg3dV3dStats();
#if PPC_PAULA_HDMI
        uint32_t state[PAULA_STATE_WORDS]; paulaHdmiCommand(2,state);
        kprintf("[PAULA] mode=%u core=%u observer_calls=%llu samples=%llu cycles=%llu max=%llu dropped=%llu\n",
                state[96],state[97], ((uint64_t)state[98]<<32)|state[99],
                ((uint64_t)state[100]<<32)|state[101],((uint64_t)state[102]<<32)|state[103],
                ((uint64_t)state[104]<<32)|state[105],((uint64_t)state[106]<<32)|state[107]);
        uint64_t calls=((uint64_t)state[98]<<32)|state[99];
        uint64_t samples=((uint64_t)state[100]<<32)|state[101];
        uint64_t cycles=((uint64_t)state[102]<<32)|state[103];
        uint64_t mean=samples ? cycles/samples : 0;
        kprintf("[PAULA] observer_mean_cycles=%llu observer_est_cycles=%llu sample_every=%u observer_pmcr=%08x\n",
                mean,calls*mean,state[108],state[109]);
        static const char* const names[]={"other_including_idle_us","v3d_us","paula_us","yield_us","hdmi_us","idle_est_us",
            "yield_checks","yield_services","yield_delay_us","yield_max_us","yield_last_us","render_batches","render_frames","elapsed_us"};
        for (unsigned i=0;i<14;i++) { kprintf("[CORE2] %s=%llu\n",names[i],((uint64_t)state[110+2*i]<<32)|state[111+2*i]); }
#endif
        return 0;
    }
    if (step == 10 || step == 11) { rtg3dV3dDirect(step == 11); return 0; }
    if (!experiment.frequency || step > 8) {
        fail("bad-step-or-timer");
        return 1;
    }
    unsigned claim = 0;
    if (!__atomic_compare_exchange_n(&v3d_guest_io.claim, &claim, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        fail("guest-backend-owns-gpu; use-v3d-9");
        return 1;
    }
    kprintf("[V3D] BEGIN step=%u core=2\n", step);
    int result = 0;
    if (step == 0 || step == 1) {
        result = identify();
    }
    if (!result && (step == 0 || step == 2)) {
        result = setupMmu();
    }
    if (!result && (step == 0 || step == 3)) {
        result = clearImage();
    }
    if (!result && (step == 0 || step == 4)) {
        result = triangleImage();
    }
    for (unsigned next = 5; !result && next <= 8; next++) {
        if (step == 0 || step == next) {
            result = sceneStep(next);
        }
    }
    kprintf("[V3D] RESULT step=%u %s\n", step, result ? "FAIL" : "PASS");
    __atomic_store_n(&v3d_guest_io.claim, 0, __ATOMIC_RELEASE);
    return result ? 1 : 0;
}
#endif
