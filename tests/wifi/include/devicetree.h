/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>
typedef struct { unsigned op_length; void *op_value; } of_property_t;
typedef struct { int unused; } of_node_t;
of_node_t *dt_find_node(const char *);
of_property_t *dt_find_property(of_node_t *, const char *);
