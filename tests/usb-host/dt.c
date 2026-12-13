/* SPDX-License-Identifier: MPL-2.0 */
#include "usb_dt.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static of_property_t props[64];static uint8_t values[64][128];static unsigned used;
static of_property_t* set(of_node_t* n,char* key,const uint32_t* v,unsigned cells) {
    unsigned at=used++;assert(at<64);props[at]=(of_property_t){n->on_properties,key,values[at],cells*4,0};n->on_properties=&props[at];
    for(unsigned i=0;i<cells;i++)usbPutBe32(values[at]+4*i,v[i]);return &props[at];
}
#define SET(n,k,...) set(n,k,(const uint32_t[]){__VA_ARGS__},sizeof((uint32_t[]){__VA_ARGS__})/4)
static void text(of_node_t* n,char* key,const char* s) { of_property_t* p=set(n,key,0,0);p->op_length=(unsigned)strlen(s)+1;memcpy(p->op_value,s,p->op_length); }
int main(void) {
    of_node_t root={0},scb={0},pci={0},memory={0},reserved={0},region={0};
    root.on_children=&scb;scb.on_parent=&root;scb.on_children=&pci;scb.on_next=&memory;
    pci.on_parent=&scb;memory.on_parent=&root;memory.on_next=&reserved;reserved.on_parent=&root;
    reserved.on_name="reserved-memory";reserved.on_children=&region;region.on_parent=&reserved;
    SET(&root,"#address-cells",2);SET(&root,"#size-cells",1);
    SET(&scb,"#address-cells",2);of_property_t* sz=SET(&scb,"#size-cells",1);
    of_property_t* ancestor=SET(&scb,"ranges",0,0x7c000000,0,0xfc000000,0x03800000,6,0,6,0,0x40000000);
    SET(&pci,"#address-cells",3);SET(&pci,"#size-cells",2);text(&pci,"compatible","brcm,bcm2711-pcie");
    of_property_t* reg=SET(&pci,"reg",0,0x7d500000,0x9310);
    of_property_t* out=SET(&pci,"ranges",0x02000000,0,0xf8000000,6,0,0,0x4000000);
    of_property_t* in=SET(&pci,"dma-ranges",0x02000000,0,0,0,0,0,0xc0000000);
    text(&memory,"device_type","memory");SET(&memory,"reg",0,0,0x70000000);
    SET(&reserved,"#address-cells",2);SET(&reserved,"#size-cells",1);SET(&reserved,"ranges");
    of_property_t* reservation=SET(&region,"reg",0,0x1000,0x1000);
    struct UsbDt d;assert(!usbDtParse(&root,&d));
    assert(d.registers==0xfd500000 && d.register_bytes==0x9310 && d.outbound.cpu==UINT64_C(0x600000000));
    assert(d.inbound.cpu==0 && d.inbound.size==0xc0000000);
    assert(!usbDtRamAvailable(&root,0x21200000,0x200000));
    puts("PASS DT: actual BCM2711 SCB 2/1 cells, PCI 3/2 cells, MMIO ancestor translation, DMA identity parent");
    {   /* Live Pi 4 firmware DT (bcm2711-rpi-4-b.dtb as booted on the reference A1200): scb has 2/2 cells and
           a catch-all identity window after the specific ones, so the PCIe registers match two entries. */
        of_node_t r={0},b2={0},p2={0};r.on_children=&b2;b2.on_parent=&r;b2.on_children=&p2;p2.on_parent=&b2;
        SET(&r,"#address-cells",2);SET(&r,"#size-cells",1);SET(&b2,"#address-cells",2);SET(&b2,"#size-cells",2);
        SET(&b2,"ranges",0,0x7c000000,0,0xfc000000,0,0x3800000, 0,0x40000000,0,0xff800000,0,0x800000,
            6,0,6,0,0,0x40000000, 0,0,0,0,0,0xfc000000);
        SET(&b2,"dma-ranges",4,0x7c000000,0,0xfc000000,0,0x3800000, 0,0,0,0,4,0);
        SET(&p2,"#address-cells",3);SET(&p2,"#size-cells",2);text(&p2,"compatible","brcm,bcm2711-pcie");
        SET(&p2,"reg",0,0x7d500000,0,0x9310);
        SET(&p2,"ranges",0x2000000,0,0xc0000000,6,0,0,0x40000000);
        SET(&p2,"dma-ranges",0x2000000,0,0,0,0,0,0xc0000000);
        struct UsbDt live;assert(!usbDtParse(&r,&live));
        assert(live.registers==0xfd500000 && live.outbound.cpu==UINT64_C(0x600000000) && live.outbound.size==0x40000000);
        assert(live.inbound.cpu==0 && live.inbound.size==0xc0000000);
        puts("PASS DT: live Pi 4 firmware tree, overlapping scb windows resolved first-match like Linux");
    }
    usbPutBe32((uint8_t*)ancestor->op_value+12,0xec000000);
    /* A rewritten (virtual) window is returned as-is; the Pi adapter resolves and checks the physical address. */
    assert(!usbDtParse(&root,&d) && d.registers==0xed500000);
    usbPutBe32((uint8_t*)ancestor->op_value+12,0xfc000000);
    in->op_length--;assert(usbDtParse(&root,&d)==USB_RANGE);in->op_length++;
    out->op_length=56;assert(usbDtParse(&root,&d)==USB_RANGE);out->op_length=28;
    usbPutBe32(reg->op_value,1);assert(usbDtParse(&root,&d)==USB_UNSUPPORTED);usbPutBe32(reg->op_value,0);
    text(&pci,"status","disabled");assert(usbDtParse(&root,&d)==USB_ABSENT);strcpy(pci.on_properties->op_value,"okay");
    assert(!usbDtParse(&root,&d));
    usbPutBe32(sz->op_value,3);assert(usbDtParse(&root,&d)==USB_RANGE);usbPutBe32(sz->op_value,1);
    assert(usbDtRamAvailable(&root,UINT64_MAX,2)==USB_RANGE);
    assert(usbDtRamAvailable(&root,0x6ffff000,0x2000)==USB_RANGE);
    usbPutBe32((uint8_t*)reservation->op_value+4,0x21200000);assert(usbDtRamAvailable(&root,0x21200000,0x200000)==USB_RANGE);
    usbPutBe32((uint8_t*)reservation->op_value+4,0x1000);
    region.on_properties=0;text(&region,"compatible","shared-dma-pool");SET(&region,"reusable");
    assert(!usbDtRamAvailable(&root,0x21200000,0x200000));
    region.on_properties=region.on_properties->op_next;assert(usbDtRamAvailable(&root,0x21200000,0x200000)==USB_RANGE);
    puts("PASS DT malformed/ambiguous/disabled nodes, overflow/outside RAM, reserved-memory overlap, unallocated Linux CMA policy");
    usbPutBe32(sz->op_value,2);reg->op_length=16;
    usbPutBe32((uint8_t*)reg->op_value+8,0);usbPutBe32((uint8_t*)reg->op_value+12,0x9310);
    uint32_t wide[]={0,0x7c000000,0,0xfc000000,0,0x03800000,6,0,6,0,0,0x40000000};
    ancestor->op_length=sizeof(wide);
    for(unsigned i=0;i<12;i++)usbPutBe32((uint8_t*)ancestor->op_value+4*i,wide[i]);
    assert(!usbDtParse(&root,&d));assert(d.registers==0xfd500000);
    SET(&scb,"dma-ranges",0,0,1,0,0,0xc0000000);
    assert(!usbDtParse(&root,&d));assert(d.inbound.cpu==UINT64_C(0x100000000));
    puts("PASS DT: 2-cell sizes and independent ancestor dma-ranges translation");
    uint8_t fdt[88]={0};usbPutBe32(fdt,0xd00dfeed);usbPutBe32(fdt+4,sizeof(fdt));usbPutBe32(fdt+16,40);
    usbPutBe64(fdt+40,0x1000);usbPutBe64(fdt+48,0x1000);
    assert(!usbDtReserved(fdt,sizeof(fdt),0x21200000,0x200000));
    usbPutBe64(fdt+40,0x21201000);assert(usbDtReserved(fdt,sizeof(fdt),0x21200000,0x200000)==USB_RANGE);
    usbPutBe64(fdt+40,UINT64_MAX);assert(usbDtReserved(fdt,sizeof(fdt),0x21200000,0x200000)==USB_RANGE);
    assert(usbDtReserved(fdt,39,0x21200000,0x200000)==USB_RANGE);
    usbPutBe32(fdt+16,80);assert(usbDtReserved(fdt,sizeof(fdt),0x21200000,0x200000)==USB_RANGE);
    puts("PASS boot FDT reservation table: complete extents, overlap, overflow, truncation, missing terminator");
    return 0;
}
