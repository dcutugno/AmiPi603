/*
 * RP1 USB storage. Core 1 owns both xHCI hosts and services SD on every wait.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#include "config.h"
#if PPC_BOARD && PI5_USB && PPC_USB
#define BCM2712_RP1_NO_SUPPORT
#include "bcm2712_rp1.h"
#include "ppc_usb_layout.h"
#include "../usb/usb_port.h"
#include "../usb/usb_worker.h"

_Static_assert(PPC_USB_READ_ONLY, "Pi 5 storage is read only");
_Static_assert(USB_UNITS == 256, "keep APUS unit limit");
_Static_assert(sizeof(struct UsbHost) <= PI5_USB_BYTES, "RP1 xHCI arena");
_Static_assert(BCM2712_DMA_RX_RING_PHYS + BCM2712_DMA_RX_RING_WORDS*4 <= PI5_USB0_PA,
               "PiStorm RX overlap");
_Static_assert(PI5_USB0_PA+PI5_USB_BYTES <= 0x3e080000 && PI5_USB1_PA+PI5_USB_BYTES <= 0x3e200000,
               "SWD or uncached window overlap");

extern void *PPCMMUHostAddress(uint32_t, int);
extern int SDWorkerStep(void);
extern void SDWorkerNudge(void);
extern void SDWorkerReady(int);

struct controller {
    uint32_t pa;
    struct UsbStorage storage;
    uint32_t status[5];
    int running;
};
static struct controller controllers[2];
#if PI5_USB_SECTORS
#include "ppc_usb_sectors.h"
#if PI5_USB_GUEST_CYCLE
_Static_assert(PI5_USB_CYCLE && PPC_USB_READ_ONLY, "cycle test must be read only");
#else
_Static_assert(PI5_USB_HOST_ONLY && PPC_USB_READ_ONLY, "sector test requires isolation");
#endif
static struct Pi5ReadTest read_test;
static uint32_t read_report;
#if PI5_USB_CYCLE
#include "ppc_usb_cycle.h"
static struct Pi5UsbCycle cycle;
static uint32_t trace[3];
uint32_t pi5_usb_trace(unsigned field)
{
    return field < 3 ? __atomic_load_n(&trace[field], __ATOMIC_ACQUIRE) : 0;
}
static void mark(unsigned stage)
{
    __atomic_store_n(&trace[1], stage, __ATOMIC_RELEASE);
}
#endif

uint32_t pi5_usb_read_report(void)
{
    return __atomic_load_n(&read_report, __ATOMIC_ACQUIRE);
}
#endif
#if !PI5_USB_HOST_ONLY
static struct UsbPort guest;
#endif
static struct UsbWork work;
static unsigned armed, enabled;

static uint64_t micros(void *ctx)
{
    (void)ctx;
    return bcm2712_cntpct() / (bcm2712_cntfrq() / 1000000);
}

static void service_sd(void *ctx)
{
    (void)ctx;
    if (SDWorkerStep()) SDWorkerNudge();
}

static void service(void *ctx)
{
    usbWorkYield(&work, ctx, micros, service_sd);
    __asm__ volatile("yield" ::: "memory");
}

static uintptr_t checked_reg(void *ctx, uint32_t reg, unsigned write)
{
    static unsigned reported;
    service(ctx);
    uintptr_t addr = pi5_usb_register(BCM2712_RP1_BAR1_VA,ctx,controllers,controllers+1,reg);
    if (!addr && !reported) {
        extern void kprintf(const char *, ...);
        reported = 1;
        kprintf("[PI5] USB bad register controller=%u reg=%08x write=%u\n",
                ctx == controllers ? 0u : ctx == controllers+1 ? 1u : 2u, reg, write);
    }
    return addr;
}

static uint32_t read_reg(void *ctx, uint32_t reg)
{
    uintptr_t addr = checked_reg(ctx,reg,0);
    return addr ? __builtin_bswap32(*(volatile uint32_t *)addr) : UINT32_MAX;
}
static void write_reg(void *ctx, uint32_t reg, uint32_t value)
{
    uintptr_t addr = checked_reg(ctx,reg,1);
    if (addr) *(volatile uint32_t *)addr = __builtin_bswap32(value);
}

static uint64_t dma(void *ctx, const void *ptr, size_t n)
{
    struct controller *c = ctx;
    return pi5_usb_dma_range(BCM2712_PA_TO_UNCACHED_KVA(c->pa), (uintptr_t)ptr, n, c->pa);
}

static void barrier(void *ctx, void *p, size_t n)
{
    (void)ctx; (void)p; (void)n;
    /* Both arenas are normal uncached memory. No cached aliases here. */
    __asm__ volatile("dsb sy" ::: "memory");
}

uint32_t pi5_usb_status(unsigned i, unsigned field)
{
    if (i >= 2 || field >= 5) return 0;
    return __atomic_load_n(&controllers[i].status[field], __ATOMIC_RELAXED);
}

static void report(struct controller *c, unsigned state)
{
    struct UsbHost *h = c->storage.host;
    unsigned present = 0, error = 0;
    if (h) {
        for (unsigned p=0; p<USB_PORTS; ++p) {
            struct UsbPortState *s = &h->port_state[p];
            if (s->present && s->reason)
                error = p << 24 | s->reason << 16 | s->step << 8 | s->cc;
            for (unsigned l=0; l<USB_LUNS; ++l) present += c->storage.lun[p][l].present;
        }
    }
    uint32_t fields[] = {state, h ? h->commands : 0, h ? h->transfers : 0, error, present};
    for (unsigned i=0; i<5; ++i)
        __atomic_store_n(&c->status[i], fields[i], __ATOMIC_RELAXED);
}

