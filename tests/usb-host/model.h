/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include "usb_storage.h"
#include <stdio.h>
struct ModelDevice {
    unsigned is_hub, hub_changes, hub_enabled, hub_power, hub_reset_stuck;
    unsigned interrupt_ep; /* JetFlash 1307:0165 style: extra interrupt IN endpoint in the BOT interface */
    unsigned hub_power_good, hub_ttt;
    uint64_t powered_at;
    unsigned speed, connected, max_lun, block_bytes, phase, slot, port, tag, length, lun, status, residue;
    unsigned sense_key, asc, configured, packets, writes, reads, syncs;
    uint8_t cdb[16];
    uint64_t blocks, position;
    FILE* disk[16];
};
struct ModelEndpoint { uint64_t next; unsigned cycle, state; };
struct Model {
    struct UsbHost* host;
    uint8_t* memory;
    uint32_t registers[0x10000 / 4];
    uint64_t now, command, event_base, erdp;
    unsigned command_cycle, event_next, event_cycle, event_pending, command_wraps, transfer_wraps, event_wraps;
    unsigned slots[9], allocated, resets, clears, notify, publishes, acquires;
    struct ModelEndpoint ep[9][32];
    struct ModelDevice dev[6];
    int stall_cbw, stall_data, stall_csw, sense_once, bad_tag, phase_error, unplug_data, no_completion;
    int short_csw, bad_residue, get_max_stall, short_data, malformed_descriptor;
    unsigned command_fail_type, command_fail_code, command_fail_hub;
    unsigned control_fail, control_fail_type, control_fail_request, control_fail_index, control_fail_code;
    unsigned slow_power_clock, freeze_power_clock, power_wait_active, slow_ticks, hub_configures;
    uint64_t relax_calls;
    int reset_stuck, halt_stuck, cnr_stuck, wrong_event, mapping_bad;
};
void modelInit(struct Model*, struct UsbHost*);
void modelDestroy(struct Model*);
struct UsbPlatform modelPlatform(struct Model*);
void modelConnect(struct Model*, unsigned port, int connect);

void modelPortChange(struct Model*,unsigned port,uint32_t changes);
