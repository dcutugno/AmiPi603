/* SPDX-License-Identifier: MPL-2.0 */
#ifndef AMIPI603_FIRMWARE_CONTAINER_H
#define AMIPI603_FIRMWARE_CONTAINER_H
#include <stddef.h>
#include <stdint.h>
#define WIFI_ROM_SIZE 1048576u
#define WIFI_INITRAMFS_MAX 8388608u
struct WiFiFirmwareFile { const uint8_t *data; uint32_t size; };
struct WiFiFirmwareFiles { struct WiFiFirmwareFile file[3]; };
/* Byte-oriented parsing works on either host endianness and unaligned input. */
int wifiFirmwareParse(const void *image, size_t size, struct WiFiFirmwareFiles *out);
void wifiFirmwareSHA256(const void *data, size_t size, uint8_t digest[32]);
/* Called once before any network service. A true result retains the allocation. */
int WiFiFirmwareSetInitramfs(const void *image, size_t size);
const struct WiFiFirmwareFiles *WiFiFirmwareGet(void);
#endif
