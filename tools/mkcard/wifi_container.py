# SPDX-License-Identifier: MPL-2.0
"""AP603WF1: unchanged 1 MiB ROM followed by aligned, hashed Wi-Fi payloads."""
import argparse
import hashlib
from pathlib import Path
import struct

ROM_SIZE = 1024 * 1024
ALIGN = 4096
MAX_SIZE = 8 * 1024 * 1024
NAMES = ('cyfmac43455-sdio.bin', 'cyfmac43455-sdio.clm_blob', 'brcmfmac43455-sdio.txt')
MAGIC = b'AP603WF1'


def align(n):
    return (n + ALIGN - 1) & -ALIGN


def append(rom, files):
    if len(rom) != ROM_SIZE or set(files) != set(NAMES):
        raise ValueError('expected exactly 1 MiB ROM and three Wi-Fi files')
    out = bytearray(rom)
    out += MAGIC + struct.pack('<II', 3, 0)
    for name in NAMES:
        data = bytes(files[name])
        if not data or len(data) > MAX_SIZE // 2:
            raise ValueError('empty or oversized Wi-Fi file: ' + name)
        out += bytes(align(len(out)) - len(out))
        out += name.encode().ljust(32, b'\0') + struct.pack('<II', len(data), 0) + hashlib.sha256(data).digest()
        out += bytes(align(len(out)) - len(out))
        out += data
    out += bytes(align(len(out)) - len(out))
    if len(out) > MAX_SIZE:
        raise ValueError('Wi-Fi initramfs exceeds size limit')
    return bytes(out)


def parse(image):
    if not ROM_SIZE + 16 <= len(image) <= MAX_SIZE or image[ROM_SIZE:ROM_SIZE + 8] != MAGIC:
        raise ValueError('firmware missing: invalid container header')
    if struct.unpack_from('<II', image, ROM_SIZE + 8) != (3, 0):
        raise ValueError('firmware missing: invalid file count')
    pos = ROM_SIZE + 16
    result = {}
    def padding(end):
        nonlocal pos
        if end > len(image) or any(image[pos:end]):
            raise ValueError('invalid padding or truncated container')
        pos = end
    for expected in NAMES:
        padding(align(pos))
        if pos + 72 > len(image):
            raise ValueError('truncated file header')
        name, size, reserved, digest = struct.unpack_from('<32sII32s', image, pos)
        if name != expected.encode().ljust(32, b'\0') or reserved or not 0 < size <= MAX_SIZE // 2:
            raise ValueError('invalid or missing Wi-Fi file')
        pos += 72
        padding(align(pos))
        if size > len(image) - pos:
            raise ValueError('truncated Wi-Fi data')
        data = image[pos:pos + size]
        if hashlib.sha256(data).digest() != digest:
            raise ValueError('Wi-Fi SHA-256 mismatch')
        result[expected] = data
        pos += size
    padding(align(pos))
    if pos != len(image):
        raise ValueError('unexpected trailing bytes')
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--rom', type=Path, required=True, help='existing 1 MiB combined Kickstart/minirom')
    p.add_argument('--firmware-dir', type=Path, required=True, help='directory containing the three raw Wi-Fi files')
    p.add_argument('--output', type=Path, required=True)
    a = p.parse_args()
    from firmware_fetch import WIFI_EXPECTED
    files = {name: (a.firmware_dir / name).read_bytes() for name in NAMES}
    for name, data in files.items():
        if hashlib.sha256(data).hexdigest() != WIFI_EXPECTED[name]:
            p.error('Wi-Fi file differs from the reviewed development variant: ' + name)
    image = append(a.rom.read_bytes(), files)
    parse(image)
    with a.output.open('xb') as f:
        f.write(image)
    print('Created initramfs:', a.output.name)


if __name__ == '__main__':
    main()
