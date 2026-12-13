/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include "usb_storage.h"
#include "usb_pcie.h"
#define USB_STATE_WORDS 128
/* Reason = stage*100 + UsbResult. Stage 1 DT, 2 arena/map, 3 PCIe,
 * 4 xHCI, 5 enumeration, 6 LUN/read; 700 waiting, 701 worker unavailable. */
struct UsbDiag {
    struct UsbHost* host;
    struct UsbStorage storage;
    struct UsbPcie* pcie;
    void* log_context;
    void (*log)(void*,const char*);
    unsigned phase, reason, version, host_initialized, connected[USB_PORTS], generation[USB_PORTS];
    unsigned reported[USB_PORTS][USB_LUNS];
    unsigned enum_failures[USB_PORTS], enum_states[USB_PORTS];
    uint32_t port_status[USB_PORTS];
    uint32_t yields, max_gap, mapping[9];
    unsigned guest_enabled,guest_read_only,guest_units;
    uint64_t next_media_check;
    uint8_t sector[4096];
    uint32_t sequence, snapshot[USB_PORTS+1][USB_STATE_WORDS];
};
void usbDiagInit(struct UsbDiag*,struct UsbHost*,struct UsbPcie*,void (*log)(void*,const char*),void*);
int usbBootStart(struct UsbDiag*,const struct UsbPcieIo*,const struct UsbRange*,const struct UsbRange*,void*,uint64_t,const struct UsbPlatform*);
int usbDiagStart(struct UsbDiag*,const struct UsbPlatform*);
int usbDiagPoll(struct UsbDiag*);
void usbDiagSnapshot(struct UsbDiag*);
unsigned usbDiagRead(struct UsbDiag*,unsigned page,uint32_t* words);
void USBArm(void);
void USBWorker(void);
void USBUnavailable(void);
unsigned USBState(unsigned page,uint32_t* words);
