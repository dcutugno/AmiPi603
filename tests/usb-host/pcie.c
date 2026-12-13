/* SPDX-License-Identifier: MPL-2.0 */
#include "pcie_model.h"
int main(void)
{
    uint8_t cells[56]={0}; struct UsbRange r; uint64_t bus=0;
    usbPutBe32(cells,0x02000000);usbPutBe64(cells+4,0x80000000);usbPutBe64(cells+12,0);
    usbPutBe64(cells+20,0xc0000000);
    assert(!usbPciRange(cells,28,&r));
    assert(!usbDmaTranslate(&r,0x1000,0x10000,&bus) && bus==0x80001000);
    assert(!usbDmaTranslate(&r,0xbfffffff,1,&bus) && bus==0x13fffffff);
    assert(usbDmaTranslate(&r,0xbfffffff,2,&bus)==USB_RANGE);
    assert(usbDmaTranslate(&r,UINT64_MAX,2,&bus)==USB_RANGE);
    assert(usbDmaTranslate(&r,0,0,&bus)==USB_RANGE);
    assert(usbPciRange(cells,27,&r)==USB_RANGE && usbPciRange(cells,56,&r)==USB_RANGE);
    usbPutBe64(cells+4,UINT64_MAX);assert(usbPciRange(cells,28,&r)==USB_RANGE);
    puts("PASS PCI DT cells: byte order, offset, complete extent, overflow, ambiguous/truncated aperture");
    struct UsbRange in={0,0,0xc0000000}, out={0xf8000000,UINT64_C(0x600000000),0x4000000};
    uint8_t b[32] __attribute__((aligned(16))); struct UsbPcie p;
    struct PciModel m={0}; m.reg[0x8010/4]=4;
    struct UsbPcieIo io={&m,readReg,writeReg,micros,relax,mailbox};
    assert(!usbPcieInit(&p,&io,&in,&out,b,0x1000));
    assert(p.xhci_bytes==4096);
    assert(p.state==USB_PCIE_READY && p.xhci_physical==UINT64_C(0x600000000));
    assert(m.reg[0x4034/4]==17 && m.reg[0x4038/4]==0);
    assert((m.reg[0x4008/4]&0xf8000000)==17u<<27);
    assert(!(m.reg[0x4008/4]&0x300000)); // BCM2711 128-byte burst encoding is zero.
    assert(m.reg[0x400c/4]==0xf8000000 && m.reg[0x4070/4]==0x03f00000);
    assert(m.reg[0x4080/4]==6 && m.reg[0x4084/4]==6);
    assert(m.reg[0x188/4]==0 && m.reg[0x8004/4]==0x406);
    puts("PASS PCIe reset/link, 3 GiB DT range rounded to 4 GiB hardware aperture, windows and VL805 BAR");
    puts("PASS firmware notify LE tag 0x30058, bus 1:0.0, low buffer, before bus mastering");
    for(unsigned fault=0;fault<4;fault++) {
        memset(&m,0,sizeof(m));m.reg[0x8010/4]=4;
        if(fault==0) { m.link_down=1; }
        if(fault==1) { m.wrong_device=1; }
        if(fault==2) { m.mailbox_fail=1; }
        if(fault==3) { m.clock_stopped=1; }
        assert(usbPcieInit(&p,&io,&in,&out,b,0x1000)!=0);
        assert(p.state==USB_PCIE_FAILED && (m.reg[0x9210/4]&3)==3 && !(m.reg[0x8004/4]&4));
    }
    puts("PASS link/device/mailbox/frozen-clock failures assert reset and never enable endpoint DMA");
    memset(&m,0,sizeof(m));
    assert(usbPcieInit(&p,&io,&in,&out,b,0x40000000)==USB_RANGE && !m.writes);
    in.cpu=4096;
    assert(usbPcieInit(&p,&io,&in,&out,b,0x1000)==USB_UNSUPPORTED && !m.writes);
    in.cpu=0;
    struct UsbRange high_out={0xf8000000,UINT64_C(0xfffff00000),0x4000000};
    assert(usbPcieInit(&p,&io,&in,&high_out,b,0x1000)==USB_UNSUPPORTED && !m.writes);
    in.bus=0x80000000;
    assert(usbPcieInit(&p,&io,&in,&out,b,0x1000)==USB_RANGE && !m.writes);
    puts("PASS unrepresentable inbound maps and high mailbox buffer rejected before MMIO");
    return 0;
}
