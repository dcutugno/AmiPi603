# SPDX-License-Identifier: MPL-2.0
"""Small, dependency-free LHA reader: levels 0/1/2, lh0/lh5/lh6/lh7.

Original implementation of canonical Huffman + sliding-window decoding. It does
not execute archive content. CRCs, lengths and portable relative paths are checked.
Unsupported methods and header features fail closed. File metadata is not restored.
"""
from pathlib import Path
import struct


def crc16(data):
    crc = 0
    for value in data:
        crc = (crc >> 8) ^ CRC_TABLE[(crc ^ value) & 255]
    return crc


def _crc_table():
    result = []
    for value in range(256):
        for _ in range(8):
            value = (value >> 1) ^ (0xa001 if value & 1 else 0)
        result.append(value)
    return result


CRC_TABLE = _crc_table()


class Bits:
    def __init__(self, data):
        self.data = data
        self.offset = 0
        self.buffer = self.count = self.used = 0

    def peek(self, n):
        while self.count < n:
            value = self.data[self.offset] if self.offset < len(self.data) else 0
            self.offset += 1
            self.buffer = (self.buffer << 8) | value
            self.count += 8
        return (self.buffer >> (self.count - n)) & ((1 << n) - 1)

    def get(self, n):
        value = self.peek(n)
        self.used += n
        if self.used > len(self.data) * 8:
            raise ValueError('truncated LHA bitstream')
        self.count -= n
        self.buffer &= (1 << self.count) - 1
        return value


class Huffman:
    def __init__(self, lengths=None, constant=None):
        self.constant = constant
        if constant is not None:
            return
        self.width = min(10, max(lengths, default=0))
        if not self.width or max(lengths) > 16:
            raise ValueError('invalid LHA Huffman lengths')
        self.table = [None] * (1 << self.width)
        self.long = {}
        code = 0
        for length in range(1, 17):
            for symbol, size in enumerate(lengths):
                if size != length:
                    continue
                if code >= (1 << length):
                    raise ValueError('oversubscribed LHA Huffman tree')
                if length <= self.width:
                    first = code << (self.width - length)
                    self.table[first:first + (1 << (self.width - length))] = [(symbol, length)] * (1 << (self.width - length))
                else:
                    self.long[length, code] = symbol
                code += 1
            code <<= 1
        if code != 1 << 17:
            raise ValueError('incomplete LHA Huffman tree')

    def read(self, bits):
        if self.constant is not None:
            return self.constant
        entry = self.table[bits.peek(self.width)]
        if entry is not None:
            symbol, length = entry
            bits.get(length)
            return symbol
        code = bits.get(self.width)
        for length in range(self.width + 1, 17):
            code = (code << 1) | bits.get(1)
            if (length, code) in self.long:
                return self.long[length, code]
        raise ValueError('invalid LHA Huffman code')


def small_tree(bits, alphabet, count_bits, special=None):
    count = bits.get(count_bits)
    if count == 0:
        symbol = bits.get(count_bits)
        if symbol >= alphabet:
            raise ValueError('invalid LHA constant symbol')
        return Huffman(constant=symbol)
    if count > alphabet:
        raise ValueError('oversized LHA Huffman alphabet')
    lengths = []
    while len(lengths) < count:
        length = bits.get(3)
        if length == 7:
            while bits.get(1):
                length += 1
                if length > 16:
                    raise ValueError('oversized LHA code length')
        lengths.append(length)
        if len(lengths) == special:
            lengths.extend([0] * bits.get(2))
    if len(lengths) > count:
        raise ValueError('LHA zero run exceeds tree')
    return Huffman(lengths + [0] * (alphabet - count))


def decode(data, size, method):
    if method == b'-lh0-':
        if len(data) != size:
            raise ValueError('LHA stored size mismatch')
        return data
    dictionary_bits = {b'-lh5-': 13, b'-lh6-': 15, b'-lh7-': 16}.get(method)
    if dictionary_bits is None:
        raise ValueError('unsupported LHA compression method: ' + repr(method))
    bits = Bits(data)
    output = bytearray()
    while len(output) < size:
        count = bits.get(16)
        if count == 0:
            raise ValueError('empty LHA compressed block')
        lengths_tree = small_tree(bits, 19, 5, 3)
        n = bits.get(9)
        if n == 0:
            symbol = bits.get(9)
            if symbol >= 510:
                raise ValueError('invalid LHA literal symbol')
            literals = Huffman(constant=symbol)
        else:
            if n > 510:
                raise ValueError('oversized LHA literal tree')
            lengths = []
            while len(lengths) < n:
                symbol = lengths_tree.read(bits)
                if symbol < 3:
                    run = 1 if symbol == 0 else bits.get(4) + 3 if symbol == 1 else bits.get(9) + 20
                    lengths.extend([0] * run)
                else:
                    lengths.append(symbol - 2)
            if len(lengths) != n:
                raise ValueError('LHA zero run exceeds literal tree')
            literals = Huffman(lengths + [0] * (510 - n))
        distances = small_tree(bits, dictionary_bits + 1, 4 if dictionary_bits == 13 else 5)
        for _ in range(count):
            symbol = literals.read(bits)
            if symbol < 256:
                output.append(symbol)
            else:
                length = symbol - 253
                code = distances.read(bits)
                distance = (1 << (code - 1)) + bits.get(code - 1) if code else 0
                if len(output) + length > size:
                    raise ValueError('LHA match exceeds declared output')
                if distance >= len(output):
                    raise ValueError('LHA match refers before available history')
                for _ in range(length):
                    position = len(output) - distance - 1
                    output.append(output[position])
            if len(output) > size:
                raise ValueError('LHA block exceeds declared output')
    return bytes(output)


