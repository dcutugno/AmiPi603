/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include "usb_common.h"
struct UsbRange { uint64_t bus, cpu, size; };
// PCI DT cells: child address 3, parent address 2, size 2. Parent address
// must already be in CPU physical space (caller walks ancestor ranges).
int usbPciRange(const void* property, size_t bytes, struct UsbRange*);
int usbDmaTranslate(const struct UsbRange*, uint64_t physical, size_t bytes, uint64_t* bus);
struct UsbPcieIo {
    void* context;
    uint32_t (*read)(void*, unsigned offset);
    void (*write)(void*, unsigned offset, uint32_t value);
    uint64_t (*micros)(void*);
    void (*relax)(void*);
    // Synchronous bounded mailbox property exchange using a private low-memory
    // FBReq-tail buffer and the fork's shared mailbox reservation. Request/reply is LE bytes, physical below 1 GiB.
    int (*mailbox)(void*, void* buffer, unsigned bytes, uint64_t physical);
};
enum UsbPcieState { USB_PCIE_OFF, USB_PCIE_RESET, USB_PCIE_LINK, USB_PCIE_FIRMWARE, USB_PCIE_READY, USB_PCIE_FAILED };
struct UsbPcie {
    struct UsbPcieIo io;
    struct UsbRange inbound, outbound;
    unsigned state, error;
    uint32_t link;
    uint64_t xhci_physical, xhci_bytes;
};
int usbPcieInit(struct UsbPcie*, const struct UsbPcieIo*, const struct UsbRange* inbound,
                const struct UsbRange* outbound, void* mailbox_buffer, uint64_t mailbox_physical);
