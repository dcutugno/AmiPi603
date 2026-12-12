#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Decode the bounded SD_TRACE_WAKE records from an emulator console log."""
import re
import sys

FIELDS = {
    1: ('before Wait', 'sp', 'id', 'completed'),
    2: ('after Wait', 'sp', 'id', 'completed'),
    3: ('async batch retired', 'sp', 'completed', 'sectors'),
    4: ('dispatch returned', 'sp', 'work', 'error'),
    5: ('before UnlockMem', 'sp', 'address', 'size'),
    6: ('after UnlockMem', 'sp', 'pins_left', 'reserved'),
    7: ('cleanup returned', 'sp', 'work', 'pins_left'),
    9: ('worker entry', 'sp', 'base_size', 'work_pool_size'),
    10: ('worker bounds', 'task', 'lower', 'upper'),
    11: ('active request', 'base', 'work', 'request'),
    12: ('pin accounting', 'attempts', 'refused_mask', 'successful'),
    13: ('successful pin', 'index', 'address', 'size'),
    14: ('buffer before Wait', 'data', 'remaining_sectors', 'write'),
    15: ('buffer after Wait', 'data', 'remaining_sectors', 'write'),
}

def decode(log):
    words = [int(n) & 0xffffffff for n in re.findall(r'\[SD\] guest: command (-?\d+)', log)]
    lines, i = [], 0
    while i < len(words):
        marker = words[i]
        if marker & 0xffff0000 != 0x53570000:
            i += 1
            continue
        stage = marker & 0xffff
        if i + 3 >= len(words):
            lines.append(f'TRUNCATED stage {stage}: {words[i+1:]}')
            break
        title, *fields = FIELDS.get(stage, (f'unknown stage {stage}', 'a', 'b', 'c'))
        lines.append(f'{stage:02d} {title}: ' + ' '.join(f'{key}=0x{value:08x}' for key, value in zip(fields, words[i+1:i+4])))
        i += 4
    return lines

if __name__ == '__main__':
    if len(sys.argv) == 2 and sys.argv[1] == '--self-test':
        def log(*words):
            return '\n'.join(f'[SD] guest: command {w}' for w in words)
        result = decode(log(99, 0x53570001, 0x53570002, 216, -1, 0x53570002))
        assert len(result) == 2 and 'sp=0x53570002' in result[0] and 'completed=0xffffffff' in result[0]
        assert result[1].startswith('TRUNCATED stage 2')
        print('PASS: wake trace decoder payload boundaries and truncated records')
    else:
        with open(sys.argv[1], encoding='utf-8', errors='replace') as source:
            print('\n'.join(decode(source.read())))
