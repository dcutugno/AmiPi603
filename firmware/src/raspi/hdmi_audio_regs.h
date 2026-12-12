/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#pragma once
// BCM2711 HDMI0 only. Offsets from the mapped 0xfef00000 physical window.
// Hardware facts: Linux vc4_hdmi_regs.h / vc4_hdmi_phy.c and bcm2711.dtsi.
enum {
    HA_MAP = 0x79c, HA_CONFIG = 0x7a0, HA_PACKET = 0x7b8,
    HA_RAM_CFG = 0x7bc, HA_RAM_STATUS = 0x7c4, HA_CRP = 0x7c8,
    HA_CTS0 = 0x7cc, HA_CTS1 = 0x7d0, HA_SCHED = 0x7e0,
    HA_HOTPLUG = 0x8a8, HA_PHY_POWER = 0xf04, HA_PHY_CTL0 = 0xf1c,
    HA_PHY_CTL1 = 0xf20, HA_PHY_DIV = 0xf28, HA_PHY_PDIV = 0xf34,
    HA_RM_OFFSET = 0xf98, HA_RM_FORMAT = 0xf9c, HA_RAM_AUDIO = 0x1b90,
    HA_CTL = 0x20010, HA_THR = 0x20014, HA_FMT = 0x20018,
    HA_DATA = 0x2001c, HA_SMP = 0x20020,
    HA_UNDERRUN = 0x8004, HA_RESET = 1, HA_ERRORS = 0x8006, HA_ENABLE = 8, HA_FLUSH = 512,
    HA_EMPTY = 1024, HA_FULL = 2048, HA_BUSY = 1u << 14, HA_AUDIO_BIT = 16,
    // Persistent MAI fields only: channel count, parity, whole-sample, align.
    // Never replay RESET, FLUSH, W1C errors, status bits or ENABLE on restore.
    HA_CTL_SETTINGS = 0x31f0,
    HA_RUN = 8 | (2 << 4) | (1 << 12) | (1 << 13)
};
