/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include "usb_xhci.h"
#define USB_LUNS 16
struct UsbLun {
    uint64_t blocks;
    uint32_t block_bytes, change, generation;
    uint8_t present, removable, write_protected, sense_key, asc, ascq;
    uint8_t inquiry[36];
};
struct UsbStorage {
    struct UsbHost* host;
    struct UsbLun lun[USB_PORTS][USB_LUNS];
    uint32_t tag, recoveries, sense_errors;
};
void usbStorageInit(struct UsbStorage*, struct UsbHost*);
int usbStorageScan(struct UsbStorage*);
int usbScsi(struct UsbStorage*, unsigned port, unsigned lun, const uint8_t* cdb, unsigned cdb_bytes,
            int in, void*, unsigned, unsigned* actual);
int usbStorageRefresh(struct UsbStorage*, unsigned port, unsigned lun);
int usbStorageReadWrite(struct UsbStorage*, unsigned port, unsigned lun, uint64_t lba,
                        void* data, unsigned blocks, int write, unsigned* completed);
int usbStorageSync(struct UsbStorage*, unsigned port, unsigned lun);
