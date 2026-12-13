/* SPDX-License-Identifier: MPL-2.0 */
#include "config.h"
#if PPC_BOARD && PPC_USB
#include "usb_diag.h"
/* Small bounded formatter; labels from untrusted media cannot inject log lines. */
struct Line { char data[240]; unsigned used; };
static void str(struct Line* l,const char* s) { while (*s && l->used<sizeof(l->data)-2) l->data[l->used++]=*s++; }
static void num(struct Line* l,uint64_t v,unsigned base) {
    char b[24]; unsigned n=0; do { b[n++]="0123456789abcdef"[v%base]; v/=base; } while(v);
    while(n && l->used<sizeof(l->data)-2) l->data[l->used++]=b[--n];
}
static void field(struct Line* l,const char* key,uint64_t v,unsigned base) { str(l,key); num(l,v,base); }
static void mediaText(struct Line* l,const uint8_t* s,unsigned n) {
    while(n && s[n-1]==' ') n--;
    while(n-- && l->used<sizeof(l->data)-2) { uint8_t c=*s++; l->data[l->used++]=c>=32 && c<127?(char)c:'?'; }
}
/* SCSI fields are fixed width, not C strings. Some bridges return spaces or
 * NUL padding. Never fabricate a vendor when the device supplies none. */
static void inquiryText(struct Line* l,const uint8_t* s,unsigned n) {
    while(n && (*s==' ' || !*s)) {s++;n--;}
    while(n && (s[n-1]==' ' || !s[n-1]))n--;
    if(!n)str(l,"unspecified");else mediaText(l,s,n);
}
static struct Line line(unsigned port,unsigned lun) {
    struct Line l={{0},0}; str(&l,"[USB]"); field(&l," port=",port+1,10);
    if(lun<USB_LUNS) field(&l," lun=",lun,10);
    return l;
}
static void emit(struct UsbDiag* d,struct Line* l) {
    l->data[l->used++]='\n'; l->data[l->used]=0; if(d->log) d->log(d->log_context,l->data);
}
static void error(struct UsbDiag* d,unsigned stage,int result) {
    if(!result) return;
    unsigned reason=stage*100+(unsigned)result;
    if(d->reason==reason)return;
    d->reason=reason;
    struct Line l={{0},0}; field(&l,"[USB] error reason=",d->reason,10); emit(d,&l);
}
static int readBlock(struct UsbDiag* d,unsigned p,unsigned lun,uint64_t lba) {
    unsigned done=0; int r=usbStorageReadWrite(&d->storage,p,lun,lba,d->sector,1,0,&done);
    if(!r && done!=1) r=USB_PROTOCOL;
    return r;
}
/* FAT32 diagnostics only. No directory creation, FAT repair, or filesystem writes. */
static int fat(struct UsbDiag* d,unsigned p,unsigned lun,uint64_t start,uint64_t length) {
    struct UsbLun* u=&d->storage.lun[p][lun];
    int r=readBlock(d,p,lun,start); if(r) return r;
    const uint8_t* b=d->sector;
    unsigned bs=usbLe16(b+11),spc=b[13],reserved=usbLe16(b+14),fats=b[16];
    uint64_t total=usbLe32(b+32),fatsz=usbLe32(b+36),root=usbLe32(b+44)&0x0fffffff;
    uint64_t data=(uint64_t)reserved+fats*fatsz;
    if(b[510]!=0x55 || b[511]!=0xaa || bs!=u->block_bytes || !spc || spc>128 || (spc&(spc-1)) ||
       !reserved || !fats || fats>2 || !fatsz || usbLe16(b+17) || usbLe16(b+22) || !total || total>length ||
       data>=total || (total-data)/spc<65525 || root<2 || root-2>=(total-data)/spc ||
       fatsz*bs/4<(total-data)/spc+2) return USB_OK;
    struct Line l=line(p,lun); field(&l," FAT32 lba=",start,10); str(&l," OEM=\"");mediaText(&l,b+3,8);
    str(&l,"\" BPB_label=\"");mediaText(&l,b+71,11);str(&l,"\"");emit(d,&l);
    /* The directory volume-label entry is authoritative. Follow at most 64 clusters.
     * A damaged cycle is bounded; a label beyond this limit is reported unknown. */
    unsigned active=(usbLe16(b+40)&0x80)?usbLe16(b+40)&15:0;
    if(active>=fats) return USB_PROTOCOL;
    for(unsigned chain=0;chain<64;chain++) {
        uint64_t cluster_lba=start+data+(root-2)*spc;
        for(unsigned s=0;s<spc;s++) {
            if((r=readBlock(d,p,lun,cluster_lba+s))) return r;
            for(unsigned off=0;off<bs;off+=32) {
                b=d->sector+off;
                if(!b[0]) goto no_label;
                if(b[0]!=0xe5 && b[11]!=0x0f && (b[11]&0x18)==8) {
                    l=line(p,lun);str(&l," FAT32 volume_label=\"");mediaText(&l,b,11);str(&l,"\"");emit(d,&l);return USB_OK;
                }
            }
        }
        if((r=readBlock(d,p,lun,start+reserved+active*fatsz+root*4/bs))) return r;
        root=usbLe32(d->sector+root*4%bs)&0x0fffffff;
        if(root>=0x0ffffff8) goto no_label;
        if(root<2 || root-2>=(total-data)/spc) return USB_PROTOCOL;
    }
    l=line(p,lun);str(&l," FAT32 volume_label=unknown(scan-limit)");emit(d,&l);return USB_OK;
no_label:
    l=line(p,lun);str(&l," FAT32 volume_label=absent (BPB label shown above)");emit(d,&l);return USB_OK;
}
static int inspect(struct UsbDiag* d,unsigned p,unsigned lun) {
    struct UsbLun* u=&d->storage.lun[p][lun]; struct Line l=line(p,lun);
    str(&l," vendor=\"");inquiryText(&l,u->inquiry+8,8);str(&l,"\" product=\"");inquiryText(&l,u->inquiry+16,16);str(&l,"\"");
    field(&l," blocks=",u->blocks,10);field(&l," block_bytes=",u->block_bytes,10);emit(d,&l);
    int r=readBlock(d,p,lun,0);if(r)return r;
    l=line(p,lun);str(&l," LBA0 read-only OK");emit(d,&l);
    uint8_t entries[64];usbCopy(entries,d->sector+446,64);
    int signature=d->sector[510]==0x55 && d->sector[511]==0xaa;
    /* A valid BPB takes precedence over random bytes in the partition-table area. */
    if(usbLe16(d->sector+11)==u->block_bytes && d->sector[13] && !usbLe16(d->sector+17) &&
       !usbLe16(d->sector+22) && usbLe32(d->sector+36)) return fat(d,p,lun,0,u->blocks);
    if(!signature) { l=line(p,lun);str(&l," MBR signature absent");emit(d,&l);return 0; }
    for(unsigned i=0;i<4;i++) {
        const uint8_t* e=entries+16*i;uint64_t first=usbLe32(e+8),count=usbLe32(e+12);
        l=line(p,lun);field(&l," MBR entry=",i+1,10);field(&l," type=0x",e[4],16);
        field(&l," start=",first,10);field(&l," blocks=",count,10);emit(d,&l);
        if((e[4]==0x0b || e[4]==0x0c) && count && first && first<u->blocks && count<=u->blocks-first) {
            r=fat(d,p,lun,first,count);if(r)return r;
        }
    } return USB_OK;
}
void usbDiagInit(struct UsbDiag* d,struct UsbHost* h,struct UsbPcie* p,void (*log)(void*,const char*),void* ctx) {
    usbZero(d,sizeof(*d)); d->host=h;d->pcie=p;d->log=log;d->log_context=ctx;
}
int usbBootStart(struct UsbDiag* d,const struct UsbPcieIo* pci,const struct UsbRange* in,const struct UsbRange* out,
                 void* mailbox,uint64_t physical,const struct UsbPlatform* host) {
    d->phase=1;
    int r=usbPcieInit(d->pcie,pci,in,out,mailbox,physical);
    if(r) { d->phase=3;error(d,3,r);usbDiagSnapshot(d);return r; }
    if(d->pcie->xhci_physical!=out->cpu || d->pcie->xhci_bytes>host->mmio_bytes) {
        d->phase=3;error(d,2,USB_RANGE);usbDiagSnapshot(d);return USB_RANGE;
    }
    struct Line l={{0},0};str(&l,"[USB] PCIe link=up VL805 firmware notified");emit(d,&l);
    struct UsbPlatform platform=*host;platform.mmio_bytes=(unsigned)d->pcie->xhci_bytes;
    return usbDiagStart(d,&platform);
}
int usbDiagStart(struct UsbDiag* d,const struct UsbPlatform* io) {
    d->phase=1;int r=usbHostInit(d->host,io);d->host_initialized=1;
    if(r) { d->phase=3;error(d,4,r);usbDiagSnapshot(d);return r; }
    d->version=io->read(io->context,0)>>16;usbStorageInit(&d->storage,d->host);d->phase=2;
    struct Line l={{0},0};field(&l,"[USB] xHCI version=0x",d->version,16);
    field(&l," ports=",d->host->ports,10);str(&l," worker=1 read-only");emit(d,&l);
    usbDiagSnapshot(d);return 0;
}
int usbDiagPoll(struct UsbDiag* d) {
    if(d->phase!=2) return USB_IO;
    struct UsbHost* h=d->host;
    int r=usbHostPoll(h);
    int detailed=0;
    for(unsigned p=0;p<USB_PORTS;p++) detailed|=h->port_state[p].failures!=d->enum_failures[p];
    if(r) { if(!detailed)error(d,5,r);if(h->failed)d->phase=3; }
    if(h->last_error) {
        if(detailed)d->reason=500+h->last_error;else error(d,5,h->last_error);
        h->last_error=0;
    }
    uint64_t now=h->io.micros(h->io.context); int refresh=now>=d->next_media_check;
    if(refresh) d->next_media_check=now+2000000;
    for(unsigned p=0;p<USB_PORTS;p++) {
        struct UsbDevice* dev=&h->device[p];
        struct UsbPortState* ps=&h->port_state[p];
        uint32_t status=p<h->ports?h->io.read(h->io.context,h->op+0x400+16*p):
            (dev->hub_status&1)|(dev->speed<<10);
        status=(status&~1u)|ps->present;
        /* Enumeration may observe a contact before reset/descriptor acquisition.
         * Publish an insertion only with a real speed and descriptor identity. */
        unsigned connected=ps->present && dev->speed && dev->vendor;
        d->port_status[p]=(status&~1u)|connected;
        if(d->connected[p] && (!connected || d->generation[p]!=ps->attachment)) {
            struct Line l=line(p,USB_LUNS);str(&l," remove");emit(d,&l);
        }
        if(connected && (!d->connected[p] || d->generation[p]!=ps->attachment)) {
            struct Line l=line(p,USB_LUNS);field(&l," insert speed=",(status>>10)&15,10);
            field(&l," VID=0x",dev->vendor,16);field(&l," PID=0x",dev->product,16);
            field(&l," class=0x",dev->device_class,16);field(&l," configured=",dev->configured,10);emit(d,&l);
        }
        d->connected[p]=connected;d->generation[p]=ps->attachment;
        if(ps->failures!=d->enum_failures[p]) {
            struct Line l=line(p,USB_LUNS);str(&l," enum-fail step=");str(&l,usbEnumStepName(ps->step));
            field(&l," detail=0x",ps->detail,16);field(&l," result=",ps->reason,10);
            field(&l," cc=",ps->cc,10);field(&l," cmd=",ps->command,10);field(&l," attempt=",ps->attempts,10);
            str(&l,ps->state==USB_ENUM_FAILED?" state=failed retry_ms=0":" state=backoff retry_ms=1000");
            emit(d,&l);d->enum_failures[p]=ps->failures;
        }
        if(ps->state==USB_ENUM_READY && d->enum_states[p]!=USB_ENUM_READY && dev->hub_ports) {
            struct Line l=line(p,USB_LUNS);str(&l," hub-ready");field(&l," ports=",dev->hub_ports,10);
            field(&l," ttt=",dev->hub_think,10);str(&l," mtt=0 status=control-poll");
            field(&l," power_good_ms=",dev->hub_power_ms,10);emit(d,&l);
        }
        d->enum_states[p]=ps->state;
        for(unsigned lun=0;lun<USB_LUNS;lun++) {
            struct UsbLun* u=&d->storage.lun[p][lun];
            if(!dev->configured || lun>dev->max_lun || h->failed) {
                if(u->present)u->change++;
                u->present=0;u->blocks=0;u->block_bytes=0;
            } else if(refresh || u->generation!=dev->generation) {
                int result=usbStorageRefresh(&d->storage,p,lun);
                if(result)error(d,6,result);
            }
            if(!u->present) { d->reported[p][lun]=0;continue; }
            if(d->reported[p][lun]==u->change) continue;
            d->reported[p][lun]=u->change;
            int result=inspect(d,p,lun);if(result) error(d,6,result);
        }
    }
    usbDiagSnapshot(d);return r;
}
void usbDiagSnapshot(struct UsbDiag* d) {
    uint32_t words[USB_STATE_WORDS];
    __atomic_add_fetch(&d->sequence,1,__ATOMIC_SEQ_CST);
    for(unsigned page=0;page<=USB_PORTS;page++) {
        usbZero(words,sizeof(words));words[0]=1;words[1]=d->reason;words[2]=d->phase;
        struct UsbHost* h=d->host;
        if(!page) {
            if(d->pcie) { words[3]=d->pcie->state;words[4]=d->pcie->link; }
            words[5]=d->version;words[14]=USB_PORTS;words[15]=d->yields;words[16]=d->max_gap;
            for(unsigned i=0;i<9;i++)words[17+i]=d->mapping[i];
            words[26]=h && d->host_initialized?h->resets:0;words[27]=d->storage.sense_errors;
            words[28]=d->guest_enabled;words[29]=d->guest_read_only;words[30]=d->guest_units;
            if(h && d->host_initialized) {
                words[6]=h->ports;words[7]=h->commands;words[8]=h->transfers;words[9]=h->errors;
                words[10]=h->stalls;words[11]=d->storage.recoveries;words[12]=h->timeouts;words[13]=h->changes;
            }
        } else if(h && d->host_initialized && page<=USB_PORTS) {
            unsigned p=page-1;struct UsbDevice* dev=&h->device[p];
            words[3]=p+1;words[4]=d->port_status[p]&1;words[5]=(d->port_status[p]>>10)&15;
            words[6]=dev->vendor;words[7]=dev->product;words[8]=dev->device_class;words[9]=dev->configured;
            words[12]=dev->port;words[13]=dev->hub_port;words[14]=dev->parent;
            words[10]=dev->max_lun+1;words[11]=dev->generation;
            struct UsbPortState* ps=&h->port_state[p];
            words[112]=ps->state;words[113]=ps->attempts;words[114]=ps->step;words[115]=ps->detail;
            words[116]=ps->cc;words[117]=ps->command;words[118]=ps->reason;
            uint64_t now=h->io.micros(h->io.context);
            words[119]=ps->state==USB_ENUM_BACKOFF && ps->retry_at>now?(uint32_t)((ps->retry_at-now+999)/1000):0;
            words[120]=ps->failures;words[121]=ps->attachment;words[122]=dev->hub_ports;
            words[123]=dev->hub_think;words[124]=0;words[125]=dev->hub_power_ms;words[126]=1;
            for(unsigned lun=0;lun<USB_LUNS;lun++) {
                struct UsbLun* u=&d->storage.lun[p][lun];unsigned at=16+6*lun;
                words[at]=u->present;words[at+1]=(uint32_t)(u->blocks>>32);words[at+2]=(uint32_t)u->blocks;
                words[at+3]=u->block_bytes;words[at+4]=u->change;words[at+5]=(unsigned)u->sense_key<<16 | (unsigned)u->asc<<8 | u->ascq;
            }
        }
        for(unsigned i=0;i<USB_STATE_WORDS;i++) __atomic_store_n(&d->snapshot[page][i],words[i],__ATOMIC_SEQ_CST);
    }
    __atomic_add_fetch(&d->sequence,1,__ATOMIC_SEQ_CST);
}
unsigned usbDiagRead(struct UsbDiag* d,unsigned page,uint32_t* words) {
    if(page>USB_PORTS) return 0;
    for(unsigned tries=0;tries<3;tries++) {
        unsigned seq=__atomic_load_n(&d->sequence,__ATOMIC_SEQ_CST); if(seq&1) continue;
        for(unsigned i=0;i<USB_STATE_WORDS;i++) words[i]=__atomic_load_n(&d->snapshot[page][i],__ATOMIC_SEQ_CST);
        if(seq==__atomic_load_n(&d->sequence,__ATOMIC_SEQ_CST)) return USB_STATE_WORDS;
    }
    usbZero(words,USB_STATE_WORDS*4);words[0]=1;words[1]=USB_BUSY;return USB_STATE_WORDS;
}
#endif
