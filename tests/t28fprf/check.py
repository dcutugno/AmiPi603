#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
"""Compare named FPSCR/CR records and independently check the reference class coverage."""
import collections
import json
from pathlib import Path
import struct
import sys

meta = json.loads(Path(sys.argv[1]).read_text())
records = meta['records']
dumps = [Path(p).read_bytes() for p in sys.argv[2:4]]
for name, data in zip(('ref', 'fork'), dumps):
    marker, count, sc, fp = struct.unpack_from('>4I', data, 0x200000)
    if marker != 0x600dd09e:
        label = records[count]['name'] if count < len(records) else 'unknown'
        sys.exit(f'FAIL fprf: {name} did not finish, marker={marker:08x}, record={count} ({label})')
    if (count, sc, fp) != (len(records), meta['sc'], meta['fp_unavailable']):
        sys.exit(f'FAIL fprf: {name} count/handlers={(count, sc, fp)}')

# Where the reference QEMU (11.1.3) departs from the architecture and the fork follows the architecture.
# Each is accepted only in its exact shape and counted; anything else is a failure.
#  sden:  a single-precision result that is denormal in single format is classified as a normal number
#         (QEMU classifies the double it keeps the value in)
#  invc:  an invalid fctiw/fctiwz sets FPRF to C|FU; the architecture leaves FPRF undefined after a conversion
#         (the fork keeps the earlier class). An unordered fcmpo sets C|FU in the fork too: AmigaOS 4 depends on it
#  fx:    FX is set by every occurrence of an exception, not only when the exception bit goes from 0 to 1
#  fres0: fres of a zero leaves FPRF as it was instead of the class of the infinity
C, FPRF, FX = 0x10000, 0x1f000, 0x80000000
def deviation(name, ref, fork):
    op = name.split('/')[0].rstrip('.')
    # mcrfs-C copies that C bit into CR field 3
    if ('den' in name or 'edge-5' in name) and not ref[0] & C and \
            fork == (ref[0] | C, ref[1] | (0x00100000 if 'mcrfs-C' in name else 0)):
        return 'sden'
    if op in ('fctiw', 'fctiwz') and ref[0] & FPRF == 0x11000 and \
            (ref[0] & ~FPRF, ref[1]) == (fork[0] & ~FPRF, fork[1]):
        return 'invc'
    if name.startswith('sticky/') and ref[0] & FX and (ref[0] & ~FX, ref[1] & ~0x08000000) == fork:
        return 'fx'
    if op == 'fres' and 'zero' in name and (ref[0] & ~FPRF, ref[1]) == (fork[0] & ~FPRF, fork[1]) and \
            (fork[0] & FPRF) >> 12 in (0x05, 0x09):
        return 'fres0'
    return None
bad = 0
reference_bad = 0
deviations = collections.Counter()
coverage = collections.defaultdict(set)
probes = []
optional = []
absent = 0
for i, row in enumerate(records):
    ref, fork = [struct.unpack_from('>II', data, i * 8) for data in dumps]
    cls = (ref[0] >> 12) & 31
    ref_trap, fork_trap = [struct.unpack_from('>I', data, 0x10000 + i * 4)[0] for data in dumps]
    sqrt = row['name'].startswith(('fsqrt/', 'fsqrt./', 'fsqrts/', 'fsqrts./'))
    if sqrt and ref_trap and fork_trap:     # a fork without fsqrt, like the 603e and the reference
        absent += 1
        continue
    if fork_trap or (ref_trap and not sqrt):
        bad += 1
        print(f'FAIL {i} {row["name"]}: unexpected program exception ref={ref_trap} fork={fork_trap}')
    if ref_trap and not fork_trap and row['name'].startswith(('fsqrt/', 'fsqrt./', 'fsqrts/', 'fsqrts./')):
        optional.append(row['name'])
        if (fork[0] >> 12) & 31 != row['expected']:
            bad += 1
            print(f'FAIL optional {i} {row["name"]}: fork FPRF={(fork[0] >> 12) & 31:02x}, '
                  f'expected={row["expected"]:02x}')
        # No reference FPSCR/CR exists for this instruction. Check the Rc relationship independently.
        if row['name'].split('/')[0].endswith('.') and (fork[1] >> 24) & 15 != fork[0] >> 28:
            bad += 1
            print(f'FAIL optional {i} {row["name"]}: CR1 does not match FPSCR')
        continue
    dev = deviation(row['name'], ref, fork) if ref != fork else None
    if dev:
        deviations[dev] += 1
        continue
    if ref != fork:
        bad += 1
        print(f'{i} {row["name"]}: ref FPSCR={ref[0]:08x} CR={ref[1]:08x}; '
              f'fork FPSCR={fork[0]:08x} CR={fork[1]:08x}')
    if row['expected'] is not None and cls != row['expected']:
        reference_bad += 1
        print(f'REFERENCE {i} {row["name"]}: FPRF={cls:02x}, expected={row["expected"]:02x}')
    if row['group']:
        coverage[row['group']].add(cls)
    if row['probe']:
        probes.append(f'{row["name"]}: ref={cls:02x} fork={(fork[0] >> 12) & 31:02x}')

Path('conversion-probes.txt').write_text('\n'.join(probes) + '\n')
for op, seen in sorted(coverage.items()):
    print(f'COVERAGE {op}: ' + ' '.join(f'{v:02x}' for v in sorted(seen)))
print(f'INFO fctiw/fctiwz: {len(probes)} probes written to conversion-probes.txt (compared, not ignored)')
if deviations:
    print('INFO reference deviations accepted: ' + ', '.join(f'{k} {v}' for k, v in sorted(deviations.items())))
if reference_bad:
    print(f'FAIL fprf reference classes: {reference_bad} unexpected; inspect reference semantics/optional opcodes')
else:
    print('PASS fprf reference classes: all available declared classes observed')
if absent:
    print(f'INFO optional sqrt: {absent} program exceptions in the reference and in the fork alike')
if optional:
    print(f'INFO optional sqrt: {len(optional)} reference program exceptions; '
          'fork checked against explicit FPRF classes and Rc relationship only')
print(f'FAIL fprf: {bad}/{len(records)} records differ' if bad else
      f'PASS fprf: {len(records) - len(optional) - absent - sum(deviations.values())} reference records, '
      f'FPSCR mask={meta["mask"]:08x} and CR identical')
if optional and not bad:
    print(f'PASS fprf optional sqrt: {len(optional)} fork class/CR1 checks (no reference execution)')
sys.exit(1 if bad or reference_bad else 0)
