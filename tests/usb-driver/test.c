/* SPDX-License-Identifier: MPL-2.0 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../usb-host/model.h"
static uint32_t port_read(unsigned);
static void port_write(unsigned,uint32_t);
#define SD_PORT_READ(r) port_read(r)
#define SD_PORT_WRITE(r,v) port_write(r,v)
#define _start usb_device_start
#include "../../drivers/usb/os4_device.c"
#undef _start
static struct UsbPort port;
static struct Model model;
static struct UsbStorage storage;
static struct sd_base base;
static struct DeviceManagerInterface iface;
static struct Task worker;
static uint8_t bounce[USB_IO_BYTES] __attribute__((aligned(4096)));
static uint8_t data[USB_IO_BYTES*3+4096] __attribute__((aligned(4096)));
static unsigned replies,pins,unpins,causes,mmio,waits;
static int chip,missing,collect_miss,refuse_pin;
static struct IORequest* active_abort;
static void* translate(uint32_t address,int write) {
    (void)write;
    uint32_t d=address-(uint32_t)(uintptr_t)data,b=address-(uint32_t)(uintptr_t)bounce;
    if(b<sizeof(bounce))return bounce+b;
    if(d<sizeof(data) && !missing && !(collect_miss && port.state==UP_FINISHED))return data+d;
    return 0;
}
static uint32_t port_read(unsigned r) {mmio++;return usbPortAccess(&port,4*r,4,0,0);}
static void port_write(unsigned r,uint32_t v) {mmio++;usbPortAccess(&port,4*r,4,1,v);}
static void sem_init(struct ExecIFace* e,struct SignalSemaphore* s) {(void)e;s->held=0;}
static void sem_get(struct ExecIFace* e,struct SignalSemaphore* s) {(void)e;assert(!s->held);s->held=1;}
static void sem_put(struct ExecIFace* e,struct SignalSemaphore* s) {(void)e;assert(s->held);s->held=0;}
static void new_list(struct ExecIFace* e,struct List* l) {(void)e;l->lh_Head=(struct Node*)&l->lh_Tail;l->lh_Tail=0;l->lh_TailPred=(struct Node*)l;}
static void add_tail(struct ExecIFace* e,struct List* l,struct Node* n) {(void)e;n->ln_Succ=(struct Node*)&l->lh_Tail;n->ln_Pred=l->lh_TailPred;l->lh_TailPred->ln_Succ=n;l->lh_TailPred=n;}
static void remove_node(struct ExecIFace* e,struct Node* n) {(void)e;n->ln_Pred->ln_Succ=n->ln_Succ;n->ln_Succ->ln_Pred=n->ln_Pred;}
static struct Node* rem_head(struct ExecIFace* e,struct List* l) {struct Node* n=l->lh_Head;if(!n->ln_Succ)return 0;remove_node(e,n);return n;}
static void copy_mem(struct ExecIFace* e,const void* a,void* b,ULONG n) {(void)e;memcpy(b,a,n);}
static BOOL pin_mem(struct ExecIFace* e,APTR a,ULONG n) {(void)e;assert(a && n);if(refuse_pin)return 0;pins++;return 1;}
static void unpin_mem(struct ExecIFace* e,APTR a,ULONG n) {(void)e;assert(a && n);unpins++;}
static ULONG type_mem(struct ExecIFace* e,const void* a) {(void)e;return chip && (const uint8_t*)a>=data && (const uint8_t*)a<data+sizeof(data)?MEMF_CHIP:MEMF_SHARED;}
static void signal_task(struct ExecIFace* e,struct Task* t,ULONG m) {(void)e;(void)t;(void)m;}
static ULONG wait_task(struct ExecIFace* e,ULONG m) {
    (void)e;waits++;
    if(active_abort) {abort_io(&iface,active_abort);active_abort=0;}
    usbPortStep(&port);return m;
}
static void reply(struct ExecIFace* e,struct Message* m) {(void)e;assert(!base.lock.held);replies++;m->mn_Node.ln_Type=NT_REPLYMSG;}
static void cause(struct ExecIFace* e,struct Interrupt* i) {(void)e;assert(i);causes++;}
static int alloc_signal(struct ExecIFace* e,int n) {(void)e;(void)n;return 7;}
static void free_signal(struct ExecIFace* e,int n) {(void)e;(void)n;}
static struct Task* find_task(struct ExecIFace* e,STRPTR s) {(void)e;(void)s;return &worker;}
static int8_t do_io(struct ExecIFace* e,struct IORequest* io) {(void)e;begin_io(&iface,io);assert(service_one(&base));return io->io_Error;}
static struct Library* open_lib(struct ExecIFace* e,const char* name,ULONG v) {(void)e;(void)name;(void)v;return 0;}
static struct ExecIFace exec={.OpenLibrary=open_lib,.InitSemaphore=sem_init,.ObtainSemaphore=sem_get,.ReleaseSemaphore=sem_put,
    .NewList=new_list,.AddTail=add_tail,.RemHead=rem_head,.Remove=remove_node,.CopyMem=copy_mem,
    .LockMem=pin_mem,.UnlockMem=unpin_mem,.TypeOfMem=type_mem,.Signal=signal_task,.Wait=wait_task,
    .ReplyMsg=reply,.Cause=cause,.AllocSignal=alloc_signal,.FreeSignal=free_signal,.FindTask=find_task,.DoIO=do_io};
static void refresh(void) {assert(!usbStorageScan(&storage));usbPortPublish(&port);poll_changes(&base);}
static struct IOStdReq request(unsigned unit,unsigned cmd,void* buffer,unsigned bytes,uint64_t offset) {
    struct IOStdReq io={0};io.io_Unit=&base.units[unit].unit;io.io_Device=&base.device;io.io_Command=cmd;
    io.io_Data=buffer;io.io_Length=bytes;io.io_Offset=(uint32_t)offset;io.io_Actual=offset>>32;return io;
}
static void run(struct IOStdReq* io) {unsigned before=replies;begin_io(&iface,(struct IORequest*)io);assert(service_one(&base));assert(replies==before+1);assert(pins==unpins);}
static void raw_submit(unsigned cmd,unsigned token,unsigned id) {
    port_write(UP_SELECT,0);port_write(UP_EXPECT,token);port_write(UP_LBA,0);port_write(UP_LBA_HI,0);
    port_write(UP_COUNT,1);port_write(UP_BUFFER,(uint32_t)(uintptr_t)data);port_write(UP_REQUEST,id);port_write(UP_COMMAND,cmd);
}
#include "mounter.c"
int main(void) {
    struct UsbHost* host;assert(!posix_memalign((void**)&host,65536,sizeof(*host)));
    modelInit(&model,host);struct UsbPlatform platform=modelPlatform(&model);assert(!usbHostInit(host,&platform));
    usbStorageInit(&storage,host);usbPortInit(&port,&storage,translate,0);
    base.exec=&exec;base.bounce=bounce;base.bounce_sectors=128;base.async=1;base.next_id=1;base.worker=&worker;base.wake_mask=128;
    iface.Data.LibBase=&base.device.dd_Library;new_list(&exec,&base.port.mp_MsgList);new_list(&exec,&base.cancelled);
    for(unsigned n=0;n<USB_UNITS;n++)base.units[n].number=n;
    modelConnect(&model,0,1);refresh();assert(port.next_unit==1 && port.unit[0].media.present);
    for(unsigned i=0;i<sizeof(data);i++)data[i]=(uint8_t)(i*17);
    clock_t benchmark=clock();unsigned bench_bytes=0;
    for(unsigned bs=512;bs<=4096;bs*=8) {
        model.dev[0].block_bytes=bs;assert(!usbStorageRefresh(&storage,0,0));usbPortPublish(&port);poll_changes(&base);
        for(unsigned mode=0;mode<4;mode++) {
            chip=mode==1;missing=mode==2;collect_miss=mode==3;
            unsigned bytes=USB_IO_BYTES*2+bs;uint8_t saved[USB_IO_BYTES*2+4096];memcpy(saved,data+3,bytes);
            struct IOStdReq io=request(0,TD_WRITE64,data+3,bytes,bs*7);run(&io);assert(!io.io_Error && io.io_Actual==bytes);
            memset(data+3,0,bytes);io=request(0,NSCMD_TD_READ64,data+3,bytes,bs*7);run(&io);
            assert(!io.io_Error && io.io_Actual==bytes && !memcmp(data+3,saved,bytes));bench_bytes+=2*bytes;
        }
    }
    printf("MEASURE guest-model bytes=%u cpu_ms=%.3f host_only=1\n",bench_bytes,(double)(clock()-benchmark)*1000/CLOCKS_PER_SEC);
    chip=missing=collect_miss=0;
    model.dev[0].blocks=UINT64_C(0x100000100);assert(!usbStorageRefresh(&storage,0,0));usbPortPublish(&port);poll_changes(&base);
    uint64_t wide_offset=UINT64_C(0x100000007)*4096;
    struct IOStdReq wide_io=request(0,TD_WRITE64,data,4096,wide_offset);run(&wide_io);
    assert(!wide_io.io_Error && model.dev[0].cdb[0]==0x8a);
    wide_io=request(0,NSCMD_TD_READ64,data,4096,wide_offset);run(&wide_io);
    assert(!wide_io.io_Error && model.dev[0].cdb[0]==0x88);
    puts("PASS TD64/NSD byte offsets beyond 32-bit LBA generate WRITE(16)/READ(16)");
    puts("PASS USB OS4 -> real async port -> xHCI/BOT file model: 512/4K, multibatch unaligned R/W, Chip RAM and submit/collect bounce");
    struct IOStdReq io=request(0,CMD_UPDATE,0,0,0);unsigned sync=model.dev[0].syncs;run(&io);
    assert(!io.io_Error && model.dev[0].syncs==sync+1);
    struct IORequest opened={0};open_unit(&iface,&opened,0,0);assert(!opened.io_Error);close_unit(&iface,&opened);assert(model.dev[0].syncs==sync+2);
    port.read_only=1;io=request(0,CMD_WRITE,data,4096,0);run(&io);assert(io.io_Error==TDERR_WriteProt);
    io=request(0,CMD_UPDATE,0,0,0);run(&io);assert(!io.io_Error && model.dev[0].syncs==sync+2);port.read_only=0;
    puts("PASS real cache flush on CMD_UPDATE/close; read-only blocks writes and suppresses SYNCHRONIZE CACHE");
    struct Interrupt irq={0};struct IOStdReq change=request(0,TD_ADDCHANGEINT,&irq,sizeof(irq),0);
    begin_io(&iface,(struct IORequest*)&change);unsigned old=base.units[0].change;
    io=request(0,CMD_WRITE,data,4096,0);begin_io(&iface,(struct IORequest*)&io);
    modelConnect(&model,0,0);refresh();assert(causes==1 && base.units[0].change!=old);
    modelConnect(&model,0,1);refresh();assert(causes==2 && port.next_unit==1);
    unsigned writes=model.dev[0].writes;assert(service_one(&base));assert(io.io_Error==TDERR_DiskChanged && model.dev[0].writes==writes);
    change.io_Command=TD_REMCHANGEINT;begin_io(&iface,(struct IORequest*)&change);
    modelConnect(&model,0,0);refresh();modelConnect(&model,0,1);refresh();assert(causes==2);
    puts("PASS stable unit, change counters/interrupt removal, queued write fenced across unplug/replacement");
    io=request(0,CMD_WRITE,data,4096,0);begin_io(&iface,(struct IORequest*)&io);abort_io(&iface,(struct IORequest*)&io);
    assert(service_one(&base));assert(io.io_Error==IOERR_ABORTED && model.dev[0].writes==writes);
    io=request(0,CMD_WRITE,data,4096,0);active_abort=(struct IORequest*)&io;run(&io);assert(!io.io_Error);
    assert(pins==unpins);refuse_pin=1;io=request(0,CMD_READ,data,4096,0);run(&io);assert(!io.io_Error);refuse_pin=0;
    puts("PASS queued AbortIO prevents transfer; active AbortIO completes once; pin/unpin and refused LockMem follow SD semantics");
    io=request(0,HD_SCSICMD,data,1,0);unsigned answered=replies;
    begin_io(&iface,(struct IORequest*)&io);assert(io.io_Error==IOERR_BADLENGTH && replies==answered+1 && !service_one(&base));
    io=request(0,HD_SCSICMD,0,0,0);begin_io(&iface,(struct IORequest*)&io);assert(io.io_Error==IOERR_BADLENGTH);
    puts("PASS malformed SCSI envelope rejected before copy/pin/queue");
    struct DriveGeometry g;io=request(0,TD_GETGEOMETRY,&g,sizeof(g),0);run(&io);assert(!io.io_Error && g.dg_SectorSize==4096 && g.dg_Flags==1);
    struct NSDeviceQueryResult q;io=request(0,NSCMD_DEVICEQUERY,&q,sizeof(q),0);run(&io);assert(!io.io_Error && q.SupportedCommands==commands);
    uint8_t inquiry[36],cdb[6]={0x12,0,0,0,36,0};struct SCSICmd sc={.scsi_Data=inquiry,.scsi_Length=36,.scsi_Command=cdb,.scsi_CmdLength=6};
    io=request(0,HD_SCSICMD,&sc,sizeof(sc),0);run(&io);assert(!io.io_Error && sc.scsi_Actual==36 && !memcmp(inquiry+8,"MODEL   ",8));
    unsigned before=mmio;for(unsigned i=0;i<1000;i++)poll_changes(&base);assert(mmio-before==1000);
    printf("MEASURE unchanged-media polls=1000 MMIO_reads=%u (4 reads/s NTSC, 3.33/s PAL)\n",mmio-before);
    puts("PASS geometry/removable/NSD/INQUIRY; idle polling costs one register read per interval");
    unsigned token=port.unit[0].media.change;raw_submit(UP_READ,token,100000);assert(port.status==UP_ACCEPTED);
    usbPortStep(&port);assert(port.state==UP_FINISHED);memset(data,0x55,4096);missing=1;
    port_write(UP_COMMAND,UP_COLLECT);assert(port.status==UP_RETRY && data[0]==0x55);
    missing=0;port_write(UP_BUFFER,(uint32_t)(uintptr_t)bounce);port_write(UP_COMMAND,UP_COLLECT);assert(!port.status);
    port_write(UP_RETIRE,100000);raw_submit(UP_WRITE,token,100000);assert(port.status==UP_RANGE);
    raw_submit(UP_WRITE,token+1,100001);assert(port.status==UP_ABSENT);
    raw_submit(UP_WRITE,token,100001);assert(port.status==UP_ACCEPTED);writes=model.dev[0].writes;
    port_write(UP_COMMAND,UP_RESET);usbPortStep(&port);assert(port.state==UP_IDLE && writes==model.dev[0].writes);
    puts("PASS preflight before copy, retained COLLECT, duplicate ID rejection, stale token rejection, reset cancels queued write");
    model.dev[1].max_lun=2;modelConnect(&model,1,1);assert(!usbStorageScan(&storage));
    storage.lun[1][1].present=0;storage.lun[1][1].blocks=0;storage.lun[1][1].block_bytes=0;
    usbPortPublish(&port);poll_changes(&base);assert(port.next_unit==4 && !port.unit[2].media.present);
    assert(port.unit[1].port==1 && port.unit[3].lun==2);
    refresh();assert(port.next_unit==4 && port.unit[2].media.present);
    modelConnect(&model,0,0);refresh();assert(port.unit[1].media.present);
    puts("PASS two devices/multi-LUN including empty reader slots; removal leaves other units present");
    mounter_tests();
    assert(!usbHostStop(host));modelDestroy(&model);free(host);return 0;
}
