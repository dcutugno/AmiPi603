/* SPDX-License-Identifier: MPL-2.0 */
#include "usb_pcie.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct PciModel {
    uint32_t reg[0xa000/4];
    uint64_t now;
    unsigned writes, notifications, link_down, wrong_device, mailbox_fail, clock_stopped;
};
static uint32_t readReg(void* c, unsigned r)
{
    struct PciModel* m=c; assert(!(r&3) && r<sizeof(m->reg));
    if(r==0x4068) { return m->link_down ? 0x80 : 0xb0; }
    if(r==0x8000) { assert(m->reg[0x9000/4]==0x100000); return m->wrong_device ? 0 : 0x34831106; }
    if(r==0x8008) { return 0x0c033000; }
    if(r==0x8010 && m->reg[r/4]==UINT32_MAX) { return 0xfffff004; }
    return m->reg[r/4];
}
static void writeReg(void* c, unsigned r, uint32_t v)
{
    struct PciModel* m=c; assert(!(r&3) && r<sizeof(m->reg));
    if(r==0x8004 && (v&4)) { assert(m->notifications==1); }
    if(r==0x8004 || r==4) { assert(!(v&0xffff0000)); }
    m->reg[r/4]=v; m->writes++;
}
static uint64_t micros(void* c) { return ((struct PciModel*)c)->now; }
static void relax(void* c) { struct PciModel* m=c; if(!m->clock_stopped) { m->now+=100; } }
static int mailbox(void* c, void* buffer, unsigned n, uint64_t physical)
{
    struct PciModel* m=c; uint8_t* b=buffer;
    assert(n==28 && physical==0x1000 && !(m->reg[0x9210/4]&3));
    assert(!(m->reg[0x8004/4]&4) && m->reg[0x8010/4]==0xf8000004);
    assert(m->now>=100400 && usbLe32(b)==28 && !usbLe32(b+4));
    assert(usbLe32(b+8)==0x30058 && usbLe32(b+12)==4 && !usbLe32(b+16));
    assert(usbLe32(b+20)==0x100000 && !usbLe32(b+24));
    m->notifications++;
    if(m->mailbox_fail) { return USB_TIMEOUT; }
    usbPutLe32(b+4,0x80000000);usbPutLe32(b+16,0x80000004);return 0;
}
