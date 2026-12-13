/* SPDX-License-Identifier: MPL-2.0
 * Native USB block device. Queue ownership, pin lifetime and Chip RAM retry
 * helpers derive from this project's microSD/os4_device.c (version 1.5). */
#include <dos/dos.h>
#include <exec/devices.h>
#include <exec/errors.h>
#include <exec/interfaces.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <exec/resident.h>
#include <exec/semaphores.h>
#include <exec/exectags.h>
#include <exec/interrupts.h>
#include <exec/tasks.h>
#include <hardware/intbits.h>
#include <interfaces/exec.h>
#include <devices/trackdisk.h>
#include <utility/tagitem.h>
#include <devices/newstyle.h>
#include <devices/scsidisk.h>
#include "usb_port.h"
#include <interfaces/mounter.h>
#ifndef USB_AUTOMOUNT
#define USB_AUTOMOUNT 1
#endif
#define USB_ALIAS_UNITS 256
#define USB_DEVICE_UNITS (USB_UNITS+USB_ALIAS_UNITS)
#if defined(__amigaos4__) && !defined(SD_EXPLICIT_SELF)
#define SELF(i)
#else
#define SELF(i) (i),
#endif
#define DEVICE_NAME "amigappc-usb.device"
#ifndef SD_PORT_READ
#define SD_PORT_READ(r) (((volatile uint32_t*)0x00f70300)[r])
#define SD_PORT_WRITE(r,v) (((volatile uint32_t*)0x00f70300)[r]=(v))
#endif
#ifndef TD_READ64
#define TD_READ64 24
#define TD_WRITE64 25
#define TD_SEEK64 26
#define TD_FORMAT64 27
#endif
#define SD_REQUESTS 32
#define PORT_FAULT UP_FAULT
#define SD_MARK(n) ((void)0)
struct usb_unit {
    struct Unit unit;
    unsigned number,opens,present,alias,alias_id,active,announced;
    uint32_t change,token;
    uint8_t inquiry[36];
};
struct sd_work {
    struct Message message;
    struct IOStdReq *request,io;
    struct SCSICmd scsi;
    uint8_t cdb[16];
    struct { APTR address; uint32_t size; } pins[5];
    unsigned pin_count,media_change;
    int state;
};
struct sd_base {
    struct Device device;
    struct usb_unit units[USB_DEVICE_UNITS];
    struct Library* mounter_base;
    struct MounterIFace* mounter;
    unsigned next_alias;
    struct ExecIFace* exec;
    BPTR segment;
    struct SignalSemaphore lock;
    uint8_t* bounce;
    uint32_t bounce_sectors,next_id,global_change,startup_signal,wake_mask;
    struct Task *task,*worker,*opener;
    int async; volatile int waiting;
    unsigned ticks,poll_due;
    struct MsgPort port;
    struct List cancelled;
    struct Interrupt vblank;
    struct sd_work work[SD_REQUESTS];
    struct IORequest* change[32];
};
struct media { uint64_t blocks; unsigned bytes,change,flags; uint8_t inquiry[36]; };
static void snapshot(unsigned unit,struct media* m) {
    SD_PORT_WRITE(UP_SELECT,unit);__sync_synchronize();
    m->blocks=(uint64_t)SD_PORT_READ(UP_CAPACITY_HI)<<32|SD_PORT_READ(UP_CAPACITY);
    m->bytes=SD_PORT_READ(UP_BLOCK_BYTES);m->change=SD_PORT_READ(UP_CHANGE);m->flags=SD_PORT_READ(UP_FLAGS);
    for(unsigned i=0;i<9;i++)usbPutBe32(m->inquiry+4*i,SD_PORT_READ(UP_INQUIRY+i));
}
static void unit_snapshot(struct usb_unit* u,struct media* m) {
    snapshot(u->number,m);
    if(u->alias && (!u->active || m->change!=u->token)) {
        m->flags&=~1u;m->blocks=0;m->bytes=0;
        usbCopy(m->inquiry,u->inquiry,36);
    }
    if(u->alias)m->change=u->change;
}
static int exec_error(unsigned r) {
    return r==UP_OK?0:r==UP_ABSENT?TDERR_DiskChanged:r==UP_PROTECTED?TDERR_WriteProt:
        r==UP_RANGE?IOERR_BADLENGTH:TDERR_NotSpecified;
}
static uint8_t *batch_buffer(struct sd_base *b, uint8_t *data, uint32_t bytes, int write)
{
    if (!(b->exec->TypeOfMem(SELF(b->exec) data) & MEMF_CHIP)) return data;
    if (write) b->exec->CopyMem(SELF(b->exec) data, b->bounce, bytes);
    return b->bounce;
}

