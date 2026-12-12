/* SPDX-License-Identifier: MPL-2.0 */
#include "bridge.h"

#define SD_MAGIC 0x41505344u /* APSD */
#define SD_VERSION 1u
#define SD_PENDING 0xffffffffu

static void put32(volatile uint8_t *p, uint32_t n)
{
    p[0] = (uint8_t)(n >> 24);
    p[1] = (uint8_t)(n >> 16);
    p[2] = (uint8_t)(n >> 8);
    p[3] = (uint8_t)n;
}

static uint32_t get32(const volatile uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

static enum sd_result transfer(struct sd_link *link, enum sd_command cmd,
                               uint32_t lba, uint32_t count)
{
    volatile struct sd_window *w = link->window;
    put32(w->magic, SD_MAGIC);
    put32(w->version, SD_VERSION);
    put32(w->command, cmd);
    put32(w->lba, lba);
    put32(w->count, count);
    put32(w->capacity, 0);
    put32(w->status, SD_PENDING);
    link->submit(link->context);
    uint32_t status = get32(w->status);
    return status <= SD_PROTOCOL ? (enum sd_result)status : SD_PROTOCOL;
}

enum sd_result sd_capacity(struct sd_link *link, uint32_t *sectors)
{
    *sectors = 0;
    enum sd_result result = transfer(link, SD_INFO, 0, 0);
    if (result != SD_OK)
        return result;
    uint32_t n = get32(link->window->capacity);
    if (!n || n > SD_LIMIT)
        return SD_PROTOCOL;
    *sectors = n;
    return SD_OK;
}

enum sd_result sd_read(struct sd_link *link, uint32_t sectors, uint32_t offset,
                       void *destination, uint32_t bytes, uint32_t *actual)
{
    uint8_t *out = destination;
    uint32_t lba = offset / SD_SECTOR;
    uint32_t left = bytes / SD_SECTOR;
    *actual = 0;
    if (offset % SD_SECTOR || bytes % SD_SECTOR)
        return SD_ALIGNMENT;
    if ((bytes && !out) || sectors > SD_LIMIT || lba > sectors || left > sectors - lba)
        return SD_RANGE;
    while (left) {
        uint32_t count = left < SD_BATCH ? left : SD_BATCH;
        enum sd_result result = transfer(link, SD_READ, lba, count);
        if (result != SD_OK)
            return result;
        for (uint32_t i = 0; i < count * SD_SECTOR; ++i)
            out[i] = link->window->data[i];
        out += count * SD_SECTOR;
        *actual += count * SD_SECTOR;
        lba += count;
        left -= count;
    }
    return SD_OK;
}

void sd_serve(struct sd_window *w, const struct sd_media *m)
{
    enum sd_result result = SD_PROTOCOL;
    uint32_t cmd = get32(w->command);
    put32(w->capacity, 0);
    if (get32(w->magic) != SD_MAGIC || get32(w->version) != SD_VERSION)
        goto done;
    if (!m || !m->read || !m->sectors) {
        result = SD_ABSENT;
        goto done;
    }
    if (m->check) {
        result = m->check(m->context);
        if (result != SD_OK)
            goto done;
        result = SD_PROTOCOL;
    }
    uint32_t capacity = m->sectors > SD_LIMIT ? SD_LIMIT : m->sectors;
    if (cmd == SD_INFO) {
        put32(w->capacity, capacity);
        result = SD_OK;
    } else if (cmd == SD_READ) {
        uint32_t lba = get32(w->lba), count = get32(w->count);
        if (!count || count > SD_BATCH || lba >= capacity || count > capacity - lba)
            result = SD_RANGE;
        else
            result = m->read(m->context, lba, count, w->data);
    }
done:
    put32(w->status, result);
}
