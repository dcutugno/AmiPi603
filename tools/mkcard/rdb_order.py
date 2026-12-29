# SPDX-License-Identifier: MPL-2.0
"""Reorder an amitools RDB, and correct what Media Toolbox rejects in it, without changing geometry or payloads."""
from pathlib import Path
import struct

END = 0xffffffff
SIZE = 512


def word(block, index):
    return struct.unpack_from('>I', block, index * 4)[0]


def put(block, index, value):
    struct.pack_into('>I', block, index * 4, value)


def checksum(block):
    count = word(block, 1)
    if not 5 <= count <= SIZE // 4:
        raise ValueError('invalid RDB checksum length')
    return sum(struct.unpack_from(f'>{count}I', block)) & END


def layout(stream, offset=0):
    """Validate chains and return all live blocks in Media Toolbox order."""
    def read(number, kind, low=0, high=0):
        if not low <= number <= high:
            raise ValueError('RDB pointer outside reserved blocks')
        stream.seek(offset + number * SIZE)
        block = bytearray(stream.read(SIZE))
        if len(block) != SIZE or block[:4] != kind or checksum(block):
            raise ValueError('invalid RDB block type, length or checksum')
        return block
    root = read(0, b'RDSK')
    low, high = word(root, 32), word(root, 33)
    if word(root, 4) != SIZE or low != 0 or high > 32767:
        raise ValueError('unsupported RDB reserved area')
    if word(root, 6) != END or word(root, 9) != END:
        raise ValueError('RDB bad-block or drive-init chains are unsupported')
    blocks = {0: root}
    def chain(start, kind):
        numbers = []
        while start != END:
            if start in blocks:
                raise ValueError('RDB chain cycle or shared block')
            block = read(start, kind, low, high)
            blocks[start] = block
            numbers.append(start)
            start = word(block, 4)
        return numbers
    parts = chain(word(root, 7), b'PART')
    headers = chain(word(root, 8), b'FSHD')
    segments = []
    for number in headers:
        segments += chain(word(blocks[number], 18), b'LSEG')
    if not parts or not headers or not segments:
        raise ValueError('RDB partition or filesystem chain missing')
    for number in parts:
        block = blocks[number]
        # DosEnvec: surfaces, blocks/track and low cylinder, at longwords 35/37/41.
        first = word(block, 35) * word(block, 37) * word(block, 41)
        if first <= high:
            raise ValueError('RDB reserved area overlaps partition data')
    if word(root, 38) != max(blocks):
        raise ValueError('RDB HighRDSKBlock does not match live blocks')
    return blocks, [0, *parts, *headers, *segments]


def reorder(path):
    """Validate completely before writing; write only reserved metadata blocks."""
    with Path(path).open('r+b') as stream:
        blocks, order = layout(stream)
        mapping = {old: new for new, old in enumerate(order)}
        revised = {}
        for old in order:
            block = bytearray(blocks[old])
            fields = (7, 8) if old == 0 else (4, 18) if block[:4] == b'FSHD' else (4,)
            for field in fields:
                pointer = word(block, field)
                put(block, field, END if pointer == END else mapping[pointer])
            if old == 0:
                put(block, 38, len(order) - 1)
                # Not the last disk (RDBFF_LAST) or target (RDBFF_LASTTID): the FAT partition follows as unit 1.
                put(block, 5, word(block, 5) & ~0x05)
                # No boot code and the reserved longwords: amitools leaves 0, which points at the RDB itself.
                for field in range(10, 16):
                    put(block, field, END)
            else:
                put(block, 3, word(blocks[0], 3))  # amitools leaves host ID 0 in FSHD and LSEG
            put(block, 2, 0)
            put(block, 2, -checksum(block) & END)
            revised[mapping[old]] = block
        if max(revised) > word(blocks[0], 33):
            raise ValueError('reordered RDB exceeds reserved area')
        for number in sorted(blocks.keys() | revised.keys()):
            stream.seek(number * SIZE)
            stream.write(revised.get(number, bytes(SIZE)))
        stream.flush()
        _, actual = layout(stream)
        if actual != list(range(len(order))):
            raise ValueError('RDB reorder readback failed')
    return {'partitions': sum(b[:4] == b'PART' for b in blocks.values()),
            'filesystem_headers': sum(b[:4] == b'FSHD' for b in blocks.values()),
            'load_segments': sum(b[:4] == b'LSEG' for b in blocks.values()),
            'high_rdsk_block': len(order) - 1}
