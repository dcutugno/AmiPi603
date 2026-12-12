#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Prepare test seams for the ARM clock and yield/sev instructions; no hardware or network."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[2]
out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
fork = root / 'firmware/src'
s = (fork / 'wifi/control.c').read_text()
a = s.index('static uint32_t now_ms(void)')
b = s.index('static uint16_t get16', a)
assert s[a:b].count('asm volatile') == 2
s = s[:a] + 'static uint32_t now_ms(void) { return test_clock(); }\n\n' + s[b:]
assert s.count('asm volatile("yield")') == 1
s = s.replace('asm volatile("yield")', '(void)0')
(out / 'control.inc').write_text(s)
s = (fork / 'boards/wifi_port.c').read_text()
assert s.count('asm volatile("sev")') == 2
s = s.replace('asm volatile("sev")', '(void)0').replace('"../wifi/status.h"', '"status.h"')
(out / 'port.inc').write_text(s)
s = (fork / 'wifi/wifi.c').read_text()
a = s.index('static int config_string(')
b = s.index('/* /emu68/wifi-selftest:', a)
(out / 'credentials.inc').write_text(s[a:b])
print('PASS: test seams prepared (clock/yield/sev only; config functions extracted)')
s = (root / 'drivers/net/os4_wifi.c').read_text()
a = s.index('static void report_events(')
b = s.index('/* No periodic timer requests:', a)
(out / 'notify.inc').write_text(s[a:b])
