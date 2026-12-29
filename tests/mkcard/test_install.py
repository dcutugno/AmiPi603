# SPDX-License-Identifier: MPL-2.0
"""Synthetic installed-system and RDB order checks; no licensed payloads."""
import contextlib
import hashlib
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/mkcard'))
import os4_install
import rdb_order as rdb


def wb_record(name):
    value = name.encode()
    return struct.pack('>II', 0x10000000, len(value)) + value


def disc_extras():
    icon = bytearray(78); icon[:2] = b'\xe3\x10'
    data = {'Installation-Files/' + name: ('installed ' + name).encode() for name in
            ('User-Startup', 'Disk.info', 'AmiDock.amiga.com.xml', 'wbpattern.prefs', 'Workbench.prefs')}
    data['Installation-Files/Startup-Sequence'] = b'BindDrivers\nLoadMonDrvs\nIPrefs\nLoadWB\n'
    data['Installation-Files/wbstartup.prefs'] = bytes.fromhex('000c6fbd00000001') + wb_record('SYS:System/Keep') + wb_record('SYS:Storage/Post-Install')
    data['Installation-Files/RTG'] = b'generic monitor'
    data['Installation-Support/BuildScreenModePrefs'] = b'synthetic screen mode tool'
    data['Installation-Files/RTG.info'] = bytes(icon)
    for name in ('libz.so.1.2.3', 'libbz2.so.1.0.4', 'libpng12.so'):
        data['System/SObjs/' + name] = ('synthetic ' + name).encode()
    data['System/Prefs/Env-Archive/Sys/wbstartup.prefs'] = b'old startup preferences'
    data['System/Storage/Monitors/Native'] = b'stored monitor'
    data['System/Fonts/Fixture/12'] = b'font data'
    data['System/Fonts.info'] = b'font icon'
    data['AmigaOS4.1-Installation'] = b'not executable: synthetic installer placeholder'
    return data


class InstallTests(unittest.TestCase):
    def test_installed_root_and_choices(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); disc = root / 'disc'
            data = disc_extras()
            data.update({'System/Kickstart/KickLayout-A1200': b'MODULE Kickstart/A1200/ATAPIismajik\nMODULE Kickstart/cybppc.device\n;MODULE Kickstart/BootVGA.kmod\nMODULE Kickstart/ATechA1200Fix\n',
                         'System/S/Startup-Sequence': b'live startup',
                         'System/Devs/Monitors/Old': b'active monitor',
                         'System/C/Fixture': b'command'})
            for name, value in data.items():
                p = disc / name; p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(value)
            result = os4_install.prepare(disc, root / 'installed')
            self.assertEqual((result / 'S/Startup-Sequence').read_bytes(), b'BindDrivers\nLoadMonDrvs\nIPrefs\nLoadWB\n')
            self.assertEqual((result / 'C/Fixture').read_bytes(), b'command')
            self.assertFalse((result / 'System/Kickstart').exists())
            self.assertFalse((result / 'Installation-Files').exists())
            self.assertFalse((result / 'Storage/Post-Install').exists())
            self.assertEqual(list((result / 'Devs/Monitors').iterdir()), [])
            self.assertEqual((result / 'Storage/Monitors/Native').read_bytes(), b'stored monitor')
            self.assertEqual((result / 'SObjs/libz.so').read_bytes(), (result / 'SObjs/libz.so.1.2.3').read_bytes())
            self.assertEqual((result / 'Prefs/Env-Archive/Sys/wbstartup.prefs').read_bytes(), bytes.fromhex('000c6fbd00000001') + wb_record('SYS:System/Keep'))
            lines = (result / 'Kickstart/KickLayout-A1200').read_bytes().splitlines()
            self.assertTrue(lines[0].startswith(b';')); self.assertTrue(lines[1].startswith(b';'))
            self.assertFalse(lines[2].startswith(b';')); self.assertTrue(lines[3].startswith(b';'))
            self.assertEqual((disc / 'System/S/Startup-Sequence').read_bytes(), b'live startup')

    def test_bad_preferences_fail(self):
        for data in (b'unknown', bytes.fromhex('000c6fbd00000001') + b'\x10'):
            with self.assertRaises(ValueError):
                os4_install.startup_preferences(data)


class RDBTests(unittest.TestCase):
    def test_reorder_and_corrections_preserve_every_other_value_and_data(self):
        from amitools.tools import rdbtool
        for partitions in (1, 2):
            with self.subTest(partitions=partitions), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp); image = root / 'disk.hdf'; ffs = root / 'fs'
                ffs.write_bytes(bytes(range(256)) * 9)
                commands = [str(image), 'create', 'chs=128,16,32', '+', 'init', 'rdb_cyls=8', '+',
                            'fsadd', str(ffs), 'dostype=DOS7', 'version=53.2', '+', 'add',
                            'size=16MiB' if partitions == 2 else 'size=100%', 'name=DH0', 'dostype=DOS7', 'bootable=true', 'pri=5']
                if partitions == 2:
                    commands += ['+', 'add', 'size=14MiB', 'name=DH1', 'dostype=DOS7']
                with contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(rdbtool.main(commands), 0)
                with image.open('r+b') as out:
                    out.seek(2 * 1024**2); out.write(bytes(range(256)) * 1000)
                    before, order = rdb.layout(out)
                original = image.read_bytes()
                rdb.reorder(image)
                result = image.read_bytes()
                self.assertEqual(hashlib.sha256(original[2 * 1024**2:]).digest(), hashlib.sha256(result[2 * 1024**2:]).digest())
                with image.open('rb') as stream:
                    after, new_order = rdb.layout(stream)
                self.assertEqual(new_order, list(range(len(order))))
                self.assertEqual([after[i][:4] for i in range(partitions + 2)], [b'RDSK'] + [b'PART'] * partitions + [b'FSHD'])
                # What Media Toolbox rejects in the amitools RDB: last-disk flags, boot code pointer 0, host ID 0
                self.assertEqual(rdb.word(after[0], 5), rdb.word(before[0], 5) & ~0x05)
                self.assertEqual([rdb.word(after[0], i) for i in range(10, 16)], [rdb.END] * 6)
                self.assertEqual({rdb.word(block, 3) for block in after.values()}, {7})
                for new, old in enumerate(order):
                    a, b = bytearray(before[old]), bytearray(after[new])
                    fields = ((2, 5, 7, 8, *range(10, 16), 38) if old == 0 else
                              (2, 3, 4, 18) if a[:4] == b'FSHD' else (2, 3, 4))
                    for field in fields:
                        rdb.put(a, field, 0); rdb.put(b, field, 0)
                    self.assertEqual(a, b)  # Includes every LSEG byte and every partition environment value.
                rdb.reorder(image)
                self.assertEqual(image.read_bytes(), result)
                # Invalid input must not be partially rewritten.
                broken = bytearray(result); broken[8] ^= 1; image.write_bytes(broken)
                with self.assertRaises(ValueError):
                    rdb.reorder(image)
                self.assertEqual(image.read_bytes(), broken)


if __name__ == '__main__':
    unittest.main()
