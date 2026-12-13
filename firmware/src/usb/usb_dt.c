/* SPDX-License-Identifier: MPL-2.0 */
#include "config.h"
#if PPC_BOARD && PPC_USB
#include "usb_dt.h"
static int eq(const char* a,const char* b) { if (!a || !b) return a==b; while (*a && *a==*b) { a++; b++; } return *a==*b; }
static const of_property_t* prop(const of_node_t* n,const char* key) {
    if (n) for (const of_property_t* p=n->on_properties;p;p=p->op_next) if (eq(p->op_name,key)) return p;
    return 0;
}
static unsigned cells(const of_node_t* n,const char* key,unsigned fallback) {
    const of_property_t* p=prop(n,key); return p && p->op_length==4?usbBe32(p->op_value):fallback;
}
static int has(const of_node_t* n,const char* key,const char* text) {
    const of_property_t* p=prop(n,key); if (!p) return 0;
    const char* s=p->op_value; unsigned i=0;
    while (i<p->op_length) { unsigned begin=i; while (i<p->op_length && s[i]) i++;
        if (i==p->op_length) return 0;
        if (eq(s+begin,text)) return 1;
        i++;
    } return 0;
}
static int extent(uint64_t a,uint64_t n) { return n && n-1<=UINT64_MAX-a; }
static int contains(uint64_t a,uint64_t n,uint64_t b,uint64_t m) {
    return extent(a,n) && extent(b,m) && b>=a && b-a<n && m<=n-(b-a);
}
static int overlap(uint64_t a,uint64_t n,uint64_t b,uint64_t m) {
    return extent(a,n) && extent(b,m) && (a<=b?b-a<n:a-b<m);
}
static uint64_t number(const uint8_t* p,unsigned n) { return n==1?usbBe32(p):usbBe64(p); }
static int translate(const of_node_t* n,const char* key,uint64_t* address,uint64_t bytes) {
    for (unsigned depth=0;n && n->on_parent;n=n->on_parent) {
        if (++depth>16) return USB_RANGE;
        const of_property_t* p=prop(n,key);
        if (!p) { if (eq(key,"dma-ranges")) continue; return USB_RANGE; }
        if (!p->op_length) continue;
        unsigned ca=cells(n,"#address-cells",2),pa=cells(n->on_parent,"#address-cells",2),sz=cells(n,"#size-cells",1);
        if (!ca || ca>2 || !pa || pa>2 || !sz || sz>2) return USB_RANGE;
        unsigned stride=4*(ca+pa+sz); if (p->op_length%stride) return USB_RANGE;
        int found=0; uint64_t translated=0;const uint8_t* v=p->op_value;
        for (unsigned off=0;off<p->op_length;off+=stride) {
            uint64_t child=number(v+off,ca),parent=number(v+off+4*ca,pa),size=number(v+off+4*(ca+pa),sz);
            if (!extent(child,size) || !extent(parent,size)) return USB_RANGE;
            /* First matching entry wins, as in Linux: the Pi 4 scb node has specific windows followed by a
               catch-all identity entry, so the peripheral window matches twice. */
            if (!found && contains(child,size,*address,bytes)) {
                translated=parent+(*address-child); found=1;
            }
        }
        if (!found) return USB_RANGE;
        *address=translated;
    } return USB_OK;
}
static int find(const of_node_t* n,const of_node_t** out,unsigned depth,unsigned* budget) {
    for (;n;n=n->on_next) {
        if (!*budget || depth>16) return USB_RANGE;
        --*budget;
        if (has(n,"compatible","brcm,bcm2711-pcie") && (!prop(n,"status") || has(n,"status","okay") || has(n,"status","ok"))) {
            if (*out) return USB_RANGE;
            *out=n;
        }
        int r=find(n->on_children,out,depth+1,budget); if (r) return r;
    } return 0;
}
int usbDtParse(const of_node_t* root,struct UsbDt* out) {
    const of_node_t* n=0; unsigned budget=4096;
    usbZero(out,sizeof(*out)); int r=find(root,&n,0,&budget); if (r || !n) return r?r:USB_ABSENT;
    const of_node_t* parent=n->on_parent;
    unsigned pa=cells(parent,"#address-cells",2),sz=cells(parent,"#size-cells",1);
    const of_property_t* reg=prop(n,"reg");
    if (pa!=2 || (sz!=1 && sz!=2) || !reg || reg->op_length!=4*(pa+sz) ||
        cells(n,"#address-cells",3)!=3 || cells(n,"#size-cells",2)!=2) return USB_RANGE;
    out->registers=usbBe64(reg->op_value); out->register_bytes=number((const uint8_t*)reg->op_value+8,sz);
    if (out->registers!=0x7d500000 || out->register_bytes<0x9310 || out->register_bytes>65536) return USB_UNSUPPORTED;
    if ((r=translate(parent,"ranges",&out->registers,out->register_bytes))) return r;
    /* Emu68's start code rewrites the scb windows to the virtual addresses it mapped them at, so the translated
       value may be a CPU virtual address; the caller resolves and checks the physical address. */
    const of_property_t* p=prop(n,"ranges");
    if (!p || (r=usbPciRange(p->op_value,p->op_length,&out->outbound))) return p?r:USB_RANGE;
    p=prop(n,"dma-ranges");
    if (!p || (r=usbPciRange(p->op_value,p->op_length,&out->inbound))) return p?r:USB_RANGE;
    if ((r=translate(parent,"ranges",&out->outbound.cpu,out->outbound.size))) return r;
    if(!contains(UINT64_C(0x600000000),0x40000000,out->outbound.cpu,out->outbound.size))return USB_UNSUPPORTED;
    return translate(parent,"dma-ranges",&out->inbound.cpu,out->inbound.size);
}
static int region(const of_node_t* n,uint64_t a,uint64_t bytes,int reserved,int* covered) {
    unsigned ac=cells(n->on_parent,"#address-cells",2),sz=cells(n->on_parent,"#size-cells",1);
    const of_property_t* p=prop(n,"reg");
    if (!ac || ac>2 || !sz || sz>2 || !p || p->op_length%(4*(ac+sz))) return USB_RANGE;
    const uint8_t* v=p->op_value;
    for (unsigned i=0;i<p->op_length;i+=4*(ac+sz)) {
        uint64_t b=number(v+i,ac),len=number(v+i+4*ac,sz);
        if (!extent(b,len)) return USB_RANGE;
        if (reserved && overlap(a,bytes,b,len)) return USB_RANGE;
        if (!reserved && contains(b,len,a,bytes)) *covered=1;
    } return 0;
}
int usbDtRamAvailable(const of_node_t* root,uint64_t base,uint64_t bytes) {
    if (!root || !extent(base,bytes)) return USB_RANGE;
    int covered=0;
    for (const of_node_t* n=root->on_children;n;n=n->on_next) {
        if (has(n,"device_type","memory")) { int r=region(n,base,bytes,0,&covered); if (r) return r; }
        if (eq(n->on_name,"reserved-memory")) {
            const of_property_t* ranges=prop(n,"ranges");
            if (ranges && ranges->op_length) return USB_UNSUPPORTED;
            for (const of_node_t* c=n->on_children;c;c=c->on_next) {
                if (prop(c,"status") && !has(c,"status","okay") && !has(c,"status","ok")) continue;
                /* Linux CMA is a request to an OS allocator which this fork does not run.
                 * It has not reserved physical pages without a reg property. */
                if (!prop(c,"reg") && has(c,"compatible","shared-dma-pool") && prop(c,"reusable")) continue;
                /* Other dynamic reservations are not understood: fail closed. */
                int r=region(c,base,bytes,1,&covered); if (r) return r;
            }
        }
    } return covered?USB_OK:USB_RANGE;
}
int usbDtReserved(const void* data,size_t available,uint64_t base,uint64_t bytes) {
    const uint8_t* fdt=data;
    if(!fdt || available<40 || !extent(base,bytes) || usbBe32(fdt)!=0xd00dfeed)return USB_RANGE;
    uint32_t size=usbBe32(fdt+4),off=usbBe32(fdt+16);
    if(size>available || off<40 || (off&7))return USB_RANGE;
    for(unsigned n=0;n<4096;n++,off+=16) {
        if(off>size || size-off<16)return USB_RANGE;
        uint64_t a=usbBe64(fdt+off),len=usbBe64(fdt+off+8);
        if(!a && !len)return USB_OK;
        if(!extent(a,len) || overlap(a,len,base,bytes))return USB_RANGE;
    }return USB_RANGE;
}
#endif
