#!/usr/bin/env python3
"""MPL-2.0. Verify object byte order and that disabled audio adds no code/data."""
import pathlib
import struct
import sys
for obj in pathlib.Path(sys.argv[1]).glob('*.o'):
    data = obj.read_bytes()
    assert data[:6] == b'\x7fELF\x02\x02', obj  # ELF64 big endian
    assert struct.unpack_from('>H', data, 18)[0] == 183, obj  # AArch64
    if obj.name in ('hdmi_audio-0.o', 'hdmi_audio_signal-0.o', 'hdmi_audio_dma-0.o', 'audio_perf-0.o'):
        offset = struct.unpack_from('>Q', data, 40)[0]
        stride, count = struct.unpack_from('>HH', data, 58)
        for i in range(count):
            flags, _, _, size = struct.unpack_from('>QQQQ', data, offset+i*stride+8)
            if flags & 2:  # SHF_ALLOC
                assert size == 0, (obj, i, size)
print('PASS ELF64 AArch64 big-endian headers; audio OFF objects have zero allocated sections')