static int retry_buffer(struct sd_base *b, uint8_t *data, uint32_t bytes, int write,
                        uint8_t **buffer, uint32_t *at, uint32_t *last_page)
{
    uint32_t fault = SD_PORT_READ(PORT_FAULT);
    *at = fault - (uint32_t)(uintptr_t)*buffer;
    if (*at >= bytes) { *at = 0; *last_page = UINT32_MAX; return 0; }
    uint32_t page = fault & ~4095u;
    if (*buffer == data && page == *last_page) {
        if (write) b->exec->CopyMem(SELF(b->exec) data, b->bounce, bytes);
        *buffer = b->bounce; *at = 0; *last_page = UINT32_MAX;
        return 1;
    }
    *last_page = page;
    return 0;
}

/* One worker owns all MMIO selection and batches. Chip memory is copied by PPC;
 * the ARM worker only sees its staging buffer. LockMem lifetime covers replies. */
static int transfer(struct sd_base* b,unsigned unit,unsigned token,uint64_t lba,
                    uint8_t* data,unsigned count,unsigned bytes,unsigned command,uint32* actual) {
    *actual=0;
    do {
        unsigned n=count>USB_IO_BYTES/bytes?USB_IO_BYTES/bytes:count;
        unsigned size=command==UP_SYNC?0:n*bytes,at=0,last=UINT32_MAX,status=UP_RETRY;
        uint8_t* buffer=size?batch_buffer(b,data,size,command==UP_WRITE):0;
        unsigned id=b->next_id,epoch=SD_PORT_READ(UP_EPOCH);
        if(SD_PORT_READ(UP_STATE)!=UP_IDLE)return TDERR_NotSpecified;
        for(unsigned tries=0;tries<1000 && status==UP_RETRY;tries++) {
            if(size) {volatile uint8_t* v=buffer;if(command==UP_WRITE) {(void)v[0];(void)v[at];(void)v[size-1];}
                else {v[0]=v[0];v[at]=v[at];v[size-1]=v[size-1];}}
            SD_PORT_WRITE(UP_SELECT,unit);SD_PORT_WRITE(UP_EXPECT,token);
            SD_PORT_WRITE(UP_LBA,(uint32_t)lba);SD_PORT_WRITE(UP_LBA_HI,(uint32_t)(lba>>32));
            SD_PORT_WRITE(UP_COUNT,n);SD_PORT_WRITE(UP_BUFFER,(uint32_t)(uintptr_t)buffer);
            SD_PORT_WRITE(UP_REQUEST,id);__sync_synchronize();SD_PORT_WRITE(UP_COMMAND,command);
            status=SD_PORT_READ(UP_COMMAND);
            if(status==UP_RETRY)retry_buffer(b,data,size,command==UP_WRITE,&buffer,&at,&last);
        }
        if(status!=UP_ACCEPTED)return exec_error(status==UP_OK?UP_IO:status);
        b->waiting=1;
        for(int first=1;;first=0) {
            /* WAIT spins on the ARM side for up to USB_WAIT_US; VBlank only covers longer batches. */
            unsigned state=SD_PORT_READ(first?UP_WAIT:UP_STATE);__sync_synchronize();
            if(epoch!=SD_PORT_READ(UP_EPOCH) || state==UP_CLOSED) {b->waiting=0;return TDERR_NotSpecified;}
            if(state==UP_FINISHED && SD_PORT_READ(UP_DONE)==id)break;
            /* Existing VBlank signal is the completion fallback: no bus IRQ. */
            b->exec->Wait(SELF(b->exec) b->wake_mask);
        }
        b->waiting=0;status=SD_PORT_READ(UP_RESULT);
        if(!status && command==UP_READ) {
            status=UP_RETRY;at=0;last=UINT32_MAX;
            for(unsigned tries=0;tries<1000 && status==UP_RETRY;tries++) {
                volatile uint8_t* v=buffer;v[0]=v[0];v[at]=v[at];v[size-1]=v[size-1];
                SD_PORT_WRITE(UP_COMMAND,UP_COLLECT);status=SD_PORT_READ(UP_COMMAND);
                if(status==UP_RETRY && retry_buffer(b,data,size,0,&buffer,&at,&last))
                    SD_PORT_WRITE(UP_BUFFER,(uint32_t)(uintptr_t)buffer);
            }
        }
        SD_PORT_WRITE(UP_RETIRE,id | (status?0x80000000u:0));__sync_synchronize();
        if(SD_PORT_READ(UP_STATE)!=UP_IDLE)return TDERR_NotSpecified;
        b->next_id=id==0x7fffffff?1:id+1;
        if(status)return exec_error(status);
        if(command==UP_SYNC)return 0;
        if(command==UP_READ && buffer!=data)b->exec->CopyMem(SELF(b->exec) buffer,data,size);
        *actual+=size;count-=n;lba+=n;data+=size;
    } while(count);
    return 0;
}
static const uint16 commands[]={CMD_READ,CMD_WRITE,CMD_UPDATE,CMD_CLEAR,TD_MOTOR,TD_SEEK,
    TD_CHANGENUM,TD_CHANGESTATE,TD_PROTSTATUS,TD_GETGEOMETRY,TD_ADDCHANGEINT,TD_REMCHANGEINT,
    TD_READ64,TD_WRITE64,NSCMD_TD_READ64,NSCMD_TD_WRITE64,NSCMD_DEVICEQUERY,NSCMD_TD_GETGEOMETRY64,HD_SCSICMD,0};
