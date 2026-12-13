/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include "usb_common.h"
struct UsbWork {
    uint64_t last;
    uint32_t checks, services, max_gap;
};
/* Cooperative priority point. The gap excludes the time spent executing SD.
 * It is a measured maximum, not a hard real-time guarantee. */
static inline void usbWorkYield(struct UsbWork* w,void* context,uint64_t (*us)(void*),void (*sd)(void*)) {
    uint64_t now=us(context),gap=now-w->last;
    if(gap<100)return;
    if(gap>w->max_gap)w->max_gap=gap>UINT32_MAX?UINT32_MAX:(uint32_t)gap;
    w->checks++;sd(context);w->services++;w->last=us(context);
}
