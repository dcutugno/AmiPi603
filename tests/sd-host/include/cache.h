/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#define ICACHE 1
static inline void cache_invalidate_all(int which) { (void)which; }
