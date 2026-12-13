/* SPDX-License-Identifier: MPL-2.0 */
#include "config.h"
#if PPC_BOARD && PPC_USB
#include "usb_pcie.h"

int usbPciRange(const void* property, size_t bytes, struct UsbRange* out)
{
    // Deliberately refuse an ambiguous/multiple aperture rather than map only
    // one and let another DMA allocation silently escape it.
    if (!property || !out || bytes != 28) { return USB_RANGE; }
    const uint8_t* p = property;
    uint32_t flags = usbBe32(p);
    if (flags != 0x02000000 && flags != 0x03000000) { return USB_UNSUPPORTED; }
    struct UsbRange r = {usbBe64(p + 4), usbBe64(p + 12), usbBe64(p + 20)};
    if (!r.size || r.size - 1 > UINT64_MAX - r.bus || r.size - 1 > UINT64_MAX - r.cpu) { return USB_RANGE; }
    *out = r;
    return USB_OK;
}
int usbDmaTranslate(const struct UsbRange* r, uint64_t physical, size_t bytes, uint64_t* bus)
{
    if (!r || !bus || !bytes || !r->size || physical < r->cpu || physical - r->cpu >= r->size ||
        bytes > r->size - (physical - r->cpu) || r->size - 1 > UINT64_MAX - r->bus ||
        r->size - 1 > UINT64_MAX - r->cpu) { return USB_RANGE; }
    *bus = r->bus + physical - r->cpu;
    return USB_OK;
}
static uint32_t rd(struct UsbPcie* p, unsigned r) { return p->io.read(p->io.context, r); }
static void wr(struct UsbPcie* p, unsigned r, uint32_t v)
{
    p->io.write(p->io.context, r, v);
    (void)p->io.read(p->io.context, r); // drain posted bridge configuration writes
}
static void field(struct UsbPcie* p, unsigned r, uint32_t mask, uint32_t value)
{
    wr(p, r, (rd(p, r) & ~mask) | value);
}
/* Time-based waits. An iteration cap alone expires early on a fast CPU (2M short loops < 100 ms on a Pi 4);
   the only non-time guard is a clock that does not move at all for 10M iterations. */
