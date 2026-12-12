# SPDX-License-Identifier: MPL-2.0
"""Optional owner-side extraction check. Skips when archives or 7z are absent.

Every file is compared with an independent 7z extraction, including packages not
selected for Classic. All proprietary output stays in a temporary directory.
"""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/mkcard'))
import lha
import os4_updates
import os4_install
from iso9660 import ISO

ARCHIVE_DIR = Path(os.environ.get('AMIPI603_OS4_ARCHIVES', ROOT / 'private' / 'os4'))
NAMES = ('AmigaOS4.1FinalEditionUpdate1.lha', 'AmigaOS4.1FinalEditionUpdate2-53.14.lha',
         'AmigaOS4.1FinalEditionUpdate3-53.34.lha')


class LocalArchiveTests(unittest.TestCase):
    @unittest.skipUnless((ARCHIVE_DIR / 'ClassicInstallCD-53.71.iso').is_file()
                         and all((ARCHIVE_DIR / n).is_file() for n in NAMES),
                         'optional owned Classic ISO and updates are required')
    def test_real_iso_installed_root(self):
        with tempfile.TemporaryDirectory(prefix='os4-installed-') as tmp:
            root = Path(tmp)
            ISO(ARCHIVE_DIR / 'ClassicInstallCD-53.71.iso').extract(root / 'iso')
            system = os4_install.prepare(root / 'iso', root / 'system')
            reports = os4_updates.apply_updates(system, [ARCHIVE_DIR / name for name in NAMES])
            self.assertEqual(reports[-1]['version'], [53, 21])
            self.assertEqual(os4_updates.version(system / 'MUI/Libs/muimaster.library', 'muimaster.library'), (21, 210))
            for name in ('C', 'Devs', 'Libs', 'Kickstart', 'Prefs/Env-Archive', 'S', 'Storage', 'Utilities', 'SObjs'):
                self.assertTrue(os4_updates.locate(system, name).is_dir())
            for name in ('Installation-Files', 'Installation-Support', 'AmigaOS4.1-Installation', 'Storage/Post-Install', 'System/Kickstart'):
                self.assertFalse((system / name).exists())
            self.assertNotIn(b'Installation-Files', os4_updates.locate(system, 'S/Startup-Sequence').read_bytes())
            self.assertNotIn(b'Post-Install', os4_updates.locate(system, 'Prefs/Env-Archive/Sys/wbstartup.prefs').read_bytes())
            self.assertEqual((system / 'SObjs/libz.so').read_bytes(), (system / 'SObjs/libz.so.1.2.13').read_bytes())

    @unittest.skipUnless(shutil.which('7z') and all((ARCHIVE_DIR / n).is_file() for n in NAMES),
                         'optional owned archives and 7z are required')
    def test_all_archive_files_match_7z(self):
        for number, name in enumerate(NAMES, 1):
            with self.subTest(update=number), tempfile.TemporaryDirectory(prefix='os4-reference-') as tmp:
                archive = (ARCHIVE_DIR / name).resolve()
                self.assertEqual(os4_updates.identify(archive), number)
                reference = Path(tmp) / 'reference'
                result = subprocess.run(['7z', 'x', '-y', '-o' + str(reference), str(archive)],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, '7z extraction failed')
                expected = {p.relative_to(reference).as_posix(): (p.stat().st_size, hashlib.sha256(p.read_bytes()).hexdigest())
                            for p in reference.rglob('*') if p.is_file()}
                actual = {name: (len(data), hashlib.sha256(data).hexdigest())
                          for name, data in lha.entries(archive) if data is not None}
                self.assertEqual(actual, expected)
                print(f'Update {number}: {len(actual)} files, {sum(size for size, _ in actual.values())} bytes match 7z')


if __name__ == '__main__':
    unittest.main()
