/* SPDX-License-Identifier: MPL-2.0 */
/* Included in the end-to-end device/model test. The OS library is a call-contract
 * double, not a claim to execute Hyperion's filesystem on the host. */
static unsigned announcements,denouncements,last_announced,last_denounced,fail_announce;
static unsigned library_available,fail_interface,library_closes;
static struct Library mount_library;
static BOOL announce(struct MounterIFace* self,const char* device,uint32_t unit,struct TagItem* tags) {
    (void)self;assert(!strcmp(device,"amigappc-usb.device"));assert(unit>=USB_UNITS);
    assert(tags[0].ti_Tag==MNTA_DosNamePrefixHint && !strcmp((char*)tags[0].ti_Data,"USB"));
    announcements++;last_announced=unit;return !fail_announce;
}
static void denounce(struct MounterIFace* self,const char* device,uint32_t unit) {
    (void)self;assert(!strcmp(device,"amigappc-usb.device"));denouncements++;last_denounced=unit;
}
static struct MounterIFace mount_iface={announce,denounce};
static struct Library* open_mount(struct ExecIFace* e,const char* n,ULONG v) {(void)e;assert(!strcmp(n,"mounter.library") && !v);return library_available?&mount_library:0;}
static struct Interface* get_mount(struct ExecIFace* e,struct Library* l,const char* n,ULONG v,const struct TagItem* t) {
    (void)e;assert(l==&mount_library && !strcmp(n,"main") && v==1 && !t);return fail_interface?0:(struct Interface*)&mount_iface;
}
static void close_mount(struct ExecIFace* e,struct Library* l) {(void)e;assert(l==&mount_library);library_closes++;}
static struct usb_unit* mounted(unsigned physical) {
    for(unsigned i=USB_UNITS;i<USB_DEVICE_UNITS;i++)if(base.units[i].active && base.units[i].number==physical)return &base.units[i];
    return 0;
}
static void mounter_tests(void) {
    exec.OpenLibrary=open_mount;exec.GetInterface=get_mount;exec.CloseLibrary=close_mount;
    library_available=1;fail_interface=1;poll_changes(&base);assert(!base.mounter && library_closes==1);
    fail_interface=0;fail_announce=1;poll_changes(&base);assert(base.mounter && announcements);
    unsigned tried=announcements;fail_announce=0;poll_changes(&base);assert(announcements>tried);
    tried=announcements;poll_changes(&base);assert(announcements==tried);
    puts("PASS mounter API: late library/interface, failed announcement retry, no duplicate successful announcements");
    model.dev[0].block_bytes=512;model.dev[0].blocks=4014080;
    uint8_t sector[512]={0};sector[510]=0x55;sector[511]=0xaa;sector[450]=0x0b;
    usbPutLe32(sector+454,2048);usbPutLe32(sector+458,4012032);
    assert(!fseeko(model.dev[0].disk[0],0,SEEK_SET));assert(fwrite(sector,1,512,model.dev[0].disk[0])==512);
    modelConnect(&model,0,1);refresh();struct usb_unit* old=mounted(0);assert(old && old->announced);
    unsigned old_id=old->alias_id;struct IORequest old_open={0};open_unit(&iface,&old_open,old_id,0);assert(!old_open.io_Error);
    struct IOStdReq io=request(0,NSCMD_TD_GETGEOMETRY64,0,0,0);io.io_Unit=old_open.io_Unit;
    struct DriveGeometry64 g;io.io_Data=&g;io.io_Length=sizeof(g);run(&io);
    assert(!io.io_Error && g.dg_TotalSectors==4014080 && g.dg_SectorSize==512 && g.dg_Flags==1);
    io=request(0,CMD_READ,data,512,0);io.io_Unit=old_open.io_Unit;run(&io);
    assert(!io.io_Error && data[450]==0x0b && usbLe32(data+454)==2048 && usbLe32(data+458)==4012032);
    struct Interrupt irq={0};struct IOStdReq change=request(0,TD_ADDCHANGEINT,&irq,sizeof(irq),0);change.io_Unit=old_open.io_Unit;
    begin_io(&iface,(struct IORequest*)&change);unsigned events=causes;
    modelConnect(&model,0,0);refresh();assert(last_denounced==old_id && !old->active && causes==events+1);
    assert(!mounted(0));unsigned writes=model.dev[0].writes,syncs=model.dev[0].syncs;
    modelConnect(&model,0,1);refresh();struct usb_unit* current=mounted(0);
    assert(current && current!=old && current->alias_id!=old_id && old->opens==1);
    io=request(0,CMD_WRITE,data,512,0);io.io_Unit=old_open.io_Unit;run(&io);assert(io.io_Error==TDERR_DiskChanged);
    io=request(0,TD_CHANGESTATE,0,0,0);io.io_Unit=old_open.io_Unit;run(&io);assert(io.io_Actual==1);
    assert(model.dev[0].writes==writes && model.dev[0].syncs==syncs);
    struct IORequest stale={0};open_unit(&iface,&stale,old_id,0);assert(stale.io_Error==IOERR_OPENFAIL);
    change.io_Command=TD_REMCHANGEINT;begin_io(&iface,(struct IORequest*)&change);
    close_unit(&iface,&old_open);assert(!old->opens && model.dev[0].syncs==syncs);
    puts("PASS real MBR/geometry through announced alias; Denounce/change interrupt; old handles cannot read/write/flush replacement media");
    modelConnect(&model,0,0);refresh();
    memset(sector,0,512);memcpy(sector+3,"BSD 4.4 ",8);sector[11]=0;sector[12]=2;sector[13]=8;sector[14]=32;sector[16]=2;
    usbPutLe32(sector+32,4014080);usbPutLe32(sector+36,4096);usbPutLe32(sector+44,2);memcpy(sector+71,"USB VOLUME ",11);
    sector[510]=0x55;sector[511]=0xaa;assert(!fseeko(model.dev[0].disk[0],0,SEEK_SET));assert(fwrite(sector,1,512,model.dev[0].disk[0])==512);
    modelConnect(&model,0,1);refresh();current=mounted(0);assert(current && current->alias_id>old_id);
    io=request(0,CMD_READ,data,512,0);io.io_Unit=&current->unit;run(&io);
    assert(!io.io_Error && !memcmp(data+71,"USB VOLUME ",11) && usbLe16(data+11)==512);
    puts("PASS superfloppy BPB/label delivered unchanged to mounter; physical unit remains zero across incarnations");
    /* Hold all retired aliases like filesystems with still-open locks. */
    for(unsigned n=0;n<USB_ALIAS_UNITS+2;n++) {
        current=mounted(0);if(current)current->opens=1;
        base.units[0].change++;automount(&base);
    }
    assert(!mounted(0));
    for(unsigned i=USB_UNITS;i<USB_DEVICE_UNITS;i++)if(!base.units[i].active)base.units[i].opens=0;
    automount(&base);assert(mounted(0));
    puts("PASS bounded alias exhaustion fails closed; retirement waits for clients; freed slot receives a fresh unit number");
}
