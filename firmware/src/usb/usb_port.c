/* SPDX-License-Identifier: MPL-2.0 */
#include "config.h"
#if PPC_BOARD && PPC_USB
#include "usb_port.h"
static void lock(struct UsbPort* p) { while(__atomic_test_and_set(&p->lock,__ATOMIC_ACQUIRE)) {} }
static void unlock(struct UsbPort* p) { __atomic_clear(&p->lock,__ATOMIC_RELEASE); }
void usbPortInit(struct UsbPort* p,struct UsbStorage* s,void* (*map)(uint32_t,int),int ro) {
    lock(p);p->storage=s;p->translate=map;p->read_only=ro || PPC_USB_READ_ONLY;
    p->epoch++;p->ready=1;unlock(p);
}
static void publishController(struct UsbPort* p,struct UsbStorage* storage) {
    for(unsigned port=0;port<USB_PORTS;port++)for(unsigned lun=0;lun<USB_LUNS;lun++) {
        struct UsbLun* m=&storage->lun[port][lun];
        unsigned n;
        for(n=0;n<p->next_unit;n++) {
#if PI5_USB
            if(p->unit[n].owner!=storage)continue;
#endif
            if(p->unit[n].port==port && p->unit[n].lun==lun)break;
        }
        if(n==p->next_unit) {
            struct UsbHost* host=storage->host;
            if(!host || !host->device[port].configured || lun>host->device[port].max_lun)continue;
            /* An empty card-reader LUN still owns a stable unit number. */
#if PI5_USB
            p->unit[n].owner=storage;
#endif
            p->unit[n].port=port;p->unit[n].lun=lun;p->unit[n].bound=1;p->next_unit++;p->global_change++;
        }
        if(p->unit[n].media.change!=m->change || p->unit[n].media.present!=m->present)p->global_change++;
        p->unit[n].media=*m;
    }
}
void usbPortPublish(struct UsbPort* p) {
    if(!p->ready)return;
    lock(p);
    publishController(p,p->storage);
#if PI5_USB
    if(p->second)publishController(p,p->second);
#endif
    unlock(p);
}
static unsigned result(int r,struct UsbLun* m) {
    if(r==USB_OK)return UP_OK;
    if(r==USB_ABSENT || (r==USB_SENSE && (m->sense_key==6 || m->asc==0x3a)))return UP_ABSENT;
    if(r==USB_RANGE)return UP_RANGE;
    if(r==USB_SENSE && m->sense_key==7)return UP_PROTECTED;
    return UP_IO;
}
void usbPortStep(struct UsbPort* p) {
    lock(p);
    if(!p->ready || p->state!=UP_QUEUED) {unlock(p);return;}
    p->state=UP_RUNNING;
    struct UsbPortUnit* u=&p->unit[p->batch.unit];
#if PI5_USB
    struct UsbStorage* storage=u->owner;
#else
    struct UsbStorage* storage=p->storage;
#endif
    struct UsbLun* m=&storage->lun[u->port][u->lun];
    unsigned epoch=p->batch.epoch,done=0,rc=UP_ABSENT;
    unlock(p);
    if(m->present && m->change==p->batch.change) {
        if(p->batch.command==UP_SYNC && p->read_only)rc=UP_OK;
        else if(p->batch.command==UP_SYNC)rc=result(usbStorageSync(storage,u->port,u->lun),m);
        else if(p->batch.command==UP_WRITE && (p->read_only || m->write_protected))rc=UP_PROTECTED;
        else rc=result(usbStorageReadWrite(storage,u->port,u->lun,p->batch.lba,p->data,
                         p->batch.count,p->batch.command==UP_WRITE,&done),m);
    }
    lock(p);
    if(epoch!=p->epoch) {p->state=UP_IDLE;p->done=0;}
    else {p->actual=done;p->result=rc;p->done=p->batch.id;p->state=UP_FINISHED;}
    unlock(p);usbPortPublish(p);
}
/* Preflight the entire guest span before copying ANY byte. Called only on PPC
 * MMIO thread. Translations are held only within this synchronous port call. */
