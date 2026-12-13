/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stddef.h>
#include <stdint.h>

// Wire buffers are byte arrays: neither CPU endianness nor C packing is part of the ABI.
static inline uint32_t usbLe32(const void* ptr)
{
    const uint8_t* p = ptr;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline uint64_t usbLe64(const void* p)
{
    return usbLe32(p) | (uint64_t)usbLe32((const uint8_t*)p + 4) << 32;
}
static inline uint16_t usbLe16(const void* ptr)
{
    const uint8_t* p = ptr;
    return (uint16_t)(p[0] | p[1] << 8);
}
static inline uint32_t usbBe32(const void* ptr)
{
    const uint8_t* p = ptr;
    return (uint32_t)p[3] | (uint32_t)p[2] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 24;
}
static inline uint64_t usbBe64(const void* p)
{
    return (uint64_t)usbBe32(p) << 32 | usbBe32((const uint8_t*)p + 4);
}
static inline void usbPutLe32(void* ptr, uint32_t v)
{
    uint8_t* p = ptr;
    for (unsigned i = 0; i < 4; i++) { p[i] = (uint8_t)(v >> (8 * i)); }
}
static inline void usbPutLe64(void* ptr, uint64_t v)
{
    usbPutLe32(ptr, (uint32_t)v); usbPutLe32((uint8_t*)ptr + 4, (uint32_t)(v >> 32));
}
static inline void usbPutBe32(void* ptr, uint32_t v)
{
    uint8_t* p = ptr;
    for (unsigned i = 0; i < 4; i++) { p[3 - i] = (uint8_t)(v >> (8 * i)); }
}
static inline void usbPutBe64(void* ptr, uint64_t v)
{
    usbPutBe32(ptr, (uint32_t)(v >> 32)); usbPutBe32((uint8_t*)ptr + 4, (uint32_t)v);
}
static inline void usbZero(void* ptr, size_t n)
{
    uint8_t* p = ptr;
    while (n--) { *p++ = 0; }
}
static inline void usbCopy(void* dst, const void* src, size_t n)
{
    uint8_t* d = dst; const uint8_t* s = src;
    while (n--) { *d++ = *s++; }
}
enum UsbResult { USB_OK, USB_ABSENT, USB_RANGE, USB_IO, USB_TIMEOUT, USB_STALL,
                 USB_PROTOCOL, USB_SENSE, USB_UNSUPPORTED, USB_BUSY };
