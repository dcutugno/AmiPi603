#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Check source contracts in addition to the native C tests."""
from pathlib import Path
import re
root = Path(__file__).resolve().parents[2]
driver = (root / 'drivers/net/os4_wifi.c').read_text()
control = (root / 'firmware/src/wifi/control.c').read_text()
port = (root / 'firmware/src/boards/wifi_port.c').read_text()
status = (root / 'firmware/src/wifi/status.h').read_text()
receiver = driver[driver.index('static void receiver('):driver.index('static void open_unit(')]
assert 'timer.device' not in receiver and 'DoIO(' not in receiver
assert 'exec->Wait(SELF(exec) b->wake_mask)' in receiver
assert 'INTB_VERTB' in receiver and 'worker_ready' in receiver
assert 'if (io->io_Command != S2_ONEVENT) r->ios2_WireError = 0;' in driver
assert '__ATOMIC_RELEASE' in control and '__ATOMIC_ACQUIRE' in control
assert 'held_frame' in port and 'held || WiFiPending() ? ST_RX : 0' in port
assert 'copy(1, held_frame, held)' in port and 'copy(0, frame, reg_length)' in port
assert 'WIFI_STATUS_SIZE' in driver and 'WIFI_STATUS_SIZE' in port
assert 56 + 24 * 48 <= 1514
assert re.search(r'#define WIFI_STATUS_NETWORKS 24\b', status)
assert 'psk' not in status.lower()
for relative in ('src/wifi/control.c', 'src/wifi/wifi.c', 'src/wifi/status.h', 'src/boards/wifi_port.c'):
    assert 'Mozilla Public License, v. 2.0' in (root / 'firmware' / relative).read_text()
# The Ethernet controller is mapped, started and served from power-on, before the "rc" option is looked at:
# doing any of it once the guest runs stopped boots on hardware.
rc = (root / 'firmware/src/raspi/rc.c').read_text()
init = rc[rc.index('void RCInit(void)'):]
assert init.index('GenetMap();') < init.index('if (!GenetStart()) serving = 1;') < init.index('"rc")')
# The PHY address is found, not assumed: 1 on the Pi 4 Model B, 0 on the Compute Module 4 (no network from the card otherwise).
genet = (root/'firmware/src/raspi/genet.c').read_text() if (root/'firmware/src/raspi/genet.c').exists() else (root/'firmware/src/raspi/genet.c').read_text()
assert '(phy << 21)' in genet and '(1 << 21)' not in genet
assert genet.index('id = mdio(2, 0, 0);') < genet.index('mdio(0x18, 1, 0x7007);')
assert 'if (!started || !phy_found)' in genet
assert 'if (!enabled && !net_wired_guest && !dhcp_state && !serving)' in rc
assert '-DPPC_NET_ALWAYS=1' in (root / 'tools/build/build-firmware.sh').read_text()
print('PASS: source contracts (sleep, RX level, masks, status size, MPL); no runtime validation')
