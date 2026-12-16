/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <exec/libraries.h>
#include <stdint.h>

/* Private 53.3 through 53.5 diagnostic extension. The OS4 probe brackets a short interval
 * under Forbid. All stats are updated on the single guest CPU under the same
 * scheduling guard. The normal renderer never reads the clock. */
#define W3D_PROFILE_ID 0x57335033u
struct w3d_profile {
    uint32_t calls, vertices, small, arrays, indexed, lists, fast, dual;
    uint32_t submits, draw_ticks, submit_ticks, nested_ticks;
};
struct base {
    struct Library library;
    uint32_t id;
    volatile uint32_t measuring;
    struct w3d_profile stats;
};
static inline uint32_t profileClock(void)
{
    uint32_t t;
    __asm__ volatile("mftb %0":"=r"(t)::"memory");
    return t;
}
