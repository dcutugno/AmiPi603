/* SPDX-License-Identifier: MPL-2.0 */
#include "config.h"
#if PPC_BOARD && PPC_USB
#include "usb_mailbox.h"
static int wait(const struct UsbMailboxIo* io,unsigned reg,uint32_t mask) {
    uint64_t start=io->micros(io->context);
    for(unsigned n=0;n<2000000;n++) {
        if(!(io->read(io->context,reg)&mask)) return 0;
        if(io->micros(io->context)-start>=500000) return USB_TIMEOUT;
        io->relax(io->context);
    } return USB_TIMEOUT;
}
int usbMailboxExchange(const struct UsbMailboxIo* io,void* buffer,uint64_t physical) {
    if(!buffer || ((uintptr_t)buffer&63) || (physical&63) || physical>0x40000000-64) return USB_RANGE;
    if(!io->lock(io->context)) return USB_BUSY;
    if(!(io->read(io->context,0x18)&(1u<<30))) { io->unlock(io->context);return USB_BUSY; }
    io->publish(io->context,buffer,64);
    int r=wait(io,0x38,1u<<31); if(r) { io->unlock(io->context);return r; }
    uint32_t request=(uint32_t)physical|0xc0000008u;
    io->write(io->context,0x20,request);
    r=wait(io,0x18,1u<<30);if(r)return r;
    if(io->read(io->context,0x10)!=request) return USB_PROTOCOL;
    (void)io->read(io->context,0);
    io->acquire(io->context,buffer,64);
    io->unlock(io->context);return USB_OK;
}
#endif