static int dispatch(struct sd_base* b,struct IOStdReq* io,int prepare) {
    /* Preparation is pointer validation/pinning only. No MMIO from BeginIO. */
    if(prepare)return 0;
    struct usb_unit* u=(struct usb_unit*)io->io_Unit;struct media m;unit_snapshot(u,&m);
    unsigned high=io->io_Actual;io->io_Actual=0;
    switch(io->io_Command) {
    case TD_CHANGENUM:io->io_Actual=m.change;return 0;
    case TD_CHANGESTATE:io->io_Actual=!(m.flags&1);return 0;
    case TD_PROTSTATUS:io->io_Actual=!!(m.flags&2);return 0;
    case CMD_CLEAR:case TD_MOTOR:case TD_SEEK:case TD_SEEK64:case NSCMD_TD_SEEK64:return 0;
    case NSCMD_DEVICEQUERY: {
        struct NSDeviceQueryResult* q=io->io_Data;
        if(!q || io->io_Length<sizeof(*q))return IOERR_BADLENGTH;
        q->DevQueryFormat=0;q->SizeAvailable=sizeof(*q);q->DeviceType=NSDEVTYPE_TRACKDISK;
        q->DeviceSubType=0;q->SupportedCommands=(uint16*)commands;io->io_Actual=sizeof(*q);return 0;
    }
    case NSCMD_TD_GETGEOMETRY64: {
        struct DriveGeometry64* g=io->io_Data;
        if(!g || io->io_Length<sizeof(*g))return IOERR_BADLENGTH;
        if(!(m.flags&1))return TDERR_DiskChanged;
        g->dg_SectorSize=m.bytes;g->dg_Reserved1=0;g->dg_TotalSectors=m.blocks;
        g->dg_BufMemTags=0;g->dg_DeviceType=DG_DIRECT_ACCESS;g->dg_Flags=1;g->dg_Reserved2=0;
        io->io_Actual=sizeof(*g);return 0;
    }
    case TD_GETGEOMETRY: {
        struct DriveGeometry* g=io->io_Data;
        if(!g || io->io_Length<sizeof(*g))return IOERR_BADLENGTH;
        if(!(m.flags&1))return TDERR_DiskChanged;
        g->dg_SectorSize=m.bytes;g->dg_TotalSectors=m.blocks>UINT32_MAX?UINT32_MAX:(uint32_t)m.blocks;
        g->dg_Cylinders=g->dg_TotalSectors;g->dg_CylSectors=g->dg_Heads=g->dg_TrackSectors=1;
        g->dg_BufMemType=MEMF_PUBLIC;g->dg_DeviceType=DG_DIRECT_ACCESS;g->dg_Flags=1;g->dg_Reserved=0;
        io->io_Actual=sizeof(*g);return 0;
    }
    case HD_SCSICMD: {
        struct SCSICmd* c=io->io_Data;
        if(!c || io->io_Length<sizeof(*c) || !c->scsi_Command || c->scsi_CmdLength<6)return IOERR_BADLENGTH;
        c->scsi_Actual=c->scsi_CmdActual=c->scsi_Status=c->scsi_SenseActual=0;
        if(c->scsi_Command[0]!=0x12 || (c->scsi_Command[1]&3))return IOERR_NOCMD;
        unsigned n=c->scsi_Command[4];if(n>36)n=36;if(n>c->scsi_Length)n=c->scsi_Length;
        if(n && !c->scsi_Data)return IOERR_BADADDRESS;
        usbCopy(c->scsi_Data,m.inquiry,n);c->scsi_Actual=n;c->scsi_CmdActual=6;return 0;
    }
    }
    if(!(m.flags&1))return TDERR_DiskChanged;
    if(io->io_Command==CMD_UPDATE) {
        if(m.flags&2)return 0; /* read-only probe never issues storage commands */
        return transfer(b,u->number,m.change,0,0,0,m.bytes,UP_SYNC,&io->io_Actual);
    }
    int write=io->io_Command==CMD_WRITE || io->io_Command==TD_WRITE64 || io->io_Command==NSCMD_TD_WRITE64;
    int wide=io->io_Command==TD_READ64 || io->io_Command==TD_WRITE64 ||
             io->io_Command==NSCMD_TD_READ64 || io->io_Command==NSCMD_TD_WRITE64;
    if(!write && io->io_Command!=CMD_READ && io->io_Command!=TD_READ64 && io->io_Command!=NSCMD_TD_READ64)return IOERR_NOCMD;
    uint64_t off=(uint64_t)(wide?high:0)<<32|io->io_Offset;
    if(!m.bytes || off%m.bytes || io->io_Length%m.bytes || off/m.bytes>m.blocks ||
        io->io_Length/m.bytes>m.blocks-off/m.bytes)return IOERR_BADLENGTH;
    if(io->io_Length && !io->io_Data)return IOERR_BADADDRESS;
    if(write && (m.flags&2))return TDERR_WriteProt;
    if(!io->io_Length)return 0;
    return transfer(b,u->number,m.change,off/m.bytes,io->io_Data,io->io_Length/m.bytes,m.bytes,
                    write?UP_WRITE:UP_READ,&io->io_Actual);
}
static int pin(struct sd_base *b, struct sd_work *w, APTR address, uint32_t size)
{
    if (!size) return 1;
    if (!address || (uintptr_t)address > UINTPTR_MAX - (size - 1)) return 0;
    /* memory which LockMem refuses is used unpinned, as in 1.3 (bench: the SCSICmd of the very first
     * request of the mounter is refused). Ceiling: with a swap partition on this card such a page could be paged
     * out under the unit task; then refuse the request here or bounce it. */
    if (!b->exec->LockMem(SELF(b->exec) address, size)) {
        return 1;
    }
    w->pins[w->pin_count].address = address;
    w->pins[w->pin_count++].size = size;
    return 1;
}

