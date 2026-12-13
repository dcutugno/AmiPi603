/* SPDX-License-Identifier: MPL-2.0 */
#include "config.h"
#if PPC_BOARD && PPC_USB
#include "usb_storage.h"

void usbStorageInit(struct UsbStorage* s, struct UsbHost* h)
{
    usbZero(s, sizeof(*s)); s->host = h;
}
static int recovery(struct UsbStorage* s, struct UsbDevice* d)
{
    unsigned n;
    s->recoveries++;
    // BOT reset recovery order is class reset, clear IN halt, clear OUT halt.
    int r = usbControl(s->host, d, 0x21, 0xff, 0, (uint16_t)d->interface, 0, 0, &n);
    if (!r) { r = usbClearHalt(s->host, d, d->ep_in); }
    if (!r) { r = usbClearHalt(s->host, d, d->ep_out); }
    if (r) { d->configured = 0; }
    return r;
}
static int transport(struct UsbStorage* s, unsigned port, unsigned lun, const uint8_t* cdb,
                     unsigned cdb_bytes, int in, void* data, unsigned size, unsigned* actual)
{
    struct UsbHost* h = s->host;
    struct UsbDevice* d = &h->device[port];
    uint8_t cbw[31], csw[13]; unsigned n, transferred = 0;
    usbZero(cbw, sizeof(cbw));
    usbPutLe32(cbw, 0x43425355);
    if (!++s->tag) { ++s->tag; }
    usbPutLe32(cbw + 4, s->tag); usbPutLe32(cbw + 8, size);
    cbw[12] = in ? 0x80 : 0; cbw[13] = (uint8_t)lun; cbw[14] = (uint8_t)cdb_bytes;
    usbCopy(cbw + 15, cdb, cdb_bytes);
    int r = usbBulk(h, d, 0, cbw, sizeof(cbw), &n);
    if (r || n != sizeof(cbw)) { goto broken; }
    if (size) {
        r = usbBulk(h, d, in, data, size, &transferred);
        if (r == USB_STALL) {
            r = usbClearHalt(h, d, in ? d->ep_in : d->ep_out);
        }
        if (r) { goto broken; }
    }
    r = usbBulk(h, d, 1, csw, sizeof(csw), &n);
    if (r == USB_STALL) {
        r = usbClearHalt(h, d, d->ep_in);
        if (!r) { r = usbBulk(h, d, 1, csw, sizeof(csw), &n); }
    }
    if (r || n != sizeof(csw)) { goto broken; }
    if (usbLe32(csw) != 0x53425355 || usbLe32(csw + 4) != s->tag || csw[12] > 2 ||
        usbLe32(csw + 8) > size || csw[12] == 2) { r = USB_PROTOCOL; goto broken; }
    unsigned relevant = size - usbLe32(csw + 8);
    if (csw[12] == 1) { return USB_SENSE; }
    if (relevant > transferred) { r = USB_PROTOCOL; goto broken; }
    *actual = relevant;
    return USB_OK;
broken:
    if (!r) { r = USB_PROTOCOL; }
    if (r != USB_ABSENT && !h->failed) { (void)recovery(s, d); }
    // An ambiguous write is never replayed, even if recovery succeeded.
    return r;
}
int usbScsi(struct UsbStorage* s, unsigned port, unsigned lun, const uint8_t* cdb, unsigned cdb_bytes,
            int in, void* data, unsigned size, unsigned* actual)
{
    if (!s || !s->host || !actual) { return USB_RANGE; }
    *actual = 0;
    if (port >= USB_PORTS || lun >= USB_LUNS || !cdb || !cdb_bytes || cdb_bytes > 16 ||
        size > USB_IO_BYTES || (size && !data)) { return USB_RANGE; }
    struct UsbDevice* d = &s->host->device[port];
    if (!d->configured || lun > d->max_lun || s->host->failed) { return USB_ABSENT; }
    if (s->host->busy) { return USB_BUSY; }
    s->host->busy = 1;
    int r = transport(s, port, lun, cdb, cdb_bytes, in, data, size, actual);
    if (r == USB_SENSE && cdb[0] != 3) {
        uint8_t sense[18], request[6] = {3, 0, 0, 0, 18, 0}; unsigned n;
        struct UsbLun* u = &s->lun[port][lun];
        s->sense_errors++;
        u->sense_key = u->asc = u->ascq = 0;
        int sr = transport(s, port, lun, request, 6, 1, sense, sizeof(sense), &n);
        if (!sr && n >= 14 && ((sense[0] & 0x7f) == 0x70 || (sense[0] & 0x7f) == 0x71)) {
            u->sense_key = sense[2] & 15; u->asc = sense[12]; u->ascq = sense[13];
        } else if (!sr && n >= 4 && ((sense[0] & 0x7f) == 0x72 || (sense[0] & 0x7f) == 0x73)) {
            u->sense_key = sense[1] & 15; u->asc = sense[2]; u->ascq = sense[3];
        } else { r = sr ? sr : USB_PROTOCOL; }
    }
    s->host->busy = 0;
    return r;
}
static void absent(struct UsbLun* u)
{
    if (u->present) { u->change++; }
    u->present = 0; u->blocks = 0; u->block_bytes = 0;
}
int usbStorageRefresh(struct UsbStorage* s, unsigned port, unsigned lun)
{
    if (!s || !s->host || port >= USB_PORTS || lun >= USB_LUNS) { return USB_RANGE; }
    struct UsbDevice* d = &s->host->device[port];
    struct UsbLun* u = &s->lun[port][lun];
    if (!d->configured || lun > d->max_lun) { absent(u); return USB_ABSENT; }
    if (d->generation != u->generation) { absent(u); u->generation = d->generation; }
    uint8_t cdb[16] = {0}, data[36]; unsigned n;
    int r = usbScsi(s, port, lun, cdb, 6, 1, 0, 0, &n);
    if (r == USB_SENSE && u->sense_key == 6) {
        absent(u); // Unit attention: media identity may have changed without a USB unplug.
        r = usbScsi(s, port, lun, cdb, 6, 1, 0, 0, &n);
    }
    if (r) { absent(u); return r; }
    cdb[0] = 0x12; cdb[4] = 36;
    r = usbScsi(s, port, lun, cdb, 6, 1, data, 36, &n);
    if (r || n < 36 || (data[0] & 0x1f) != 0) { absent(u); return r ? r : USB_UNSUPPORTED; }
    usbCopy(u->inquiry, data, 36); u->removable = !!(data[1] & 0x80);
    usbZero(cdb, sizeof(cdb)); cdb[0] = 0x25;
    r = usbScsi(s, port, lun, cdb, 10, 1, data, 8, &n);
    if (r || n != 8) { absent(u); return r ? r : USB_PROTOCOL; }
    uint64_t last = usbBe32(data); unsigned bytes = usbBe32(data + 4);
    if (last == UINT32_MAX) {
        usbZero(cdb, sizeof(cdb)); cdb[0] = 0x9e; cdb[1] = 0x10; cdb[13] = 32;
        r = usbScsi(s, port, lun, cdb, 16, 1, data, 32, &n);
        if (r || n != 32) { absent(u); return r ? r : USB_PROTOCOL; }
        last = usbBe64(data); bytes = usbBe32(data + 8);
    }
    if (last == UINT64_MAX || (bytes != 512 && bytes != 4096) || last + 1 > UINT64_MAX / bytes) {
        absent(u); return USB_UNSUPPORTED;
    }
    if (!u->present || u->blocks != last + 1 || u->block_bytes != bytes) { u->change++; }
    u->blocks = last + 1; u->block_bytes = bytes; u->present = 1;
    return USB_OK;
}
int usbStorageScan(struct UsbStorage* s)
{
    int r = usbHostPoll(s->host);
    if (r) {
        if (r != USB_BUSY) {
            for (unsigned p = 0; p < USB_PORTS; p++) {
                for (unsigned l = 0; l < USB_LUNS; l++) { absent(&s->lun[p][l]); }
            }
        }
        return r;
    }
    for (unsigned p = 0; p < USB_PORTS; p++) {
        for (unsigned l = 0; l < USB_LUNS; l++) {
            struct UsbDevice* d = &s->host->device[p];
            struct UsbLun* u = &s->lun[p][l];
            if (!d->configured || l > d->max_lun) { absent(u); }
            else if (!u->present || u->generation != d->generation) { (void)usbStorageRefresh(s, p, l); }
        }
    }
    return USB_OK;
}
int usbStorageReadWrite(struct UsbStorage* s, unsigned port, unsigned lun, uint64_t lba,
                        void* data, unsigned blocks, int write, unsigned* completed)
{
    if (!completed) { return USB_RANGE; }
    *completed = 0;
    if (!s || !s->host || port >= USB_PORTS || lun >= USB_LUNS) { return USB_RANGE; }
    struct UsbLun* u = &s->lun[port][lun];
    if (!u->present || u->generation != s->host->device[port].generation) { return USB_ABSENT; }
    if (!data || !blocks || lba >= u->blocks || blocks > u->blocks - lba ||
        (size_t)blocks > SIZE_MAX / u->block_bytes) { return USB_RANGE; }
    uint8_t* p = data;
    while (blocks) {
        unsigned count = USB_IO_BYTES / u->block_bytes;
        if (count > blocks) { count = blocks; }
        uint8_t cdb[16] = {0}; unsigned cdb_bytes, actual;
        if (lba <= UINT32_MAX && count - 1 <= UINT32_MAX - lba) {
            cdb[0] = write ? 0x2a : 0x28; cdb_bytes = 10;
            usbPutBe32(cdb + 2, (uint32_t)lba); cdb[7] = (uint8_t)(count >> 8); cdb[8] = (uint8_t)count;
        } else {
            cdb[0] = write ? 0x8a : 0x88; cdb_bytes = 16;
            usbPutBe64(cdb + 2, lba); usbPutBe32(cdb + 10, count);
        }
        int r = usbScsi(s, port, lun, cdb, cdb_bytes, !write, p, count * u->block_bytes, &actual);
        if (r) {
            if (r == USB_ABSENT || (r == USB_SENSE && (u->sense_key == 6 || u->asc == 0x3a))) { absent(u); }
            if (r == USB_SENSE && u->sense_key == 7) { u->write_protected = 1; }
            return r;
        }
        if (actual != count * u->block_bytes) { return USB_IO; }
        *completed += count; blocks -= count; lba += count; p += actual;
    }
    return USB_OK;
}
int usbStorageSync(struct UsbStorage* s, unsigned port, unsigned lun)
{
    uint8_t cdb[10] = {0x35}; unsigned n;
    return usbScsi(s, port, lun, cdb, sizeof(cdb), 0, 0, 0, &n);
}
#endif
