/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include "usb_common.h"
struct UsbMailboxIo {
    void* context;
    int (*lock)(void*);
    void (*unlock)(void*);
    uint32_t (*read)(void*,unsigned);
    void (*write)(void*,unsigned,uint32_t);
    void (*publish)(void*,void*,size_t);
    void (*acquire)(void*,void*,size_t);
    uint64_t (*micros)(void*);
    void (*relax)(void*);
};
/* Private 64-byte buffer. On a sent request timeout retain the reservation and
 * buffer until reboot, exactly as V3D does: late firmware DMA must remain safe. */
int usbMailboxExchange(const struct UsbMailboxIo*,void*,uint64_t physical);