static void start_controller(unsigned i)
{
    struct controller *c = &controllers[i];
    c->pa = i ? PI5_USB1_PA : PI5_USB0_PA;
    report(c, 1);
    /* Check AC64 and the DMA workspace before taking over a running controller. */
    uint32_t cap = read_reg(c, 0), hcs = read_reg(c, 8);
    unsigned scratch = (hcs >> 27) | (((hcs >> 21) & 31) << 5);
    if (!cap || cap == ~0u || !(read_reg(c,16) & 1) || scratch > USB_SCRATCHPADS) {
        report(c, 0x100 + USB_UNSUPPORTED);
        return;
    }
    struct UsbPlatform io = {c,read_reg,write_reg,dma,barrier,barrier,micros,service,65536};
    struct UsbHost *host = (struct UsbHost *)BCM2712_PA_TO_UNCACHED_KVA(c->pa);
    int rc = usbHostInit(host, &io);
    if (rc) {
        report(c, 0x100 + rc);
        return;
    }
    rc = usbHostCheckRings(host);
    if (rc) {
        (void)usbHostStop(host);
        report(c, 0x400 + rc);
        return;
    }
    usbStorageInit(&c->storage,host);
    c->running = 1;
    report(c,2);
}

static void poll_controller(struct controller *c, int refresh)
{
    if (!c->running) return;
    struct UsbHost *h = c->storage.host;
#if PI5_USB_CYCLE
    if (c == &controllers[0]) {
        __atomic_add_fetch(&trace[2], 1, __ATOMIC_RELAXED);
        mark(1);
    }
#endif
    int rc = usbStorageScan(&c->storage);
#if PI5_USB_SECTORS
    if (c == &controllers[0]) {
#if PI5_USB_CYCLE
        mark(2);
#endif
        uint32_t result = rc ? 0 : pi5_usb_read_test(&read_test, &c->storage);
        __atomic_store_n(&read_report, result, __ATOMIC_RELEASE);
#if PI5_USB_CYCLE
        mark(3);
#if PI5_USB_GUEST_CYCLE
        /* Never initiate a diagnostic port change during guest I/O. */
        if (cycle.phase != CYCLE_READY ||
            __atomic_load_n(&guest.state, __ATOMIC_ACQUIRE) == UP_IDLE)
#endif
            pi5_cycle_tick(&cycle, &c->storage, &read_test, micros(NULL));
        __atomic_store_n(&trace[0], pi5_cycle_word(&cycle), __ATOMIC_RELEASE);
        mark(4);
#endif
    }
#endif
    if (h->failed) {
        c->running = 0;
        /* Revoke existing bindings without exposing a failed host. */
        c->storage.host = NULL;
        report(c,0x200 + rc);
        return;
    }
    if (!rc && refresh) {
        for (unsigned p=0; p<USB_PORTS; ++p)
            for (unsigned l=0; l<USB_LUNS; ++l)
                if (c->storage.lun[p][l].present && c->storage.lun[p][l].removable)
                    (void)usbStorageRefresh(&c->storage,p,l);
    }
    report(c,rc ? 0x300 + rc : 2);
#if PI5_USB_CYCLE
    if (c == &controllers[0]) mark(0);
#endif
}

void USBArm(void) { __atomic_store_n(&armed, 1, __ATOMIC_RELEASE); }
void USBUnavailable(void) { __atomic_store_n(&enabled, 0, __ATOMIC_RELEASE); }

uint32_t USBPort(uint32_t off, int size, int write, uint32_t value)
{
#if PI5_USB_HOST_ONLY
    /* Keep APUS absent throughout boot and hotplug. Only the diagnostic
       aperture may expose host status to the guest. */
    (void)off; (void)size; (void)write; (void)value;
    return 0;
#else
    if (!__atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) return 0;
    if (!write && size == 4 && (off & 255) == UP_WAIT*4) {
        uint64_t start = micros(NULL);
        do {
            unsigned s = __atomic_load_n(&guest.state, __ATOMIC_ACQUIRE);
            if (s != UP_QUEUED && s != UP_RUNNING) break;
            __asm__ volatile("yield" ::: "memory");
        } while (micros(NULL)-start < 3000);
    }
    return usbPortAccess(&guest,off,size,write,value);
#endif
}

void USBWorker(void)
{
    SDWorkerReady(1);
    work.last = micros(NULL);
    while (!__atomic_load_n(&armed,__ATOMIC_ACQUIRE)) service(NULL);
    start_controller(0);
    start_controller(1);
#if !PI5_USB_HOST_ONLY
    guest.second = &controllers[1].storage;
    usbPortInit(&guest,&controllers[0].storage,PPCMMUHostAddress,1);
    __atomic_store_n(&enabled,controllers[0].running || controllers[1].running,__ATOMIC_RELEASE);
#endif
    uint64_t next = 0, refresh = 0;
    for (;;) {
        service(NULL);
        uint64_t now = micros(NULL);
        if (now >= next) {
            for (unsigned i=0; i<2; ++i) poll_controller(&controllers[i],now >= refresh);
            if (now >= refresh) refresh = now + 2000000;
#if !PI5_USB_HOST_ONLY
            usbPortPublish(&guest);
#endif
            next = micros(NULL)+50000;
        }
#if !PI5_USB_HOST_ONLY
        if (__atomic_load_n(&guest.state,__ATOMIC_ACQUIRE) == UP_QUEUED) usbPortStep(&guest);
#endif
    }
}
#endif
