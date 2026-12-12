# SPDX-License-Identifier: MPL-2.0
"""Synthetic update archives and Classic installation behaviour; no OS payloads."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/mkcard'))
import lha
import os4_updates as updates


def packed_bits(fields):
    bits = ''.join(format(value, f'0{width}b') for value, width in fields if width)
    bits += '0' * (-len(bits) % 8)
    return int(bits, 2).to_bytes(len(bits) // 8, 'big')


def constant_block(symbol, count, method=b'-lh5-'):
    pbits = 4 if method == b'-lh5-' else 5
    return packed_bits([(count, 16), (0, 5), (0, 5), (0, 9), (symbol, 9), (0, pbits), (0, pbits)])


def entry(name, data, method=b'-lh0-', compressed=None, level=0, comment=b''):
    """Independent tiny LHA writer for test-generated data only."""
    raw_name = name.encode('latin1')
    payload = data if compressed is None else compressed
    crc = struct.pack('<H', lha.crc16(data))
    prefix = method + struct.pack('<II', len(payload), len(data)) + bytes(4) + b'\x20' + bytes([level])
    if level in (0, 1):
        if level == 1:
            raw_name += b'\0' + comment
        body = prefix + bytes([len(raw_name)]) + raw_name + crc
        if level == 1:
            body += b'A\0\0'
        return bytes([len(body), sum(body) & 255]) + body + payload
    extension = b'\x01' + raw_name + b'\0\0'
    body = prefix + crc + b'A' + struct.pack('<H', len(extension)) + extension
    return struct.pack('<H', len(body) + 2) + body + payload


def archive(path, files):
    path.write_bytes(b''.join(entry(name, data) for name, data in files.items()) + b'\0')
    return hashlib.sha256(path.read_bytes()).hexdigest()


def put(base, name, data):
    p = base / name
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)
    return p


def base_system(tree, revision=14):
    system = tree / 'System'
    put(system, 'Libs/version.library', f'$VER: version.library 53.{revision} (fixture)\0'.encode())
    for name in updates.LAYOUTS:
        put(system, 'Kickstart/' + name, b'LABEL Synthetic\nMODULE Kickstart/A1200/scsi.device_ppc.kmod\n')
    put(system, 'Kickstart/diskboot.config', b'fixture.device 1 1\n')
    put(system, 'S/Startup-Sequence', b'old startup\n')
    put(system, 'Utilities/CatComp', b'obsolete')
    put(system, 'SDK/keep', b'untouched')
    return system


def package_files(number):
    mui, threshold = updates.MUI[number]
    bundled_mui = {1: 1, 2: 210, 3: 227}[number]
    revision = {1: 15, 2: 18, 3: 21}[number]
    data = {
        'Content/Workbench/Libs/version.library': f'$VER: version.library 53.{revision} (fixture)\0'.encode(),
        'Content/Workbench/C/Shared': b'common',
        'Content/WorkbenchClassic/C/Shared': b'classic',
        'Content/Kickstart/kernel': b'generic kernel',
        'Content/KickstartClassic/kernel': b'classic kernel',
        f'Content/{mui}/MUI/Libs/muimaster.library': f'$VER: muimaster.library 21.{bundled_mui} (fixture)\0'.encode(),
        'Content/SDK/keep': b'must not install',
        'Content/WorkbenchX5000/C/OtherMachine': b'must not install',
        'Content/Workbench/SObjs/libz.so.1.2.3': b'old zlib',
        'Content/Workbench/SObjs/libpng12.so': b'png fixture',
        'Content/Workbench/SObjs/libbz2.so.1.0.4': b'bzip fixture',
        'Content/Workbench/SObjs/libfontconfig.so.2.12.1': b'font fixture',
        'Content/Workbench/SObjs/libharfbuzz.so.0.9.28': b'text fixture',
    }
    if number < 3:
        data['Preinstall/System/Python/Lib/lib-dynload/time.so'] = b'preinstall fixture'
        data['Content/Workbench/Utilities/Installation_Utility'] = b'installer fixture'
        data['Content/Workbench/System/Media_Toolbox'] = b'media fixture'
        data['Content/Workbench/System/Media_Toolbox.info'] = b'icon fixture'
    if number == 2:
        data['Content/Workbench/S/Startup-Sequence'] = b'generic startup\n'
        data['Content/WorkbenchClassic/S/Startup-Sequence'] = b'classic startup\nIPrefs\n'
    if number == 3:
        data['Content/Workbench/SObjs/libz.so.1.2.13'] = b'new zlib'
        data['ChangeLog.guide'] = b'synthetic change log'
        data['ChangeLog.guide.info'] = b'synthetic icon'
    return {f'AmigaOS 4.1 Final Edition Update {number}/{name}': value for name, value in data.items()}


class LHATests(unittest.TestCase):
    def test_headers_crc_and_comments(self):
        self.assertEqual(lha.crc16(b'123456789'), 0xbb3d)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'fixture.lha'
            for level in (0, 1, 2):
                path.write_bytes(entry('Folder/File name', b'original fixture\0', level=level,
                                       comment=b'file comment, not part of name') + b'\0')
                self.assertEqual(list(lha.entries(path)), [('Folder/File name', b'original fixture\0')])
            bad = bytearray(path.read_bytes()); bad[-2] ^= 1; path.write_bytes(bad)
            with self.assertRaisesRegex(ValueError, 'CRC'):
                list(lha.entries(path))
            # Header size 256 has a zero first byte, but is not an end marker.
            name = 'x' * 227
            path.write_bytes(entry(name, b'fixture', level=2) + b'\0')
            self.assertEqual(list(lha.entries(path)), [(name, b'fixture')])

    def test_compressed_literals_and_matches(self):
        for method in (b'-lh5-', b'-lh6-', b'-lh7-'):
            self.assertEqual(lha.decode(constant_block(65, 17, method), 17, method), b'A' * 17)
            # Reject unavailable history; overlapping copies after a literal are valid.
            with self.assertRaisesRegex(ValueError, 'history'):
                lha.decode(constant_block(256, 4, method), 12, method)
            compressed = constant_block(65, 1, method)  # Blocks are bit-aligned, not byte-aligned.
            pbits = 4 if method == b'-lh5-' else 5
            fields = [(1, 16), (0, 5), (0, 5), (0, 9), (65, 9), (0, pbits), (0, pbits),
                      (3, 16), (0, 5), (0, 5), (0, 9), (256, 9), (0, pbits), (0, pbits)]
            self.assertEqual(lha.decode(packed_bits(fields), 10, method), b'A' * 10)
            with tempfile.TemporaryDirectory() as tmp:
                p = Path(tmp) / 'compressed.lha'
                p.write_bytes(entry('compressed', b'A' * 17, method, constant_block(65, 17, method)) + b'\0')
                self.assertEqual(list(lha.entries(p)), [('compressed', b'A' * 17)])
            with self.assertRaises(ValueError):
                lha.decode(compressed[:-1], 1, method)

    def test_nonconstant_tree(self):
        # Code-length tree has symbols 0 and 3; literal tree has A and B, both one bit.
        fields = [(4, 16), (4, 5), (1, 3), (0, 3), (0, 3), (0, 2), (1, 3), (67, 9)]
        fields += [(0, 1)] * 65 + [(1, 1), (1, 1), (0, 4), (0, 4)]
        fields += [(0, 1), (1, 1), (1, 1), (0, 1)]
        self.assertEqual(lha.decode(packed_bits(fields), 4, b'-lh5-'), b'ABBA')

    def test_unsafe_duplicate_and_truncated(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / 'bad.lha'
            for name in ('../escape', '/absolute', 'disk:file', 'nul.txt', 'bad\\..\\name'):
                p.write_bytes(entry(name, b'x') + b'\0')
                with self.assertRaises(ValueError):
                    list(lha.entries(p))
            p.write_bytes(entry('file', b'x') + entry('FILE', b'x') + b'\0')
            with self.assertRaisesRegex(ValueError, 'duplicate'):
                list(lha.entries(p))
            p.write_bytes(entry('file', b'payload')[:-2])
            with self.assertRaisesRegex(ValueError, 'truncated'):
                list(lha.entries(p))


class UpdateTests(unittest.TestCase):
    def test_three_updates_and_backups(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); system = base_system(root / 'disc')
            originals = {name: (system / 'Kickstart' / name).read_bytes() for name in updates.LAYOUTS}
            paths, identities = [], {}
            for number in (1, 2, 3):
                path = root / f'{number}.lha'
                identities[archive(path, package_files(number))] = number
                paths.append(path)
            with patch.dict(updates.ARCHIVES, identities, clear=True):
                reports = updates.apply_updates(system, paths)
            self.assertEqual([r['update'] for r in reports], [1, 2, 3])
            self.assertEqual([r['mui_installed'] for r in reports], [True, True, False])
            self.assertEqual(updates.version(system / 'Libs/version.library', 'version.library'), (53, 21))
            self.assertEqual((system / 'S/Startup-Sequence').read_bytes(), b'classic startup\nIPrefs\n')
            self.assertEqual((system / 'S/Startup-Sequence-preUpd2').read_bytes(), b'old startup\n')
            for name in updates.LAYOUTS:
                layout = system / 'Kickstart' / name
                self.assertEqual(layout.read_bytes(), originals[name] + b';\n; Update 1\nMODULE Kickstart/mounter.library\n')
                self.assertEqual(layout.read_bytes(), layout.with_name(name + '-preUpd2').read_bytes())
            for name in updates.Z_ALIASES:
                self.assertEqual((system / 'SObjs' / name).read_bytes(), b'new zlib')
                self.assertFalse((system / 'SObjs' / name).is_symlink())
            self.assertFalse((system / 'SObjs/libz.so.1.2.3').exists())
            self.assertFalse((system / 'Utilities/CatComp').exists())
            self.assertFalse((system / 'Utilities/Installation_Utility').exists())
            self.assertEqual((system / 'Utilities/Installation Utility').read_bytes(), b'installer fixture')
            self.assertEqual((system / 'System/Media Toolbox.info').read_bytes(), b'icon fixture')
            self.assertEqual((system / 'SDK/keep').read_bytes(), b'untouched')
            self.assertFalse((system / 'C/OtherMachine').exists())
            self.assertEqual((system / 'C/Shared').read_bytes(), b'classic')
            self.assertEqual((system / 'Kickstart/kernel').read_bytes(), b'classic kernel')
            self.assertEqual((system / 'ChangeLog.guide').read_bytes(), b'synthetic change log')
            self.assertEqual((system / 'System/Python/Lib/lib-dynload/time.so').read_bytes(), b'preinstall fixture')

    def test_prerequisites_unknown_archives_and_versions(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); system = base_system(root / 'disc')
            for update, minimum in ((2, '53.15'), (3, '53.18')):
                with self.assertRaisesRegex(ValueError, minimum):
                    updates.apply_tree(system, root / 'missing', update)
            p = root / 'unknown.lha'; p.write_bytes(b'unknown')
            with self.assertRaisesRegex(ValueError, 'unreviewed'):
                updates.apply_updates(system, [p])
            put(system, 'Libs/version.library', b'no version')
            with self.assertRaisesRegex(ValueError, 'unambiguously'):
                updates.apply_tree(system, root / 'missing', 1)

    def test_mui_thresholds_and_no_upper_os_bound(self):
        for number in (1, 2, 3):
            threshold = updates.MUI[number][1]
            for revision, expected in ((threshold[1] - 1, True), (threshold[1], False), (999, False)):
                with self.subTest(update=number, revision=revision), tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp); system = base_system(root / 'disc', revision=99)
                    mui = put(system, 'MUI/Libs/muimaster.library', f'$VER: muimaster.library 21.{revision} (fixture)\0'.encode())
                    original = mui.read_bytes()
                    for name, data in package_files(number).items():
                        put(root, name, data)
                    result = updates.apply_tree(system, root / f'AmigaOS 4.1 Final Edition Update {number}', number)
                    self.assertEqual(result['mui_installed'], expected)
                    if not expected:
                        self.assertEqual(mui.read_bytes(), original)


if __name__ == '__main__':
    unittest.main()
