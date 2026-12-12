/* SPDX-License-Identifier: MPL-2.0 */
#ifndef AMIGAPPC_SD_BRIDGE_H
#define AMIGAPPC_SD_BRIDGE_H

#include <stdint.h>

enum { SD_SECTOR = 512, SD_BATCH = 32, SD_LIMIT = 8388608 };
enum sd_command { SD_INFO = 1, SD_READ = 2 };
enum sd_result { SD_OK, SD_ABSENT, SD_RANGE, SD_IO, SD_PROTOCOL, SD_ALIGNMENT };

/* Shared RAM, not compiler-native register fields. All words are big endian.
 * A synchronous doorbell write hands ownership to ARM until it returns. */
struct sd_window {
    uint8_t magic[4], version[4], command[4], lba[4], count[4];
    uint8_t status[4], capacity[4], data[SD_SECTOR * SD_BATCH];
};

struct sd_link {
    volatile struct sd_window *window;
    void (*submit)(void *context);
    void *context;
};

/* Backend exports a fixed slice of a card. Sector zero is relative to that slice.
 * read() must return after completion; the destination may contain partial data
 * on error. Never publish that partial batch to the caller. */
struct sd_media {
    uint32_t sectors;
    enum sd_result (*read)(void *context, uint32_t lba, uint32_t count,
                           uint8_t *destination);
    void *context;
    enum sd_result (*check)(void *context); /* Optional presence check. */
};

void sd_serve(struct sd_window *window, const struct sd_media *media);
enum sd_result sd_capacity(struct sd_link *link, uint32_t *sectors);
enum sd_result sd_read(struct sd_link *link, uint32_t sectors, uint32_t offset,
                       void *destination, uint32_t bytes, uint32_t *actual);

#endif
