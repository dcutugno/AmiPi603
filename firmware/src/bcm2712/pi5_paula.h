/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include <stdint.h>
#define PA5_ID 0x50413531u
#define PA5_CAP 0x1ecu
#define PA5_ON 4
enum { PA5_OWNER=32, PA5_WRITES, PA5_AUDIO, PA5_DROP, PA5_LATE,
       PA5_DMACON, PA5_WORDS, PA5_LEFT, PA5_RIGHT, PA5_PEAK_L, PA5_PEAK_R,
       PA5_BACKLOG, PA5_CLIP, PA5_END };
#if PI5_PAULA
void pi5PaulaObserve(uint32_t address,uint32_t data,unsigned bytes);
void pi5PaulaDisplay(void);
void pi5PaulaReset(void);
#endif