static void finish_work(struct sd_base *b, struct sd_work *w)
{
    struct IOStdReq *io = w->request;
    io->io_Actual = w->io.io_Actual;
    io->io_Error = w->io.io_Error;
    if (io->io_Command == HD_SCSICMD && w->io.io_Data == &w->scsi) {
        struct SCSICmd *c = io->io_Data;
        c->scsi_Actual = w->scsi.scsi_Actual;
        c->scsi_CmdActual = w->scsi.scsi_CmdActual;
        c->scsi_Status = w->scsi.scsi_Status;
        c->scsi_SenseActual = w->scsi.scsi_SenseActual;
    }
    /* Unlock and reply only in task context, and never under the queue lock. */
    while (w->pin_count) {
        --w->pin_count;
        b->exec->UnlockMem(SELF(b->exec) w->pins[w->pin_count].address, w->pins[w->pin_count].size);
    }
    b->exec->ObtainSemaphore(SELF(b->exec) &b->lock);
    w->state = 0;
    b->exec->ReleaseSemaphore(SELF(b->exec) &b->lock);
}

static int enqueue(struct sd_base *b, struct IOStdReq *io)
{
    struct ExecIFace *exec = b->exec;
    struct sd_work *w = 0;
    exec->ObtainSemaphore(SELF(exec) &b->lock);
    for (unsigned i = 0; i < SD_REQUESTS; ++i)
        if (!b->work[i].state) { w = &b->work[i]; w->state = 1; break; }
    exec->ReleaseSemaphore(SELF(exec) &b->lock);
    if (!w) { io->io_Actual = 0; io->io_Error = TDERR_NotSpecified; return 0; }
    w->request = io;
    w->pin_count = 0;
    w->media_change=__atomic_load_n(&((struct usb_unit*)io->io_Unit)->change,__ATOMIC_ACQUIRE);
    exec->CopyMem(SELF(exec) io, &w->io, sizeof(w->io));
    uint32_t high = io->io_Actual;
    int error = IOERR_BADADDRESS;
    if (!pin(b, w, io, sizeof(*io))) goto failed;
    if (io->io_Command == HD_SCSICMD && io->io_Data) {
        struct SCSICmd *c = io->io_Data;
        if (!pin(b, w, c, sizeof(*c))) goto failed;
        exec->CopyMem(SELF(exec) c, &w->scsi, sizeof(w->scsi));
        w->io.io_Data = &w->scsi;
        w->scsi.scsi_Actual = w->scsi.scsi_CmdActual = w->scsi.scsi_Status = w->scsi.scsi_SenseActual = 0;
        if (c->scsi_Command && c->scsi_CmdLength) {
            if (!pin(b, w, c->scsi_Command, c->scsi_CmdLength)) goto failed;
            unsigned n = c->scsi_CmdLength < sizeof(w->cdb) ? c->scsi_CmdLength : sizeof(w->cdb);
            exec->CopyMem(SELF(exec) c->scsi_Command, w->cdb, n);
            w->scsi.scsi_Command = w->cdb;
        }
        if ((c->scsi_Flags & SCSIF_AUTOSENSE) && c->scsi_SenseData &&
            !pin(b, w, c->scsi_SenseData, c->scsi_SenseLength < 18 ? c->scsi_SenseLength : 18)) goto failed;
    }
    error = dispatch(b, &w->io, 1);
    if (error) goto failed;
    error = IOERR_BADADDRESS;
    if (io->io_Command == HD_SCSICMD) {
        if (w->scsi.scsi_Data && !pin(b, w, w->scsi.scsi_Data, w->scsi.scsi_Length)) goto failed;
    } else if(io->io_Data && io->io_Length) {
        if (!pin(b, w, io->io_Data, io->io_Length)) goto failed;
    }
    w->io.io_Actual = high; /* TD64 input survives validation and queueing. */
    io->io_Error = 0;
    io->io_Flags &= ~IOF_QUICK;
    io->io_Message.mn_Node.ln_Type = NT_MESSAGE;
    w->message.mn_Node.ln_Type = NT_MESSAGE;
    exec->ObtainSemaphore(SELF(exec) &b->lock);
    w->state = 2;
    exec->AddTail(SELF(exec) &b->port.mp_MsgList, &w->message.mn_Node);
    exec->ReleaseSemaphore(SELF(exec) &b->lock);
    exec->Signal(SELF(exec) b->worker, b->wake_mask);
    return 1;
failed:
    w->io.io_Actual = 0;
    w->io.io_Error = error;
    finish_work(b, w);
    return 0;
}

