/* SPDX-License-Identifier: MPL-2.0 */
#ifndef AMIGAPPC_SD_FIXTURE_H
#define AMIGAPPC_SD_FIXTURE_H
#include "bridge.h"

/* In-memory model for the distinct test device; no physical card access. */
static enum sd_result fixture_read(void *context, uint32_t lba, uint32_t count,
                                   uint8_t *dst)
{
    (void)context;
    for (uint32_t s = 0; s < count; ++s)
        for (uint32_t i = 0; i < SD_SECTOR; ++i)
            *dst++ = (uint8_t)((lba + s) * 17 + i);
    return SD_OK;
}
static const struct sd_media sd_fixture = { .sectors = 128, .read = fixture_read };
#endif
