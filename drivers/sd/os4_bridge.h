/* SPDX-License-Identifier: MPL-2.0 */
#ifndef AMIGAPPC_SD_OS4_BRIDGE_H
#define AMIGAPPC_SD_OS4_BRIDGE_H
#include <exec/nodes.h>
#include "bridge.h"

/* Native OS4 board support publishes this persistent resource after mapping
 * both regions into guest supervisor-accessible address space. */
#define SD_RESOURCE_NAME "amigappc.sdbridge.resource"
struct sd_resource {
    struct Node node;
    uint32_t abi_version;
    uint32_t window_size;
    volatile struct sd_window *window;
    volatile uint32_t *doorbell;
};
#endif