/* One dequeue/active transition arbitrates AbortIO; the active request keeps
 * ownership through every batch. Cancellation has its own task-cleanup queue. */
static int service_one(struct sd_base *b)
{
    struct ExecIFace *exec = b->exec;
    exec->ObtainSemaphore(SELF(exec) &b->lock);
    struct sd_work *w = (struct sd_work *)exec->RemHead(SELF(exec) &b->cancelled);
    int cancelled = w != 0;
    if (!w) w = (struct sd_work *)exec->RemHead(SELF(exec) &b->port.mp_MsgList);
    if (w) w->state = 3;
    exec->ReleaseSemaphore(SELF(exec) &b->lock);
    if (!w) return 0;
    struct IOStdReq *io = w->request;
    SD_MARK(2);
    if (cancelled) {
        w->io.io_Actual = 0;
        w->io.io_Error = IOERR_ABORTED;
        if (w->io.io_Command == HD_SCSICMD) w->scsi.scsi_Actual = 0;
    } else {
        unsigned cmd=w->io.io_Command;
        int fenced=cmd==CMD_READ || cmd==CMD_WRITE || cmd==TD_READ64 || cmd==TD_WRITE64 ||
            cmd==NSCMD_TD_READ64 || cmd==NSCMD_TD_WRITE64 || cmd==CMD_UPDATE;
        struct media m;unit_snapshot((struct usb_unit*)w->io.io_Unit,&m);
        w->io.io_Error=fenced && w->media_change!=m.change?TDERR_DiskChanged:dispatch(b,&w->io,0);
    }
    finish_work(b, w);
    SD_MARK(3);
    exec->ReplyMsg(SELF(exec) &io->io_Message);
    SD_MARK(4);
    return 1;
}

static void notify_changes(struct sd_base* b,struct usb_unit* u) {
    b->exec->ObtainSemaphore(SELF(b->exec) &b->lock);
    for(unsigned i=0;i<32;i++)if(b->change[i] && b->change[i]->io_Unit==&u->unit) {
        struct IOStdReq* req=(struct IOStdReq*)b->change[i];
        b->exec->Cause(SELF(b->exec) (struct Interrupt*)req->io_Data);
    }
    b->exec->ReleaseSemaphore(SELF(b->exec) &b->lock);
}
/* Mounter owns an incarnation, never the reusable public LUN slot. Its documented
 * DenounceDevice contract forbids reusing a unit still held by filesystem clients.
 * Alias numbers are monotonically unique; storage is recycled only after close,
 * no change requests and no queued/preparing work. No filesystem code here. */
