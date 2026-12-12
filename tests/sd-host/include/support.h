/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
/* Host replacement for support.h: controller registers route to the test.c model */
#include <stdint.h>
#include <stddef.h>
void kprintf(const char *, ...);
uint32_t rd32le(uintptr_t address);
void wr32le(uintptr_t address, uint32_t value);
