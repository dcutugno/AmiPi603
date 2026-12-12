# SPDX-License-Identifier: MPL-2.0
"""Per-file pinned download/cache tests using only synthetic data and a fake HTTP response."""
import hashlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/mkcard'))
import firmware_fetch as f

DATA = b'synthetic firmware'
PIN = {'repository': 'fixture/project', 'revision': 'a' * 40, 'path': 'boot/file.bin',
       'sha256': hashlib.sha256(DATA).hexdigest()}


class Response(io.BytesIO):
    def __init__(self, data, url='https://raw.githubusercontent.com/fixture/project/' + 'a' * 40 + '/boot/file.bin'):
        super().__init__(data); self.url = url
    def geturl(self): return self.url


class FetchTests(unittest.TestCase):
    def test_download_cache_and_offline(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(f, 'PINS', {'boot': {'file.bin': PIN}}):
            with patch.object(f.urllib.request, 'urlopen', return_value=Response(DATA)) as request:
                self.assertEqual(f.collect(tmp, wifi=False), {'file.bin': DATA})
                self.assertEqual(request.call_count, 1)
                self.assertIn(PIN['revision'] + '/boot/file.bin', request.call_args.args[0])
            with patch.object(f.urllib.request, 'urlopen', side_effect=AssertionError('unexpected network')):
                self.assertEqual(f.collect(tmp, offline=True, wifi=False), {'file.bin': DATA})
                (Path(tmp) / 'file.bin').write_bytes(b'changed')
                with self.assertRaises(ValueError): f.collect(tmp, offline=True, wifi=False)
        with tempfile.TemporaryDirectory() as tmp, patch.object(f, 'PINS', {'boot': {'file.bin': PIN}}):
            with self.assertRaises(ValueError): f.collect(tmp, offline=True, wifi=False)

    def test_reject_bad_download(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp) / 'file.bin'
            with patch.object(f.urllib.request, 'urlopen', return_value=Response(DATA + b'changed')):
                with self.assertRaises(ValueError): f.download(PIN, target)
            with patch.object(f.urllib.request, 'urlopen', return_value=Response(DATA, 'https://example.com/x')):
                with self.assertRaises(ValueError): f.download(PIN, target)
            self.assertEqual(list(Path(tmp).iterdir()), [])

    def test_real_pins_are_complete(self):
        for group in ('boot', 'wifi'):
            for name, pin in f.PINS[group].items():
                self.assertRegex(pin['revision'], '^[0-9a-f]{40}$', name)
                self.assertRegex(pin['sha256'], '^[0-9a-f]{64}$', name)
        self.assertEqual(set(f.WIFI_EXPECTED), {'cyfmac43455-sdio.bin', 'cyfmac43455-sdio.clm_blob', 'brcmfmac43455-sdio.txt'})


if __name__ == '__main__': unittest.main()