static int alias_busy(struct sd_base* b,struct usb_unit* u) {
    if(u->opens)return 1;
    for(unsigned i=0;i<32;i++)if(b->change[i] && b->change[i]->io_Unit==&u->unit)return 1;
    for(unsigned i=0;i<SD_REQUESTS;i++)if(b->work[i].state &&
        (b->work[i].state==1 || b->work[i].io.io_Unit==&u->unit))return 1;
    return 0;
}
static void automount(struct sd_base* b) {
    if(!USB_AUTOMOUNT)return;
    struct ExecIFace* e=b->exec;
    if(!b->mounter) {
        struct Library* lib=e->OpenLibrary(SELF(e) "mounter.library",0);
        if(!lib)return;
        b->mounter=(struct MounterIFace*)e->GetInterface(SELF(e) lib,"main",1,0);
        if(!b->mounter) {e->CloseLibrary(SELF(e) lib);return;}
        b->mounter_base=lib; /* resident task owns the interface until reboot */
    }
    for(unsigned i=USB_UNITS;i<USB_DEVICE_UNITS;i++) {
        struct usb_unit* u=&b->units[i];struct usb_unit* physical=&b->units[u->number];
        if(!u->alias || !u->active)continue;
        if(!physical->present || u->token!=physical->change) {
            e->ObtainSemaphore(SELF(e) &b->lock);u->active=0;u->present=0;__atomic_add_fetch(&u->change,1,__ATOMIC_RELEASE);
            e->ReleaseSemaphore(SELF(e) &b->lock);
            notify_changes(b,u);
            if(u->announced)b->mounter->DenounceDevice(SELF(b->mounter) DEVICE_NAME,u->alias_id);
            u->announced=0;
        }
    }
    for(unsigned n=0;n<USB_UNITS;n++) {
        struct usb_unit* physical=&b->units[n];if(!physical->present)continue;
        struct usb_unit* u=0;
        for(unsigned i=USB_UNITS;i<USB_DEVICE_UNITS;i++)
            if(b->units[i].active && b->units[i].number==n) {u=&b->units[i];break;}
        if(!u) {
            e->ObtainSemaphore(SELF(e) &b->lock);
            for(unsigned i=USB_UNITS;i<USB_DEVICE_UNITS;i++)if(!b->units[i].active && !alias_busy(b,&b->units[i])) {
                u=&b->units[i];break;
            }
            if(u) {
                if(b->next_alias<USB_UNITS)b->next_alias=USB_UNITS;
                if(b->next_alias>=0x7fffffffu)u=0; /* fail closed on namespace exhaustion */
                else {
                    u->alias=1;u->number=n;u->alias_id=b->next_alias++;
                    u->token=physical->change;__atomic_store_n(&u->change,physical->change,__ATOMIC_RELEASE);u->active=u->present=1;u->announced=0;
                    usbCopy(u->inquiry,physical->inquiry,36);
                }
            }
            e->ReleaseSemaphore(SELF(e) &b->lock);
        }
        if(u && !u->announced) {
            struct TagItem tags[]={{MNTA_DosNamePrefixHint,(uintptr_t)"USB"},{TAG_END,0}};
            u->announced=b->mounter->AnnounceDevice(SELF(b->mounter) DEVICE_NAME,u->alias_id,tags);
        }
    }
}
static void poll_changes(struct sd_base* b) {
    unsigned change=SD_PORT_READ(UP_GLOBAL_CHANGE);
    if(change!=b->global_change) {
        b->global_change=change;
        unsigned units=SD_PORT_READ(UP_UNITS);if(units>USB_UNITS)units=USB_UNITS;
        for(unsigned n=0;n<units;n++) {
            struct media m;snapshot(n,&m);struct usb_unit* u=&b->units[n];
            u->present=m.flags&1;usbCopy(u->inquiry,m.inquiry,36);
            if(m.change==__atomic_load_n(&u->change,__ATOMIC_ACQUIRE))continue;
            __atomic_store_n(&u->change,m.change,__ATOMIC_RELEASE);notify_changes(b,u);
        }
    }
    automount(b);
}
static uint32 vblank_interrupt(struct ExceptionContext* context,struct ExecBase* sysbase,APTR data) {
    struct sd_base* b=data;(void)context;(void)sysbase;
    if(++b->ticks>=15) {b->ticks=0;__atomic_store_n(&b->poll_due,1,__ATOMIC_RELEASE);}
    if(b->waiting || __atomic_load_n(&b->poll_due,__ATOMIC_ACQUIRE))
        b->exec->Signal(SELF(b->exec) b->worker,b->wake_mask);
    return 0;
}
static void unit_task(struct sd_base* b) {
    struct ExecIFace* e=b->exec;int bit=e->AllocSignal(SELF(e) -1);
    if(bit>=0) {
        b->worker=e->FindTask(SELF(e) 0);b->wake_mask=1u<<bit;b->next_id=1;
        b->port.mp_Node.ln_Type=NT_MSGPORT;b->port.mp_Flags=PA_SIGNAL;b->port.mp_SigBit=bit;b->port.mp_SigTask=b->worker;
        e->NewList(SELF(e) &b->port.mp_MsgList);e->NewList(SELF(e) &b->cancelled);
        b->vblank.is_Node.ln_Type=NT_INTERRUPT;b->vblank.is_Node.ln_Name=(STRPTR)DEVICE_NAME;
        b->vblank.is_Data=b;b->vblank.is_Code=(VOID (*)())(APTR)vblank_interrupt;
        SD_PORT_WRITE(UP_COMMAND,UP_RESET);
        e->AddIntServer(SELF(e) INTB_VERTB,&b->vblank);b->async=1;
    }
    int ready=b->async;e->Signal(SELF(e) b->opener,b->startup_signal);
    if(!ready)return;
    for(;;) {
        if(__atomic_exchange_n(&b->poll_due,0,__ATOMIC_ACQ_REL))poll_changes(b);
        if(service_one(b))continue;
        e->Wait(SELF(e) b->wake_mask);
    }
}
static struct sd_base* init(struct sd_base* b,BPTR segment,struct ExecIFace* e) {
    if(SD_PORT_READ(UP_ID)!=USB_PORT_MAGIC || SD_PORT_READ(UP_CAPS)!=USB_PORT_CAPS)return 0;
    b->exec=e;b->segment=segment;
    struct Library* l=&b->device.dd_Library;l->lib_Node.ln_Type=NT_DEVICE;l->lib_Node.ln_Name=(STRPTR)DEVICE_NAME;
    l->lib_Flags=LIBF_CHANGED|LIBF_SUMUSED;l->lib_Version=1;l->lib_Revision=0;l->lib_IdString=(STRPTR)DEVICE_NAME " 1.0";
    e->InitSemaphore(SELF(e) &b->lock);
    for(unsigned i=0;i<USB_UNITS;i++)b->units[i].number=i;
    const struct TagItem tags[]={{AVT_Type,MEMF_SHARED},{AVT_Alignment,4096},{AVT_Lock,1},{TAG_END,0}};
    b->bounce_sectors=USB_IO_BYTES/512;b->bounce=e->AllocVecTagList(SELF(e) USB_IO_BYTES,tags);
    if(!b->bounce)return 0;
    if(e->TypeOfMem(SELF(e) b->bounce)&MEMF_CHIP)goto fail;
    int bit=e->AllocSignal(SELF(e) -1);if(bit<0)goto fail;
    b->startup_signal=1u<<bit;b->opener=e->FindTask(SELF(e) 0);
    struct TagItem task_tags[]={{AT_Param1,(uintptr_t)b},{TAG_END,0}};
    b->task=e->CreateTask(SELF(e) DEVICE_NAME,5,unit_task,16384,task_tags);
    if(b->task)e->Wait(SELF(e) b->startup_signal);
    e->FreeSignal(SELF(e) bit);
    if(!b->async)goto fail;
    return b;
fail:
    e->FreeVec(SELF(e) b->bounce);b->bounce=0;return 0;
}
static uint32 obtain(struct DeviceManagerInterface* self) {return __sync_fetch_and_add(&self->Data.RefCount,1);}
static uint32 release(struct DeviceManagerInterface* self) {return __sync_fetch_and_sub(&self->Data.RefCount,1);}
static void open_unit(struct DeviceManagerInterface* self,struct IORequest* io,uint32 unit,uint32 flags) {
    struct sd_base* b=(struct sd_base*)self->Data.LibBase;(void)flags;io->io_Error=IOERR_OPENFAIL;
    b->exec->ObtainSemaphore(SELF(b->exec) &b->lock);
    struct usb_unit* u=unit<USB_UNITS?&b->units[unit]:0;
    if(!u)for(unsigned i=USB_UNITS;i<USB_DEVICE_UNITS;i++)
        if(b->units[i].active && b->units[i].alias_id==unit) {u=&b->units[i];break;}
    if(u) {
        b->device.dd_Library.lib_OpenCnt++;u->opens++;
        io->io_Device=&b->device;io->io_Unit=&u->unit;io->io_Error=0;
    }
    b->exec->ReleaseSemaphore(SELF(b->exec) &b->lock);
}
static APTR expunge(struct DeviceManagerInterface* self) {(void)self;return 0;} /* resident worker */
static APTR close_unit(struct DeviceManagerInterface* self,struct IORequest* io) {
    struct sd_base* b=(struct sd_base*)self->Data.LibBase;struct ExecIFace* e=b->exec;
    /* FIFO flush through the same device task; close never replays a write. */
    int bit=e->AllocSignal(SELF(e) -1);
    if(bit>=0) {
        struct MsgPort port;usbZero(&port,sizeof(port));port.mp_Node.ln_Type=NT_MSGPORT;
        port.mp_Flags=PA_SIGNAL;port.mp_SigBit=bit;port.mp_SigTask=e->FindTask(SELF(e) 0);
        e->NewList(SELF(e) &port.mp_MsgList);
        struct IOStdReq flush;usbZero(&flush,sizeof(flush));flush.io_Message.mn_ReplyPort=&port;
        flush.io_Message.mn_Length=sizeof(flush);flush.io_Device=io->io_Device;flush.io_Unit=io->io_Unit;
        flush.io_Command=CMD_UPDATE;e->DoIO(SELF(e) (struct IORequest*)&flush);
        io->io_Error=flush.io_Error;e->FreeSignal(SELF(e) bit);
    } else io->io_Error=TDERR_NotSpecified;
    e->ObtainSemaphore(SELF(e) &b->lock);
    ((struct usb_unit*)io->io_Unit)->opens--;b->device.dd_Library.lib_OpenCnt--;
    io->io_Unit=0;io->io_Device=0;e->ReleaseSemaphore(SELF(e) &b->lock);return 0;
}
static int valid_unit(struct sd_base* b,struct Unit* u) {
    for(unsigned i=0;i<USB_DEVICE_UNITS;i++)if(u==&b->units[i].unit)return 1;
    return 0;
}
static int change_slot(struct sd_base* b,struct IORequest* req,struct IORequest* with) {
    int found=0,spare=-1;struct ExecIFace* e=b->exec;e->ObtainSemaphore(SELF(e) &b->lock);
    for(unsigned i=0;i<32;i++) {
        if(b->change[i]==req) {b->change[i]=with;found=1;}
        else if(!b->change[i] && spare<0)spare=i;
    }
    if(!found && with && spare>=0) {b->change[spare]=with;found=1;}
    e->ReleaseSemaphore(SELF(e) &b->lock);return found;
}
static void begin_io(struct DeviceManagerInterface* self,struct IORequest* req) {
    struct sd_base* b=(struct sd_base*)self->Data.LibBase;struct IOStdReq* io=(struct IOStdReq*)req;
    if(!valid_unit(b,req->io_Unit))req->io_Error=IOERR_OPENFAIL;
    else if(req->io_Command==HD_SCSICMD && (!io->io_Data || io->io_Length<sizeof(struct SCSICmd))) {
        req->io_Error=IOERR_BADLENGTH;io->io_Actual=0;
    } else if(req->io_Command==TD_ADDCHANGEINT) {
        if(io->io_Data && change_slot(b,req,req)) {req->io_Flags&=~IOF_QUICK;req->io_Error=0;return;}
        req->io_Error=TDERR_NotSpecified;
    } else if(req->io_Command==TD_REMCHANGEINT) {change_slot(b,req,0);req->io_Error=0;io->io_Actual=0;}
    else if(enqueue(b,io))return;
    if(!(req->io_Flags&IOF_QUICK))b->exec->ReplyMsg(SELF(b->exec) &req->io_Message);
}
static void abort_io(struct DeviceManagerInterface *self, struct IORequest *io)
{
    struct sd_base *base = (struct sd_base *)self->Data.LibBase;
    if (base->async) {
        base->exec->ObtainSemaphore(SELF(base->exec) &base->lock);
        for (unsigned i = 0; i < SD_REQUESTS; ++i) {
            struct sd_work *w = &base->work[i];
            if (w->state == 2 && w->request == (struct IOStdReq *)io) {
                base->exec->Remove(SELF(base->exec) &w->message.mn_Node);
                w->state = 4;
                base->exec->AddTail(SELF(base->exec) &base->cancelled, &w->message.mn_Node);
                break;
            }
        }
        base->exec->ReleaseSemaphore(SELF(base->exec) &base->lock);
        base->exec->Signal(SELF(base->exec) base->worker, base->wake_mask);
    }
    if (!change_slot(base, io, 0))
        return;
    io->io_Error = IOERR_ABORTED;
    base->exec->ReplyMsg(SELF(base->exec) &io->io_Message);
}

