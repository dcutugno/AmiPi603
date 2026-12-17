# SPDX-License-Identifier: MPL-2.0
"""Read ISO9660 images with Rock Ridge names or Joliet, without mounting.

Only regular files/directories are extracted. Symlinks, relocation, multi-extent
files, duplicate names and unsafe paths are rejected rather than approximated.
"""
from pathlib import Path
import re
import struct

SECTOR = 2048
# Amiga names may contain characters Windows forbids (MUI's "<<Global>>.prefs").
# They are stored as %XX in the host tree and restored when the Amiga image is written.
HOST_ESCAPED = '%<>"|?*'


def host_name(name):
    return ''.join('%%%02X' % ord(c) if c in HOST_ESCAPED else c for c in name)


def amiga_name(name):
    codes = '|'.join('%02X' % ord(c) for c in HOST_ESCAPED)
    return re.sub('%(' + codes + ')', lambda x: chr(int(x[1], 16)), name)


def number(data, offset):
    little, big = struct.unpack_from('<I', data, offset)[0], struct.unpack_from('>I', data, offset + 4)[0]
    if little != big:
        raise ValueError('inconsistent ISO dual-endian integer')
    return little


class ISO:
    def __init__(self, path):
        self.file = Path(path).open('rb')
        self.size = Path(path).stat().st_size
        self.joliet = False
        self.skip = 0
        primary = supplementary = None
        try:
            for i in range(16, 80):
                b = self.read(i * SECTOR, SECTOR)
                if b[1:6] != b'CD001' or b[6] != 1:
                    raise ValueError('not an ISO9660 image')
                if b[0] == 1:
                    primary = b
                if b[0] == 2 and b[88:91] in (b'%/@', b'%/C', b'%/E'):
                    supplementary = b
                if b[0] == 255:
                    break
            if primary is None:
                raise ValueError('ISO primary volume descriptor missing')
            root = primary[156:190]
            first = self.read(number(root, 2) * SECTOR, SECTOR)
            record = first[:first[0]]
            start = 33 + record[32] + (record[32] % 2 == 0)
            su = record[start:]
            rock = su[:7] == b'SP\x07\x01\xbe\xef\x00' and self.has_rock_names(root)
            if not rock and supplementary:
                self.joliet = True
                root = supplementary[156:190]
            if struct.unpack_from('<H', primary, 128)[0] != SECTOR:
                raise ValueError('unsupported ISO logical block size')
            self.root = root
        except BaseException:
            self.file.close()
            raise

    def has_rock_names(self, root):
        """Rock Ridge attributes without NM names (as some mastering tools write) leave only 8.3-style
        names; then the Joliet tree, if present, is the one that carries the real file names."""
        data = self.read(number(root, 2) * SECTOR, min(number(root, 10), 64 * SECTOR))
        offset = 0
        while offset < len(data):
            length = data[offset]
            if not length:
                offset = (offset // SECTOR + 1) * SECTOR
                continue
            if length < 34 or offset + length > len(data):
                return False
            r = data[offset:offset + length]
            offset += length
            if r[33:33 + r[32]] in (b'\x00', b'\x01'):
                continue
            su = 33 + r[32] + (r[32] % 2 == 0)
            if any(tag == b'NM' for tag, _ in self.system_use(r[su:])):
                return True
        return False

    def read(self, offset, size):
        if offset < 0 or size < 0 or offset + size > self.size:
            raise ValueError('ISO extent outside image')
        self.file.seek(offset)
        data = self.file.read(size)
        if len(data) != size:
            raise ValueError('truncated ISO')
        return data

    def system_use(self, data, depth=0):
        if depth > 8:
            raise ValueError('ISO continuation nesting too deep')
        pos = 0
        while pos + 4 <= len(data):
            length = data[pos + 2]
            if length < 4 or pos + length > len(data):
                # Padding or a vendor extension that does not follow SUSP framing ends the area (SUSP 5.3):
                # names and continuations already seen stay valid, nothing beyond is interpreted.
                return
            entry = data[pos:pos + length]
            tag = entry[:2]
            if tag == b'ST':
                return
            if tag == b'CE':
                if length != 28:
                    raise ValueError('invalid ISO continuation')
                count = number(entry, 20)
                if count > 65536:
                    raise ValueError('oversized ISO continuation')
                yield from self.system_use(self.read(number(entry, 4) * SECTOR + number(entry, 12), count), depth + 1)
            else:
                yield tag, entry[4:]
            pos += length

    def extract(self, target):
        target = Path(target)
        target.mkdir(parents=True, exist_ok=True)
        visited = set()
        total = 0

        def walk(record, dest, depth):
            nonlocal total
            extent, size = number(record, 2), number(record, 10)
            if depth > 64 or extent in visited or size > 32 * 1024 * 1024:
                raise ValueError('invalid ISO directory tree')
            visited.add(extent)
            data = self.read(extent * SECTOR, size)
            offset = 0
            names = set()
            while offset < len(data):
                length = data[offset]
                if not length:
                    offset = (offset // SECTOR + 1) * SECTOR
                    continue
                if length < 34 or offset + length > len(data):
                    raise ValueError('invalid ISO directory record')
                r = data[offset:offset + length]
                offset += length
                raw = r[33:33 + r[32]]
                if raw in (b'\x00', b'\x01'):
                    continue
                if r[25] & 0x80 or r[26] or r[27]:
                    raise ValueError('multi-extent/interleaved ISO file unsupported')
                if self.joliet:
                    name = raw.decode('utf-16-be').split(';')[0]
                else:
                    # Amiga-mastered discs store mixed-case Latin-1 names directly in the ISO9660 name field.
                    name = raw.decode('latin-1').split(';')[0].rstrip('.')
                    su = 33 + r[32] + (r[32] % 2 == 0)
                    rr = []
                    for tag, payload in self.system_use(r[su:]):
                        if tag in (b'SL', b'CL', b'RE', b'PL'):
                            raise ValueError('ISO links or relocated directories unsupported')
                        if tag == b'NM':
                            if not payload or payload[0] & ~1:
                                raise ValueError('unsupported Rock Ridge name')
                            rr.append(payload[1:])
                    if rr:
                        name = b''.join(rr).decode('utf-8')
                if (not name or name in ('.', '..') or any(c in name for c in '/\\:\x00')
                        or name[-1:] in (' ', '.') or any(ord(c) < 32 for c in name)
                        or name.casefold() in names):
                    raise ValueError('unsafe or duplicate ISO filename')
                names.add(name.casefold())
                path = dest / host_name(name)
                if r[25] & 2:
                    path.mkdir()
                    walk(r, path, depth + 1)
                else:
                    length = number(r, 10)
                    total += length
                    if total > self.size * 2:
                        raise ValueError('excessive ISO extraction size')
                    with path.open('xb') as out:
                        pos = number(r, 2) * SECTOR
                        for off in range(0, length, 1024 * 1024):
                            out.write(self.read(pos + off, min(1024 * 1024, length - off)))
        try:
            walk(self.root, target, 0)
        finally:
            self.file.close()
