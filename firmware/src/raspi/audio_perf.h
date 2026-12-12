/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include "config.h"
#include <stdint.h>
enum { AP_OTHER, AP_V3D, AP_PAULA, AP_YIELD, AP_HDMI, AP_IDLE, AP_CATEGORIES };
#define AUDIO_PERF_WORDS 28u
#if (PPC_BOARD && PPC_PAULA_HDMI) || defined(AUDIO_PERF_HOST_TEST)
unsigned audioPerfEnter(unsigned category);
void audioPerfLeave(unsigned previous);
void audioPerfYield(unsigned serviced, uint64_t start);
uint64_t audioPerfNow(void);
void audioPerfBatch(unsigned frames);
void audioPerfState(uint32_t state[AUDIO_PERF_WORDS]);
void audioPerfReset(void);
void audioPerfIdle(uint64_t elapsed, unsigned weight);
#else
static inline unsigned audioPerfEnter(unsigned c) { (void)c; return 0; }
static inline void audioPerfLeave(unsigned p) { (void)p; }
static inline void audioPerfYield(unsigned s, uint64_t t) { (void)s; (void)t; }
static inline uint64_t audioPerfNow(void) { return 0; }
static inline void audioPerfBatch(unsigned n) { (void)n; }
#endif
