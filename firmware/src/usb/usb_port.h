/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include "usb_storage.h"
/* CPU-endian 32-bit MMIO at 0x00f70300; async vocabulary follows the SD port.
 * SELECT snapshots metadata, EXPECT fences admission against media replacement.
 * Worker never translates/dereferences a guest address. No guest IRQ. */
#if PI5_USB
#define USB_UNITS (2*USB_PORTS*USB_LUNS)
#else
#define USB_UNITS (USB_PORTS*USB_LUNS)
#endif
#define USB_PORT_MAGIC 0x41505553u
#define USB_PORT_CAPS 0x55530101u
#ifndef PPC_USB_READ_ONLY
#define PPC_USB_READ_ONLY 0
#endif
enum UsbPortReg {
    UP_COMMAND, UP_LBA, UP_COUNT, UP_BUFFER, UP_CAPACITY, UP_ID, UP_TRACE, UP_MAX, UP_FAULT,
    UP_CAPS, UP_REQUEST, UP_STATE, UP_DONE, UP_RESULT, UP_IRQ, UP_RETIRE, UP_EPOCH, UP_WAIT,
    UP_SELECT, UP_LBA_HI, UP_CAPACITY_HI, UP_BLOCK_BYTES, UP_CHANGE, UP_FLAGS, UP_EXPECT,
    UP_GLOBAL_CHANGE, UP_UNITS, UP_ACTUAL, UP_INQUIRY=32
};
enum { UP_READ=0x101, UP_WRITE, UP_COLLECT, UP_SYNC, UP_RESET };
enum { UP_IDLE, UP_PREPARING, UP_QUEUED, UP_RUNNING, UP_FINISHED, UP_COLLECTED, UP_CLOSED };
enum { UP_OK, UP_ABSENT, UP_RANGE, UP_IO, UP_RETRY, UP_PROTECTED, UP_ACCEPTED=8, UP_BUSY=9 };
struct UsbPortUnit {
    struct UsbLun media;
    unsigned port,lun,bound;
#if PI5_USB
    struct UsbStorage* owner;
#endif
};
struct UsbPort {
    unsigned lock,ready,read_only,state,epoch,status,fault,next_unit,global_change;
    uint32_t reg[32],last_id,done,result,actual;
    struct UsbStorage* storage;
#if PI5_USB
    struct UsbStorage* second;
#endif
    void* (*translate)(uint32_t,int);
    struct UsbPortUnit unit[USB_UNITS];
    struct UsbLun view;
    struct { unsigned unit,change,command,count,bytes,id,epoch; uint64_t lba; } batch;
    uint8_t data[USB_IO_BYTES];
};
void usbPortInit(struct UsbPort*,struct UsbStorage*,void* (*)(uint32_t,int),int);
void usbPortPublish(struct UsbPort*); /* worker only, after storage refresh */
void usbPortStep(struct UsbPort*);    /* worker only, SD cooperative callbacks remain active */
uint32_t usbPortAccess(struct UsbPort*,unsigned,int,int,uint32_t);
uint32_t USBPort(uint32_t,int,int,uint32_t);
