# SPDX-License-Identifier: MPL-2.0
"""Card wizard: folder scan, Wi-Fi checks, engine arguments, write and read-back on a plain file."""
import hashlib
import importlib.util
import os
import plistlib
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/mkcard'))
import diskwrite      # noqa: E402
import find_inputs    # noqa: E402
import os4_updates    # noqa: E402


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools/mkcard' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


card = load('card', 'amipi603-card.py')
mkcard = load('mkcard', 'amipi603-mkcard.py')


class WizardTests(unittest.TestCase):
    def test_scan(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp); (d / 'os4').mkdir()
            (d / 'kick.rom').write_bytes(b'\x11\x14\x4e\xf9' + bytes(8) + bytes([0, 40, 0, 68]) + bytes(512 * 1024 - 16))
            (d / 'swapped.rom').write_bytes(b'\x14\x11\xf9\x4e' + bytes(512 * 1024 - 4))
            (d / 'short.rom').write_bytes(b'\x11\x14\x4e\xf9' + bytes(256 * 1024 - 4))
            (d / 'os4' / 'AmigaOS4.1FE.iso').write_bytes(b'x')
            (d / 'u3.lha').write_bytes(b'three'); (d / 'u1.lha').write_bytes(b'one'); (d / 'other.lha').write_bytes(b'?')
            ids = {hashlib.sha256(b'one').hexdigest(): 1, hashlib.sha256(b'three').hexdigest(): 3}
            with patch.dict(os4_updates.ARCHIVES, ids, clear=True):
                found = find_inputs.scan(d)
            self.assertEqual([p.name for p in found['iso']], ['AmigaOS4.1FE.iso'])
            self.assertEqual([(p.name, v, label) for p, v, label in found['kickstart']],
                             [('kick.rom', (40, 68), 'Untested: Kickstart 40.68')])
            self.assertEqual({n: p.name for n, p in found['updates'].items()}, {1: 'u1.lha', 3: 'u3.lha'})
            self.assertEqual([p.name for p in found['unknown_lha']], ['other.lha'])
            (d / 'old.rom').write_bytes(b'\x11\x14\x4e\xf9' + bytes(8) + bytes([0, 37, 0, 175]) + bytes(512 * 1024 - 16))
            with patch.dict(find_inputs.TESTED, {hashlib.sha1((d / 'kick.rom').read_bytes()).hexdigest(): 'tested A1200'}):
                again = find_inputs.scan(d)
            self.assertEqual([(p.name, label) for p, _, label in again['kickstart']], [('kick.rom', 'tested A1200')])  # 2.x left out
            # Updates go to the engine in installation order, with the bundled files and offline.
            with patch.dict(os.environ, {'AMIPI603_DATA': '/data'}):
                argv = card.build_argv('a.iso', 'k.rom', 'ntsc', 'out.img', 2048, found['updates'])
            self.assertEqual([argv[i + 1] for i, a in enumerate(argv) if a == '--update'], [str(d / 'u1.lha'), str(d / 'u3.lha')])
            self.assertIn('--offline', argv)
            self.assertEqual(argv[argv.index('--artifacts') + 1], str(Path('/data/ntsc')))

    def test_wifi_values(self):
        mkcard.check_wifi('Home Net', 'secret-pass')
        for ssid, psk in (('a,b', 'secret-pass'), (' x', 'secret-pass'), ('Café', 'secret-pass'), ('x', 'short'),
                          ('x', 'pass\nword'), ('', 'secret-pass')):
            with self.subTest(ssid=ssid, psk=psk), self.assertRaises(ValueError):
                mkcard.check_wifi(ssid, psk)

    def test_write_verify(self):
        with tempfile.TemporaryDirectory() as tmp:
            image, target = Path(tmp) / 'card.img', Path(tmp) / 'disk'
            data = os.urandom(3 * (1 << 20) + 4096)
            image.write_bytes(data)
            target.write_bytes(b'\xee' * (len(data) + 8192))      # a card larger than the image
            seen = []
            diskwrite.write_verify(str(image), str(target), lambda phase, done, total: seen.append(phase))
            self.assertEqual(target.read_bytes()[:len(data)], data)
            self.assertEqual(target.read_bytes()[len(data):], b'\xee' * 8192)
            self.assertEqual((seen[0], seen[-1]), ('write', 'verify'))
            # A card that does not keep what is written is reported.
            real_open = open
            def lossy(path, mode='r', *a, **k):
                f = real_open(path, mode, *a, **k)
                if path == str(target) and mode == 'rb':
                    f.seek(5000)
                    return type('F', (), {'read': lambda self, n: b'\0' * n, '__enter__': lambda self: self,
                                          '__exit__': lambda self, *e: f.close()})()
                return f
            with patch('builtins.open', lossy), self.assertRaises(ValueError):
                diskwrite.write_verify(str(image), str(target))
            image.write_bytes(data[:1000])
            with self.assertRaises(ValueError):
                diskwrite.write_verify(str(image), str(target))

    def test_helper_refuses_other_devices(self):
        with patch.object(diskwrite, '_mac_disks', return_value=[diskwrite.Disk('disk4', 'SD', 32 * 10**9, '/dev/disk4')]):
            for device in ('/dev/disk0', '/dev/disk4s1', '/etc/passwd'):
                with self.subTest(device=device), self.assertRaises(SystemExit):
                    diskwrite.helper_main('card.img', device, 'status')


class MacDisks(unittest.TestCase):
    def test_built_in_card_slot_but_never_the_macs_own_drive(self):
        info = {'/': {'ParentWholeDisk': 'disk3'},
                'disk0': {'Internal': True, 'BusProtocol': 'Apple Fabric', 'TotalSize': 256 * 10**9, 'MediaName': 'SSD'},
                'disk3': {'Internal': False, 'BusProtocol': 'USB', 'TotalSize': 256 * 10**9, 'MediaName': 'Started from'},
                'disk4': {'Internal': False, 'BusProtocol': 'USB', 'TotalSize': 32 * 10**9, 'MediaName': 'USB reader'},
                'disk5': {'Internal': True, 'BusProtocol': 'Secure Digital', 'TotalSize': 31 * 10**9, 'MediaName': 'SDXC'},
                'disk6': {'Internal': False, 'BusProtocol': 'USB', 'TotalSize': 2 * 10**12, 'MediaName': 'Backup'},
                'disk7': {'BusProtocol': 'SATA', 'TotalSize': 128 * 10**9, 'MediaName': 'Unknown place'}}

        def run(args):
            if args[1] == 'list':
                return plistlib.dumps({'WholeDisks': [name for name in info if name != '/']})
            return plistlib.dumps(info[args[-1]])
        with patch.object(diskwrite, '_run', side_effect=run):
            self.assertEqual([d.path for d in diskwrite._mac_disks()], ['/dev/disk4', '/dev/disk5'])


if __name__ == '__main__':
    unittest.main()
