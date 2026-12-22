# SPDX-License-Identifier: MPL-2.0
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/mkcard'))
import wifi_container  # noqa: E402

spec = importlib.util.spec_from_file_location('update_boot', ROOT / 'tools/mkcard/amipi603-update-boot.py')
update_boot = importlib.util.module_from_spec(spec)
spec.loader.exec_module(update_boot)

KICK = bytes(range(256)) * 2048
WIFI = {name: name.encode() * 7 for name in wifi_container.NAMES}


def card(boot, mini):
    (boot / 'overlays').mkdir(parents=True)
    rom = KICK + mini + b'\xff' * (512 * 1024 - len(mini))
    (boot / 'rom-bppc.bin').write_bytes(wifi_container.append(rom, WIFI))
    (boot / 'AmiPi603.img').write_bytes(b'old kernel')
    (boot / 'overlays/emu68.dtbo').write_bytes(b'old overlay')
    (boot / 'config.txt').write_text('dtparam=wifi_ssid=home\n')


class UpdateBootTests(unittest.TestCase):
    def test_update_keeps_kickstart_wifi_and_config(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp); boot = tmp / 'boot'; art = tmp / 'art'
            card(boot, b'\x11\x11old')
            art.mkdir()
            (art / 'AmiPi603.img').write_bytes(b'new kernel')
            (art / 'emu68.dtbo').write_bytes(b'new overlay')
            (art / 'minirom.bin').write_bytes(b'\x11\x11new minirom')
            update_boot.update(boot, art)
            rom = (boot / 'rom-bppc.bin').read_bytes()
            self.assertEqual(rom[:512 * 1024], KICK)
            self.assertTrue(rom[512 * 1024:].startswith(b'\x11\x11new minirom\xff'))
            self.assertEqual(wifi_container.parse(rom), WIFI)
            self.assertEqual((boot / 'AmiPi603.img').read_bytes(), b'new kernel')
            self.assertEqual((boot / 'overlays/emu68.dtbo').read_bytes(), b'new overlay')
            self.assertEqual((boot / 'AmiPi603.img.prev').read_bytes(), b'old kernel')
            self.assertEqual((boot / 'config.txt').read_text(), 'dtparam=wifi_ssid=home\n')

    def test_pi5_kernel_only_on_a_card_that_has_it(self):
        for has_pi5 in (False, True):
            with tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp); boot = tmp / 'boot'; art = tmp / 'art'
                card(boot, b'\x11\x11old')
                if has_pi5:
                    (boot / 'AmiPi603-pi5.img').write_bytes(b'old pi5')
                art.mkdir()
                for name, data in (('AmiPi603.img', b'new kernel'), ('AmiPi603-pi5.img', b'new pi5'),
                                   ('emu68.dtbo', b'new overlay'), ('minirom.bin', b'\x11\x11new')):
                    (art / name).write_bytes(data)
                done = update_boot.update(boot, art)
                self.assertEqual('AmiPi603-pi5.img' in done, has_pi5)
                self.assertEqual((boot / 'AmiPi603-pi5.img').is_file(), has_pi5)
                if has_pi5:
                    self.assertEqual((boot / 'AmiPi603-pi5.img').read_bytes(), b'new pi5')
                    self.assertEqual((boot / 'AmiPi603-pi5.img.prev').read_bytes(), b'old pi5')

    def test_bad_input_leaves_card_untouched(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp); boot = tmp / 'boot'; art = tmp / 'art'
            card(boot, b'\x11\x11old')
            before = {p: p.read_bytes() for p in boot.rglob('*') if p.is_file()}
            art.mkdir()
            (art / 'AmiPi603.img').write_bytes(b'new kernel')
            (art / 'emu68.dtbo').write_bytes(b'new overlay')
            (art / 'minirom.bin').write_bytes(b'not a minirom')
            with self.assertRaises(ValueError):
                update_boot.update(boot, art)
            self.assertEqual({p: p.read_bytes() for p in boot.rglob('*') if p.is_file()}, before)


if __name__ == '__main__':
    unittest.main()
