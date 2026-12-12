/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>
#include <stddef.h>
void kprintf(const char *, ...);
static inline uint16_t LE16(uint16_t v) { return v; }
static inline uint32_t LE32(uint32_t v) { return v; }
static inline uint64_t LE64(uint64_t v) { return v; }