static int clockStuck(struct UsbPcie* p, uint64_t* last, unsigned* still)
{
    uint64_t now = p->io.micros(p->io.context);
    if (now != *last) { *last = now; *still = 0; return 0; }
    return ++*still > 10000000u;
}
static int delay(struct UsbPcie* p, unsigned us)
{
    uint64_t start = p->io.micros(p->io.context), last = start; unsigned still = 0;
    for (;;) {
        if (p->io.micros(p->io.context) - start >= us) { return USB_OK; }
        if (clockStuck(p, &last, &still)) { return USB_TIMEOUT; }
        p->io.relax(p->io.context);
    }
}
static int fail(struct UsbPcie* p, unsigned error)
{
    // Fundamental reset revokes the endpoint DMA even if its config space is inaccessible.
    field(p, 0x9210, 3, 3);
    p->state = USB_PCIE_FAILED; p->error = error;
    return (int)error;
}
int usbPcieInit(struct UsbPcie* p, const struct UsbPcieIo* io, const struct UsbRange* inbound,
                const struct UsbRange* outbound, void* mailbox_buffer, uint64_t mailbox_physical)
{
    if (!p || !io || !io->read || !io->write || !io->micros || !io->relax || !io->mailbox) { return USB_RANGE; }
    usbZero(p, sizeof(*p)); p->io = *io;
    uint64_t dummy;
    if (!inbound || !outbound || !mailbox_buffer || ((uintptr_t)mailbox_buffer & 15) ||
        (mailbox_physical & 15) || mailbox_physical > 0x40000000 - 32 ||
        usbDmaTranslate(inbound, inbound->cpu, 1, &dummy) ||
        usbDmaTranslate(outbound, outbound->cpu, 1, &dummy)) { return USB_RANGE; }
    // BCM2711 BAR2 maps PCI addresses onto CPU RAM starting at zero; it cannot
    // represent an arbitrary parent offset. Reject, never silently discard it.
    if (inbound->cpu || inbound->size < 65536 || inbound->size > UINT64_C(0x200000000) ||
        (outbound->cpu | outbound->bus | outbound->size) & 0xfffff ||
        (outbound->cpu + outbound->size - 1) >> 40 || outbound->bus > UINT32_MAX ||
        outbound->size - 1 > UINT32_MAX - outbound->bus || outbound->size < 0x100000) { return USB_UNSUPPORTED; }
    uint64_t aperture = 65536; unsigned exponent = 16;
    while (aperture < inbound->size) { aperture <<= 1; exponent++; }
    if (inbound->bus & (aperture - 1) || aperture - 1 > UINT64_MAX - inbound->bus) { return USB_RANGE; }
    p->inbound = *inbound; p->outbound = *outbound; p->state = USB_PCIE_RESET;
    field(p, 0x9210, 3, 3);
    if (delay(p, 200)) { return fail(p, USB_TIMEOUT); }
    field(p, 0x9210, 2, 0);
    field(p, 0x4204, 1u << 27, 0);
    if (delay(p, 200)) { return fail(p, USB_TIMEOUT); }
    // Factual BCM2711 register fields: 128-byte SCB burst, access enable,
    // unsupported-config read mode, one SCB aperture. No copied driver logic.
    field(p, 0x4008, 0xf8303000, (exponent - 15) << 27 | 0x3000);
    wr(p, 0x4034, (uint32_t)inbound->bus | (exponent - 15));
    wr(p, 0x4038, (uint32_t)(inbound->bus >> 32));
    field(p, 0x402c, 31, 0); field(p, 0x403c, 31, 0);
    wr(p, 0x4044, 0); // no MSI aperture; polling only
    wr(p, 0x4310, UINT32_MAX); wr(p, 0x4308, UINT32_MAX);
    field(p, 0x188, 12, 0); // inbound DMA is byte-preserving, even on a BE CPU
    field(p, 0xb8, 15, 2); field(p, 0xdc, 15, 2); // Gen2
    // No ASPM; deterministic initial link, without CLKREQ power-state transitions.
    field(p, 0xbc, 3, 0);
    field(p, 0x9210, 1, 0);
    if (delay(p, 100000)) { return fail(p, USB_TIMEOUT); }
    p->state = USB_PCIE_LINK;
    uint64_t start = io->micros(io->context), last = start; unsigned still = 0;
    for (;;) {
        p->link = rd(p, 0x4068);
        if ((p->link & 0xb0) == 0xb0) { break; }
        if (io->micros(io->context) - start >= 1000000 || clockStuck(p, &last, &still)) { return fail(p, USB_TIMEOUT); }
        io->relax(io->context);
    }
    if ((p->link & 0xb0) != 0xb0) { return fail(p, USB_TIMEOUT); }
    uint64_t end = outbound->cpu + outbound->size - 1;
    wr(p, 0x400c, (uint32_t)outbound->bus); wr(p, 0x4010, (uint32_t)(outbound->bus >> 32));
    wr(p, 0x4070, ((uint32_t)(outbound->cpu >> 16) & 0xfff0) | ((uint32_t)end & 0xfff00000));
    wr(p, 0x4080, (uint32_t)(outbound->cpu >> 32)); wr(p, 0x4084, (uint32_t)(end >> 32));
    field(p, 0x43c, 0xffffff, 0x060400);
    wr(p, 0x18, 0x00010100); // bus 0 -> hardwired VL805 at 1:0.0
    end = outbound->bus + outbound->size - 1;
    wr(p, 0x20, ((uint32_t)(outbound->bus >> 16) & 0xfff0) | ((uint32_t)end & 0xfff00000));
    wr(p, 4, 0x406); // memory, master, INTx disabled; upper status W1C bits zero
    wr(p, 0x9000, 0x100000);
    if (rd(p, 0x8000) != 0x34831106 || rd(p, 0x8008) >> 8 != 0x0c0330) { return fail(p, USB_UNSUPPORTED); }
    wr(p, 0x8004, 0x400); // endpoint decoding/master disabled while assigning BAR
    uint32_t bar = rd(p, 0x8010);
    if ((bar & 7) != 4) { return fail(p, USB_UNSUPPORTED); }
    wr(p, 0x8010, UINT32_MAX); wr(p, 0x8014, UINT32_MAX);
    uint64_t mask = (uint64_t)rd(p, 0x8014) << 32 | (rd(p, 0x8010) & ~15u);
    uint64_t bar_size = ~mask + 1;
    if (!bar_size || (bar_size & (bar_size - 1)) || bar_size > outbound->size ||
        bar_size < 0x1000 || (outbound->bus & (bar_size - 1))) { return fail(p, USB_RANGE); }
    wr(p, 0x8010, (uint32_t)outbound->bus | 4); wr(p, 0x8014, (uint32_t)(outbound->bus >> 32));
    p->state = USB_PCIE_FIRMWARE;
    uint8_t* mb = mailbox_buffer;
    usbZero(mb, 32); usbPutLe32(mb, 28); usbPutLe32(mb + 8, 0x00030058);
    usbPutLe32(mb + 12, 4); usbPutLe32(mb + 20, 0x100000);
    int r = io->mailbox(io->context, mb, 28, mailbox_physical);
    if (r || usbLe32(mb) != 28 || usbLe32(mb + 4) != 0x80000000 ||
        usbLe32(mb + 8) != 0x00030058 || usbLe32(mb + 16) != 0x80000004 || usbLe32(mb + 24)) {
        return fail(p, r ? (unsigned)r : USB_PROTOCOL);
    }
    if (delay(p, 1000)) { return fail(p, USB_TIMEOUT); }
    if ((rd(p, 0x8010) & ~15u) != (uint32_t)outbound->bus ||
        rd(p, 0x8014) != (uint32_t)(outbound->bus >> 32)) { return fail(p, USB_IO); }
    wr(p, 0x8004, 0x406);
    if ((rd(p, 0x8004) & 0x406) != 0x406) { return fail(p, USB_IO); }
    p->xhci_physical = outbound->cpu; p->xhci_bytes = bar_size; p->state = USB_PCIE_READY;
    return USB_OK;
}
#endif
