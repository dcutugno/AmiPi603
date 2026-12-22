/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>
#define PCM_ID 0x50434d31u
#define PCM_CAP 0x1dcu
#define PCM_OP 0x1e0u
#define PCM_PUSH 0x1e4u
#define PCM_READ 0x1e8u
#define PCM_BLOCK 256u
#define PCM_SIZE 8192u
enum { PCM_IDLE, PCM_CLOCK, PCM_READY, PCM_STARTING, PCM_PLAYING, PCM_STOPPING, PCM_FAULT, PCM_WAIT_SLOT };
enum { PCM_STOP=1, PCM_PROBE, PCM_START };
enum { PCM_OK, PCM_LINK, PCM_IN_USE, PCM_TIMING, PCM_TIMEOUT, PCM_FIFO, PCM_MAP };
enum { PC_PHASE, PC_REASON, PC_PENDING, PC_FRAMES, PC_XRUN, PC_CTS,
       PC_CTL, PC_CFG, PC_STATUS, PC_PLUG, PC_HA, PC_HB, PC_VA, PC_VB,
       PC_FRAME, PC_SMP, PC_PACKET, PC_CLOCK_US, PC_RESTORED, PC_AVI, PC_VIC, PC_SAVED_CTS, PC_WORDS };
uint32_t pi5PcmPort(unsigned reg, int write, uint32_t v);
void pi5PcmService(void);
