/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#pragma once
#include <stdint.h>
#define HDMI_AUDIO_STATE_VERSION 5u
// Raw configuration readback order, shared by live and pre-takeover snapshots.
enum {
    HA_RAW_CTL, HA_RAW_RAM_CFG, HA_RAW_RAM_STATUS, HA_RAW_PACKET, HA_RAW_CRP,
    HA_RAW_CTS0, HA_RAW_CTS1, HA_RAW_FMT, HA_RAW_SMP, HA_RAW_THR, HA_RAW_MAP,
    HA_RAW_CONFIG, HA_RAW_PHY_POWER, HA_RAW_RAM_AUDIO,
    HDMI_AUDIO_RAW_WORDS = HA_RAW_RAM_AUDIO + 9,
    HA_STATE_LIVE_STATUS = 24, HA_STATE_LIVE = 25,
    HA_STATE_SAVED = HA_STATE_LIVE + HDMI_AUDIO_RAW_WORDS,
    HA_STATE_SAVED_PRESENT = HA_STATE_SAVED + HDMI_AUDIO_RAW_WORDS,
    HA_STATE_SAVED_VALID, HA_STATE_TAKEOVER, HA_STATE_RESTORE, HA_STATE_LIVE_PIXEL,
    HA_STATE_OWNED, HA_STATE_DMA, HA_STATE_LEAD_US, HA_STATE_MIN_LEAD_US,
    HA_STATE_RECOVERIES, HA_STATE_DMA_REASON, HA_STATE_DMA_DIAG, HA_STATE_AUTO_RESTARTS = HA_STATE_DMA_DIAG + 11, HDMI_AUDIO_STATE_WORDS
};
enum {
    HA_RESTORE_NONE, HA_RESTORE_INACTIVE, HA_RESTORE_NO_PRODUCER,
    HA_RESTORE_TIMEOUT, HA_RESTORE_MODE_CHANGED
};
// RC 'O': 0=off, 1=on (automatic firmware takeover), 2=state, 3=takeover.
// Big-endian uint32 words, wire version 5. Live status: 1=valid, 2=bad
// platform/map, 3=display mode busy; zero means not sampled (e.g. wrong core).
void hdmiAudioCommand(unsigned command, uint32_t state[HDMI_AUDIO_STATE_WORDS]);
void hdmiAudioService(void);
// Bounded core-2 yield; never runs a bus snapshot or recursively enters V3D.
void hdmiAudioYield(void);
void hdmiAudioFeedState(uint32_t state[17]); // v3 counters + v4 DMA diagnostics + v5 auto_restarts

// Core-2 boot gate: an RTG/display transaction has completed and the link is up.
unsigned hdmiAudioDisplayReady(void);
// Serialize with init_display; a requested stream resumes after 50 ms of stable clock/link.
void hdmiAudioModeBegin(void);
void hdmiAudioModeEnd(void);

// Exclusive core-2 PCM producer, used only when PPC_PAULA_HDMI is built.
// Callbacks run under the HDMI lock: never call an HDMI API from them.
// Optional ready callback holds DMA/FIFO priming until timestamped PCM is available.
unsigned hdmiAudioStreamStart(void (*pcm)(int16_t[2]), void (*resync)(void), unsigned (*ready)(void));
void hdmiAudioStreamStop(void);
// Optional begin(frames)/end(0) hint; set on core 2 before StreamStart.
void hdmiAudioStreamBatch(void (*batch)(unsigned));
// 0=fault/stopped, 1=starting/priming, 2=running, 3=released, 4=display/link suspended.
unsigned hdmiAudioStreamState(uint32_t* underruns, uint32_t* errors);
