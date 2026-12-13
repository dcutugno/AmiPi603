/* SPDX-License-Identifier: MPL-2.0 */
#include "usb_mailbox.h"
#include <assert.h>
#include <stdio.h>
struct State { unsigned lock,sent,read,tx_full,rx_empty,foreign,publish,acquire;uint32_t request;uint64_t time; };
static int lock(void* c) { struct State* s=c;if(s->lock)return 0;return s->lock=1; }
static void unlock(void* c) { ((struct State*)c)->lock=0; }
static uint32_t readReg(void* c,unsigned r) {
    struct State* s=c;
    if(r==0x38)return s->tx_full?1u<<31:0;
    if(r==0x18)return !s->sent || s->rx_empty?1u<<30:0;
    if(r==0x10)return s->request+(s->foreign?16:0);
    assert(!r);s->read++;return s->request;
}
static void writeReg(void* c,unsigned r,uint32_t v) { struct State* s=c;assert(r==0x20 && s->publish);s->request=v;s->sent++; }
static void publish(void* c,void* p,size_t n) { (void)p;assert(n==64);((struct State*)c)->publish++; }
static void acquire(void* c,void* p,size_t n) { (void)p;assert(n==64);((struct State*)c)->acquire++; }
static uint64_t micros(void* c) { return ((struct State*)c)->time; }
static void relax(void* c) { ((struct State*)c)->time+=100; }
int main(void) {
    struct State s={0};uint8_t b[64] __attribute__((aligned(64)));
    struct UsbMailboxIo io={&s,lock,unlock,readReg,writeReg,publish,acquire,micros,relax};
    assert(!usbMailboxExchange(&io,b,0x21000200));assert(!s.lock && s.request==0xe1000208 && s.read==1 && s.acquire==1);
    s=(struct State){.lock=1};assert(usbMailboxExchange(&io,b,0x1000)==USB_BUSY && !s.sent);
    s=(struct State){.tx_full=1};assert(usbMailboxExchange(&io,b,0x1000)==USB_TIMEOUT && !s.lock && !s.sent && s.time==500000);
    s=(struct State){.rx_empty=1};assert(usbMailboxExchange(&io,b,0x1000)==USB_TIMEOUT && s.lock && s.sent && !s.acquire && s.time==500000);
    s=(struct State){.foreign=1};assert(usbMailboxExchange(&io,b,0x1000)==USB_PROTOCOL && s.lock && !s.read);
    s=(struct State){0};assert(usbMailboxExchange(&io,b,0x40000000)==USB_RANGE && !s.lock);
    assert(usbMailboxExchange(&io,b+1,0x1000)==USB_RANGE);
    puts("PASS mailbox: serialized private low buffer, LE bus alias, cache ownership, exact-address reply, 500ms TX/RX bounds, quarantine on late/foreign reply");
}
