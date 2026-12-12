/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include <stdint.h>
#define PAULA_STATE_VERSION 7u
#define PAULA_STATE_WORDS 138u
#define PAULA_EVENTS 32768u
// RC 'J': 0=off, 1=on, 2=state, 3/4/5=full/silent/observer-only (off first), 6=stats reset. All state words are sent big endian.
void paulaHdmiCommand(unsigned command, uint32_t state[PAULA_STATE_WORDS]);
void paulaHdmiService(void);
void paulaHdmiReset(void);
// Only at the physical transaction issue point, under existing bus serialization.
void paulaHdmiObserve(uint32_t address, uint32_t value, unsigned bytes);
// Snapshot and capture control are called by core 2; serialized with producers.
void paulaHdmiCapture(unsigned enabled);
unsigned psPaulaCapture(unsigned enabled);
unsigned psPaulaSnapshot(uint32_t address, unsigned words);
/* Reads DMACONR once and publishes it as a DMACON set write in bus order: DMAEN and the
   channel enables were set before the copy listened, and DMACON itself is write-only. */
unsigned psPaulaSeedDmacon(void);

// Seed physical LED/filter state once at enable; byte read only, no CIA write.
unsigned psPaulaSeedCia(void);

// No Amiga transactions: protocol/reset/guest-dispatch/traffic/reset-line gate.
unsigned psPaulaBusReady(void);
void psPaulaBusState(uint32_t state[4]);
// Guest RTG's valid displayed framebuffer, not the firmware boot logo.
void paulaHdmiGuestDisplay(unsigned ready);
