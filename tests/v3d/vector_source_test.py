#!/usr/bin/env python3
"""MPL-2.0. Source counterpart of check-vectors.py; no SDK/binary access or copied ABI prose."""
import pathlib,re
root=pathlib.Path(__file__).resolve().parents[2]
import os
note=pathlib.Path(os.environ.get('W3D_INTERFACE_TABLE', root/'tests/reference/interface-table.md'))
if not note.is_file():
    print('SKIP source vector ABI: optional interface table absent; run check-vectors.py on the built driver')
else:
    abi=note.read_text();abi=abi[abi.index('### 2.2'):abi.index('### 2.3')]
    expected={int(m[1]):m[2] for m in re.finditer(r'^\| (\d+) \| `?(-?\w+)',abi,re.M)}
    source=(root/'drivers/warp3d/driver.c').read_text()
    vectors=source.split('const APTR main_vectors[] =',1)[1].split('};',1)[0]
    names=re.findall(r'V\((\w+)\)',vectors)
    assert len(names)==79
    for i,name in enumerate(names):assert expected[76+4*i]==name,(76+4*i,name,expected[76+4*i])
    assert '(APTR)obtain, (APTR)release, 0, 0,' in vectors and '(APTR)-1' in vectors
    print('PASS driver source ABI: all 83 vector positions and terminator agree with check-vectors.py interface facts')