static const APTR vectors[] = {
    (APTR)obtain, (APTR)release, 0, 0, (APTR)open_unit, (APTR)close_unit,
    (APTR)expunge, 0, (APTR)begin_io, (APTR)abort_io, (APTR)-1
};
static const struct TagItem manager[] = {
    { MIT_Name, (uintptr_t)"__device" }, { MIT_VectorTable, (uintptr_t)vectors },
    { MIT_Version, 1 }, { TAG_END, 0 }
};
static const struct TagItem * const interfaces[] = { manager, 0 };
static const struct TagItem create[] = {
    { CLT_DataSize, sizeof(struct sd_base) }, { CLT_Interfaces, (uintptr_t)interfaces },
    { CLT_InitFunc, (uintptr_t)init }, { TAG_END, 0 }
};
const struct Resident resident = {
    RTC_MATCHWORD, (struct Resident *)&resident, (APTR)(&resident + 1),
    /* RTF_COLDSTART, priority 10: as a module of the OS4 Kickstart the device
     * has to be there before diskboot looks for partitions. */
    RTF_NATIVE | RTF_AUTOINIT | RTF_COLDSTART, 1, NT_DEVICE, 10, (STRPTR)DEVICE_NAME,
    (STRPTR)DEVICE_NAME " 1.0", (APTR)create
};

int _start(void) { return 20; } /* Accidental execution from Shell. */
