/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdbool.h>
#include "devicetree.h"
#include "usb_pcie.h"
struct UsbDt { uint64_t registers, register_bytes; struct UsbRange inbound, outbound; };
int usbDtParse(const of_node_t* root, struct UsbDt*);
/* The live tree has already had the relocated kernel pool removed from RAM. */
int usbDtRamAvailable(const of_node_t* root, uint64_t base, uint64_t bytes);

int usbDtReserved(const void* fdt,size_t available,uint64_t base,uint64_t bytes);
