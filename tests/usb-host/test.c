/* SPDX-License-Identifier: MPL-2.0 */
#include "model.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static struct UsbHost* host_memory;
#define host (*host_memory)
static struct UsbStorage storage;
static struct Model model;
static unsigned groups;
static void pass(const char* name) { printf("PASS %02u %s\n", ++groups, name); }
static void fresh(int attach)
{
    modelInit(&model, &host);
    struct UsbPlatform p = modelPlatform(&model);
    assert(!usbHostInit(&host, &p)); usbStorageInit(&storage, &host);
    if (attach) { modelConnect(&model, 0, 1); assert(!usbStorageScan(&storage)); }
}
static void finish(void) { assert(!usbHostStop(&host)); modelDestroy(&model); }
int main(void)
{
    const uint8_t golden[8] = {0xef,0xcd,0xab,0x89,0x67,0x45,0x23,0x01};
    assert(usbLe32(golden)==0x89abcdef && usbBe32(golden)==0xefcdab89);
    assert(usbLe64(golden)==UINT64_C(0x0123456789abcdef));
    uint8_t encoded[8]; usbPutLe64(encoded,UINT64_C(0x0123456789abcdef));
    assert(!memcmp(encoded,golden,8));
    usbPutBe64(encoded,UINT64_C(0xefcdab8967452301));assert(!memcmp(encoded,golden,8));
    void* allocated_host;
    assert(!posix_memalign(&allocated_host, 65536, sizeof(struct UsbHost)));
    host_memory = allocated_host;
    fresh(1);
    assert(host.device[0].configured && host.device[0].slot && host.device[0].vendor == 0x1234);
    assert(storage.lun[0][0].present && storage.lun[0][0].block_bytes == 512 && storage.lun[0][0].blocks == 32768);
    assert(!storage.lun[1][0].present);
    pass("enumeration through MMIO, DMA rings, descriptors, INQUIRY, TUR, capacity");
    uint8_t* a = malloc(262144 + 4096), *b = malloc(262144 + 4096); assert(a && b);
    const unsigned counts[] = {1,2,7,8,31,127,128,129,255,256,257,512};
    const unsigned offsets[] = {0,1,3,7,63,511,4095};
    unsigned completed;
    clock_t io_start = clock(); uint64_t io_bytes = 0;
    for (unsigned i = 0; i < sizeof(counts)/sizeof(*counts); i++) {
        for (unsigned j = 0; j < sizeof(offsets)/sizeof(*offsets); j++) {
            unsigned bytes = counts[i] * 512, off = offsets[j];
            for (unsigned k = 0; k < bytes; k++) { a[off+k] = (uint8_t)(k ^ (k >> 9) ^ j ^ i); }
            memset(b, 0xcc, 262144 + 4096);
            assert(!usbStorageReadWrite(&storage, 0, 0, 11, a+off, counts[i], 1, &completed) && completed == counts[i]);
            assert(!usbStorageReadWrite(&storage, 0, 0, 11, b+off, counts[i], 0, &completed) && completed == counts[i]);
            assert(!memcmp(a+off, b+off, bytes)); io_bytes += (uint64_t)bytes * 2;
            if (off) { assert(b[off-1] == 0xcc); }
            assert(b[off+bytes] == 0xcc);
        }
    }
    double io_seconds = (double)(clock()-io_start)/CLOCKS_PER_SEC;
    printf("MEASURE file_model bytes=%llu cpu_ms=%.3f MiB_per_s=%.3f host_only=1\n",
           (unsigned long long)io_bytes, io_seconds*1000, io_seconds ? io_bytes/1048576.0/io_seconds : 0);
    assert(model.command_wraps == 0 && model.transfer_wraps > 10 && model.event_wraps > 10);
    pass("84 file-image read/write size/alignment pairs; transfer/event cycle wraps and guard bytes");
    unsigned writes = model.dev[0].writes;
    assert(usbStorageReadWrite(&storage, 0, 0, UINT64_MAX, a, 1, 1, &completed) == USB_RANGE);
    assert(!completed && model.dev[0].writes == writes);
    assert(!usbStorageSync(&storage, 0, 0) && model.dev[0].syncs == 1);
    pass("range rejection before I/O and SYNCHRONIZE CACHE");
    model.stall_csw = 1;
    assert(!usbStorageReadWrite(&storage, 0, 0, 11, b, 1, 0, &completed));
    assert(model.clears == 1);
    model.stall_data = 1;
    assert(usbStorageReadWrite(&storage, 0, 0, 11, b, 1, 0, &completed) == USB_SENSE);
    assert(!completed && storage.lun[0][0].sense_key == 3 && storage.lun[0][0].asc == 0x11);
    assert(!usbStorageReadWrite(&storage, 0, 0, 11, b, 1, 0, &completed));
    pass("data and CSW stalls: CLEAR_FEATURE, Reset Endpoint, Set Dequeue, REQUEST SENSE");
    for (unsigned fault = 0; fault < 6; fault++) {
        if (fault == 0) { model.stall_cbw = 1; }
        if (fault == 1) { model.bad_tag = 1; }
        if (fault == 2) { model.phase_error = 1; }
        if (fault == 3) { model.short_csw = 1; }
        if (fault == 4) { model.bad_residue = 1; }
        if (fault == 5) { model.stall_csw = 2; }
        writes = model.dev[0].writes;
        assert(usbStorageReadWrite(&storage, 0, 0, 11, a, 1, 1, &completed) != USB_OK);
        assert(!completed && model.dev[0].writes <= writes + 1);
        assert(!usbStorageReadWrite(&storage, 0, 0, 11, b, 1, 0, &completed));
    }
    assert(storage.recoveries == 6);
    pass("six BOT failures recover without replaying writes");
    model.short_data = 1;
    assert(usbStorageReadWrite(&storage, 0, 0, 11, b, 1, 0, &completed) == USB_IO && !completed);
    model.wrong_event = 1;
    assert(!usbStorageReadWrite(&storage, 0, 0, 11, b, 1, 0, &completed));
    assert(host.stale_events == 1);
    pass("short read rejected; unrelated completion cannot complete the request");
    model.unplug_data = 1;
    assert(usbStorageReadWrite(&storage, 0, 0, 11, b, 1, 0, &completed) == USB_ABSENT && !completed);
    assert(!usbStorageScan(&storage) && !storage.lun[0][0].present && !host.device[0].slot);
    unsigned change = storage.lun[0][0].change;
    modelConnect(&model, 0, 1); assert(!usbStorageScan(&storage));
    assert(storage.lun[0][0].present && storage.lun[0][0].change > change);
    assert(!usbStorageReadWrite(&storage, 0, 0, 11, b, 1, 0, &completed));
    pass("unplug during transfer, Disable Slot before reuse, replug with new generation");
    model.dev[1].max_lun = 2; model.dev[1].block_bytes = 4096;
    model.dev[1].blocks = UINT64_C(0x100000100);
    modelConnect(&model, 1, 1); assert(!usbStorageScan(&storage));
    for (unsigned l = 0; l < 3; l++) {
        assert(storage.lun[1][l].present && storage.lun[1][l].blocks == UINT64_C(0x100000100));
        assert(storage.lun[1][l].block_bytes == 4096);
        memset(a+3, (int)l+65, 17*4096);
        assert(!usbStorageReadWrite(&storage, 1, l, UINT64_C(0x100000001), a+3, 17, 1, &completed) && completed == 17);
        assert(!usbStorageReadWrite(&storage, 1, l, UINT64_C(0x100000001), b+7, 17, 0, &completed) && completed == 17);
        assert(!memcmp(a+3,b+7,17*4096));
    }
    assert(host.device[0].slot != host.device[1].slot && !storage.lun[1][3].present);
    pass("two ports, three LUN card reader, 4K blocks, capacity/read/write(16) above 2 TiB");
    change = storage.lun[1][0].change; model.sense_once = 1;
    assert(!usbStorageRefresh(&storage, 1, 0) && storage.lun[1][0].change > change);
    pass("unit-attention refresh advances removable-media change number");
    for (unsigned i=0;i<30;i++) {
        modelConnect(&model,0,0); assert(!usbStorageScan(&storage));
        modelConnect(&model,0,1); assert(!usbStorageScan(&storage));
    }
    assert(model.command_wraps > 0);
    pass("30 detach/reattach cycles cross command-ring cycle boundary");
    clock_t start = clock(); unsigned iterations = 100000;
    for (unsigned i=0;i<iterations;i++) { assert(!usbHostPoll(&host)); }
    clock_t elapsed = clock()-start;
    printf("MEASURE idle_poll calls=%u cpu_ms=%.3f us_per_call=%.6f host_only=1\n", iterations,
           (double)elapsed*1000/CLOCKS_PER_SEC, (double)elapsed*1000000/CLOCKS_PER_SEC/iterations);
    finish();
    fresh(0); model.get_max_stall=1; modelConnect(&model,0,1); assert(!usbStorageScan(&storage));
    assert(host.device[0].configured && host.device[0].max_lun==0);
    pass("GET_MAX_LUN stall accepted as LUN zero after EP0 recovery"); finish();
    fresh(0); model.malformed_descriptor=1; modelConnect(&model,0,1); assert(!usbStorageScan(&storage));
    assert(!host.device[0].configured && !host.device[0].slot && !model.allocated);
    pass("malformed descriptor refuses device and releases slot"); finish();
    fresh(1); model.no_completion=1;
    assert(usbStorageReadWrite(&storage,0,0,0,a,1,1,&completed)==USB_TIMEOUT && !completed);
    assert(host.failed && !host.running && !model.dev[0].writes);
    assert(usbStorageScan(&storage)==USB_IO && !storage.lun[0][0].present);
    pass("missing event times out, halts controller and retains DMA memory"); modelDestroy(&model);
    for (unsigned fault=0;fault<5;fault++) {
        modelInit(&model,&host); struct UsbPlatform p=modelPlatform(&model);
        if (fault==0) { model.reset_stuck=1; }
        if (fault==1) { model.halt_stuck=1; }
        if (fault==2) { model.cnr_stuck=1; }
        if (fault==3) { model.mapping_bad=1; }
        if (fault==4) { model.registers[5]=4092; }
        assert(usbHostInit(&host,&p)!=USB_OK && !host.running); modelDestroy(&model);
    }
    pass("reset/halt/CNR timeouts invalid DMA aperture and out-of-BAR registers fail closed");
    {   /* Real VL805 on the reference Pi 4: CAPLENGTH 0x20, DBOFF 0x100, RTSOFF 0x200, between the operational
           block and the ports at op+0x400. The layout must be accepted (the model then times out on its own op
           registers, which is fine here); an overlapping doorbell block must still be refused. */
        modelInit(&model,&host); struct UsbPlatform p=modelPlatform(&model); p.mmio_bytes=65536;
        model.registers[0]=0x01000020; model.registers[5]=0x100; model.registers[6]=0x200; model.registers[0x28/4]=1;
        assert(usbHostInit(&host,&p)!=USB_UNSUPPORTED); modelDestroy(&model);
        modelInit(&model,&host); p=modelPlatform(&model); p.mmio_bytes=65536;
        model.registers[0]=0x01000020; model.registers[5]=0x420; model.registers[6]=0x200; model.registers[0x28/4]=1;
        assert(usbHostInit(&host,&p)==USB_UNSUPPORTED); modelDestroy(&model);
    }
    pass("VL805 register layout (doorbell/runtime between operational and port blocks) accepted, overlap refused");
    {   /* Stick with an extra interrupt endpoint in its Bulk-Only interface (found on the reference Pi 4). */
        modelInit(&model, &host); struct UsbPlatform p = modelPlatform(&model);
        assert(!usbHostInit(&host, &p)); usbStorageInit(&storage, &host);
        model.dev[0].interrupt_ep = 1; modelConnect(&model, 0, 1); assert(!usbStorageScan(&storage));
        uint8_t block[512]; unsigned done = 0;
        assert(!usbStorageReadWrite(&storage, 0, 0, 0, block, 1, 0, &done) && done == 1);
        finish();
    }
    pass("Bulk-Only interface with an extra interrupt endpoint enumerates and reads");
    for (unsigned stride=0;stride<2;stride++) {
        for (unsigned speed=1;speed<=4;speed++) {
            if (speed==2) { continue; }
            modelInit(&model,&host);
            model.registers[4] = 1 | 8 | (stride ? 4 : 0);
            // Scratchpad array and 4K scratch buffers are required by this profile.
            model.registers[2] = 3u << 27;
            model.dev[0].speed=speed;
            struct UsbPlatform p=modelPlatform(&model);
            assert(!usbHostInit(&host,&p)); usbStorageInit(&storage,&host);
            modelConnect(&model,0,1); assert(!usbStorageScan(&storage));
            assert(host.device[0].configured && host.device[0].speed==speed);
            assert(host.context_bytes==(stride ? 64u : 32u));
            if (speed==4) { assert(host.device[0].burst_in==3 && host.device[0].packet_in==1024); }
            uint8_t descriptor_buffer[32]; unsigned n;
            assert(!usbControl(&host,&host.device[0],0x80,6,0x100,0,descriptor_buffer,32,&n) && n==18);
            assert(!usbStorageReadWrite(&storage,0,0,0,a+1,1,1,&completed));
            assert(!usbStorageReadWrite(&storage,0,0,0,b+7,1,0,&completed));
            assert(!memcmp(a+1,b+7,512));
            finish();
        }
    }
    pass("six FS/HS/SS and 32/64-byte context profiles; scratchpads, short control, bulk endpoints");
    fresh(1); writes=model.dev[0].writes;
    modelConnect(&model,0,0);modelConnect(&model,0,1);
    assert(usbStorageReadWrite(&storage,0,0,0,a,1,1,&completed)==USB_ABSENT);
    assert(!completed && model.dev[0].writes==writes);
    assert(!usbStorageScan(&storage) && host.device[0].configured);
    assert(!usbStorageReadWrite(&storage,0,0,0,a,1,1,&completed));
    pass("disconnect/reconnect between polls rejects old-generation I/O before doorbell");finish();
    fresh(1); model.unplug_data=2;
    assert(usbStorageReadWrite(&storage,0,0,0,b,1,0,&completed)==USB_ABSENT && !completed);
    assert(!usbStorageScan(&storage) && host.device[0].configured);
    assert(!usbStorageReadWrite(&storage,0,0,0,b,1,0,&completed));
    pass("disconnect/reconnect inside TD revokes ownership even with CCS already set again");finish();
    fresh(0); model.dev[0].block_bytes=1024;
    modelConnect(&model,0,1); assert(!usbStorageScan(&storage));
    assert(!storage.lun[0][0].present && !storage.lun[0][0].blocks);
    pass("unsupported logical block size is not misreported as 512 bytes");finish();
    free(a);free(b);free(host_memory);
    printf("RESULT %u groups PASS\n",groups);
    return 0;
}
