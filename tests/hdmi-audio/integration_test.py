#!/usr/bin/env python3
"""MPL-2.0. Integration boundaries which cannot run as host firmware."""
from pathlib import Path
root = Path(__file__).resolve().parents[2] / 'firmware'
cmake = (root/'CMakeLists.txt').read_text()
assert 'option(PPC_HDMI_AUDIO "Enable diagnostic Pi 4 HDMI0 tone on the housekeeper core" OFF)' in cmake
assert 'src/raspi/hdmi_audio.c src/raspi/hdmi_audio_signal.c' in cmake
ps = (root/'src/pistorm/ps_protocol.c').read_text()
assert ps.count('hdmiAudioService();') == 2
assert 'hdmiAudioService' not in ps[:ps.index('void ps_housekeeper()')]
assert ps.count('#if PPC_BOARD && PPC_HDMI_AUDIO\n        { extern void hdmiAudioService(void); hdmiAudioService(); }\n#endif') == 2
support = (root/'src/raspi/support_rpi.c').read_text().split('void init_display(',1)[1]
assert support.index('hdmiAudioModeBegin();') < support.index('mbox_send(')
assert support.index('mbox_recv(') < support.index('hdmiAudioModeEnd();') < support.index('rpiMailboxRelease();')
rc = (root/'src/raspi/rc.c').read_text().split("case 'O':",1)[1].split("case 'G':",1)[0]
assert 'n < 44 || f[38] != 0 || f[39] != 10 || p[1] > 3' in rc
assert 'uint32_t state[HDMI_AUDIO_STATE_WORDS] = {HDMI_AUDIO_STATE_VERSION, 255}' in rc
assert '#if PPC_HDMI_AUDIO' in rc and 'hdmiAudioCommand(p[1], state)' in rc
assert 'state[i] >> 24' in rc and 'state[i] >> 16' in rc and 'state[i] >> 8' in rc
print('PASS build/console/housekeeper/display integration boundaries')

import re
cases = re.findall(r"case '([^']+)':", (root/'src/raspi/rc.c').read_text())
assert len(cases) == len(set(cases)), 'RC command collision'

assert '#ifndef PPC_HDMI_AUDIO\n#define PPC_HDMI_AUDIO 0\n#endif' in (root/'include/config.h').read_text()

worker=(root/'src/raspi/v3d.c').read_text()
assert 'readRegister(uintptr_t address)\n{\n    AUDIO_YIELD();' in worker
assert 'unsigned n=bytes>32768?32768:bytes;' in worker
backend=(root/'src/boards/rtg3d_v3d.c').read_text()
assert 'for (unsigned t = 0; t < triangles; t++) {\n        AUDIO_YIELD();' in backend
assert 'if ((bytes & 4095)<32) { AUDIO_YIELD(); }' in backend
assert 'for (unsigned y = dirty.y0; y < dirty.y1; y++) {\n        AUDIO_YIELD();' in backend
assert '#if PPC_BOARD && PPC_HDMI_AUDIO && !defined(V3D_HOST_TEST)' in (root/'src/raspi/hdmi_audio_yield.h').read_text()
print('PASS bounded V3D wait/build/copy/cache yield sites and disabled guards')
