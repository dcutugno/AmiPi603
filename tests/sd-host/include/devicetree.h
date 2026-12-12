/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stddef.h>
static inline void *dt_find_node(const char *s) { (void)s; return NULL; }
static inline void *dt_find_property(void *n, const char *s) { (void)n; (void)s; return NULL; }