static unsigned copy(struct UsbPort* p,uint32_t address,unsigned bytes,int write) {
    void* pages[USB_IO_BYTES/4096+1];
    if(!bytes || bytes>USB_IO_BYTES || bytes-1>UINT32_MAX-address)return UP_RANGE;
    unsigned off=0,n=0;
    while(off<bytes) {
        pages[n++]=p->translate(address+off,!write);
        if(!pages[n-1]) {p->fault=address+off;return UP_RETRY;}
        unsigned k=4096-((address+off)&4095);if(k>bytes-off)k=bytes-off;off+=k;
    }
    off=n=0;
    while(off<bytes) {
        unsigned k=4096-((address+off)&4095);if(k>bytes-off)k=bytes-off;
        if(write)usbCopy(p->data+off,pages[n++],k);else usbCopy(pages[n++],p->data+off,k);
        off+=k;
    }
    return UP_OK;
}
static unsigned submit(struct UsbPort* p,unsigned command) {
    if(!p->ready)return UP_ABSENT;
    if(p->state!=UP_IDLE)return UP_BUSY;
    unsigned unit=p->reg[UP_SELECT],count=p->reg[UP_COUNT],id=p->reg[UP_REQUEST];
    if(unit>=p->next_unit || !p->unit[unit].media.present)return UP_ABSENT;
    struct UsbLun* m=&p->unit[unit].media;
    if(p->reg[UP_EXPECT]!=m->change)return UP_ABSENT;
    if(!id || id>0x7fffffff || id==p->last_id)return UP_RANGE;
    uint64_t lba=(uint64_t)p->reg[UP_LBA_HI]<<32|p->reg[UP_LBA];
    unsigned bytes=0;
    if(command!=UP_SYNC) {
        if(!count || !m->block_bytes || count>USB_IO_BYTES/m->block_bytes ||
            lba>=m->blocks || count>m->blocks-lba)return UP_RANGE;
        bytes=count*m->block_bytes;
        if(command==UP_WRITE && (p->read_only || m->write_protected))return UP_PROTECTED;
        /* READ also checks mappings before admission, without exposing old data. */
        if(command==UP_WRITE) {unsigned r=copy(p,p->reg[UP_BUFFER],bytes,1);if(r)return r;}
        else {
            uint32_t address=p->reg[UP_BUFFER];
            if(bytes-1>UINT32_MAX-address)return UP_RANGE;
            for(unsigned off=0;off<bytes;) {
                if(!p->translate(address+off,1)) {p->fault=address+off;return UP_RETRY;}
                unsigned k=4096-((address+off)&4095);off+=k;
            }
        }
    }
    p->batch.unit=unit;p->batch.change=m->change;p->batch.command=command;
    p->batch.count=count;p->batch.bytes=bytes;p->batch.lba=lba;p->batch.id=id;p->batch.epoch=p->epoch;
    p->state=UP_QUEUED;return UP_ACCEPTED;
}
uint32_t usbPortAccess(struct UsbPort* p,unsigned offset,int size,int write,uint32_t value) {
    if(size!=4 || (offset&3))return 0;
    unsigned r=(offset&255)/4;uint32_t out=0;
    lock(p);
    if(write) {
        if(r==UP_COMMAND) {
            if(value==UP_RESET) {
                p->epoch++;p->last_id=p->done=0;
                if(p->state!=UP_RUNNING)p->state=UP_IDLE;
                p->status=UP_OK;
            } else if(value==UP_COLLECT) {
                p->status=UP_RANGE;
                if(p->state==UP_FINISHED && p->batch.command==UP_READ && p->result==UP_OK) {
                    struct UsbLun* m=&p->unit[p->batch.unit].media;
                    p->status=m->present && m->change==p->batch.change?
                        copy(p,p->reg[UP_BUFFER],p->batch.bytes,0):UP_ABSENT;
                    if(!p->status)p->state=UP_COLLECTED;
                }
            } else if(value==UP_READ || value==UP_WRITE || value==UP_SYNC)p->status=submit(p,value);
            else p->status=UP_RANGE;
        } else if(r==UP_RETIRE) {
            if((value&0x7fffffff)==p->done && (p->state==UP_COLLECTED ||
                (p->state==UP_FINISHED && (p->batch.command!=UP_READ || p->result || value>>31)))) {
                p->last_id=p->done;p->done=0;p->state=UP_IDLE;
            }
        } else if(r==UP_SELECT) {
            p->reg[r]=value;p->view=(struct UsbLun){0}; /* assignment, not a byte loop: GCC 15 misreads its bounds */
            if(value<p->next_unit)p->view=p->unit[value].media;
        } else if(r<32 && (p->state==UP_IDLE || (r==UP_BUFFER && p->state==UP_FINISHED)))p->reg[r]=value;
    }
    switch(r) {
    case UP_ID:out=USB_PORT_MAGIC;break;
    case UP_COMMAND:out=p->status;break;
    case UP_CAPS:out=USB_PORT_CAPS;break;
    case UP_MAX:out=USB_IO_BYTES;break;
    case UP_FAULT:out=p->fault;break;
    case UP_STATE:case UP_WAIT:out=p->state;break;
    case UP_DONE:out=p->done;break;
    case UP_RESULT:out=p->result;break;
    case UP_ACTUAL:out=p->actual;break;
    case UP_EPOCH:out=p->epoch;break;
    case UP_GLOBAL_CHANGE:out=p->global_change;break;
    case UP_UNITS:out=p->next_unit;break;
    case UP_CHANGE:out=p->view.change;break;
    case UP_FLAGS:out=p->view.present | (p->read_only || p->view.write_protected?2:0);break;
    case UP_BLOCK_BYTES:out=p->view.block_bytes;break;
    case UP_CAPACITY:out=(uint32_t)p->view.blocks;break;
    case UP_CAPACITY_HI:out=(uint32_t)(p->view.blocks>>32);break;
    default:
        if(r>=UP_INQUIRY && r<UP_INQUIRY+9)out=usbBe32(p->view.inquiry+4*(r-UP_INQUIRY));
        else if(r<32)out=p->reg[r];
    }
    unlock(p);return out;
}
#endif