def safe_name(raw):
    name = raw.decode('latin1').replace('\\', '/').replace('\xff', '/')
    if name.endswith('/'):
        name = name[:-1]
    parts = name.split('/')
    reserved = {'con', 'prn', 'aux', 'nul', *(f'com{i}' for i in range(1, 10)), *(f'lpt{i}' for i in range(1, 10))}
    for part in parts:
        if (not part or part in ('.', '..') or part[-1] in ' .'
                or any(ord(c) < 32 or c in ':<>"|?*' for c in part)
                or part.split('.')[0].casefold() in reserved):
            raise ValueError('unsafe or nonportable LHA filename')
    return '/'.join(parts)


def entries(path):
    """Yield (portable name, bytes or None for a directory), checking every entry."""
    with Path(path).open('rb') as stream:
        seen = set()
        total = 0
        while True:
            first = stream.read(1)
            if not first:
                return
            rest = stream.read(20)
            # A level-2 header may have a zero low size byte (e.g. 256).
            # Only an all-zero suffix is the archive end marker/padding.
            if first == b'\0' and not rest.strip(b'\0'):
                if stream.read().strip(b'\0'):
                    raise ValueError('unexpected LHA trailing data')
                return
            if len(rest) != 20:
                raise ValueError('truncated LHA header')
            prefix = first + rest
            level = prefix[20]
            length = prefix[0] + 2 if level in (0, 1) else int.from_bytes(prefix[:2], 'little')
            if level not in (0, 1, 2) or length < 24:
                raise ValueError('unsupported LHA header')
            header = prefix + stream.read(length - 21)
            if len(header) != length:
                raise ValueError('truncated LHA header')
            if level in (0, 1) and sum(header[2:]) & 255 != header[1]:
                raise ValueError('LHA header checksum mismatch')
            packed, size = struct.unpack_from('<II', header, 7)
            method = header[2:7]
            dirname = b''
            if level in (0, 1):
                end = 22 + header[21]
                if end + 2 > length:
                    raise ValueError('invalid LHA filename length')
                name = header[22:end]
                # Amiga level-1 archives append a file comment after a NUL.
                if level == 1 and header[end + 2:end + 3] == b'A':
                    name = name.split(b'\0', 1)[0]
                crc = int.from_bytes(header[end:end + 2], 'little')
                extension_size = int.from_bytes(header[-2:], 'little') if level == 1 else 0
                cursor = None
            else:
                name = b''
                crc = int.from_bytes(header[21:23], 'little')
                extension_size = int.from_bytes(header[24:26], 'little')
                cursor = 26
            while extension_size:
                if extension_size < 3 or extension_size > 65535:
                    raise ValueError('invalid LHA extension size')
                if level == 1:
                    extension = stream.read(extension_size)
                    packed -= extension_size
                else:
                    extension = header[cursor:cursor + extension_size]
                    cursor += extension_size
                if len(extension) != extension_size:
                    raise ValueError('truncated LHA extension')
                kind, value = extension[0], extension[1:-2]
                if kind == 1:
                    name = value
                elif kind == 2:
                    dirname = value
                elif kind not in (0, 0x40, 0x41, 0x50, 0x51, 0x52, 0x53, 0x54):
                    raise ValueError('unsupported LHA header extension: ' + hex(kind))
                extension_size = int.from_bytes(extension[-2:], 'little')
            name = safe_name(dirname + name)
            if name.casefold() in seen:
                raise ValueError('duplicate LHA entry: ' + name)
            seen.add(name.casefold())
            total += size
            if packed < 0 or packed > 256 * 1024**2 or size > 256 * 1024**2 or total > 2 * 1024**3:
                raise ValueError('excessive LHA extraction size')
            data = stream.read(packed)
            if len(data) != packed:
                raise ValueError('truncated LHA payload')
            if method == b'-lhd-':
                if packed or size:
                    raise ValueError('invalid LHA directory entry')
                yield name, None
            else:
                output = decode(data, size, method)
                if crc16(output) != crc:
                    raise ValueError('LHA data CRC mismatch: ' + name)
                yield name, output


def extract(path, destination):
    destination = Path(destination).resolve()
    destination.mkdir(parents=True, exist_ok=True)
    for name, data in entries(path):
        target = destination / name
        if any(p.is_symlink() for p in (target, *target.parents)):
            raise ValueError('LHA destination contains a symbolic link')
        if data is None:
            target.mkdir(parents=True, exist_ok=True)
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            with target.open('xb') as out:
                out.write(data)
