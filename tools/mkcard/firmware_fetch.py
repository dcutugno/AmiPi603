# SPDX-License-Identifier: MPL-2.0
"""Fetch the pinned Raspberry Pi boot and Cypress Wi-Fi files, one file at a time, and check SHA-256.

Each file comes from its official repository at a fixed revision (firmware-pins.json); the pinned
set is the one AmiPi603 was tested with. Files are cached by name; a cached or offline file is used
only if its SHA-256 matches the pin. These binaries are never part of the AmiPi603 release archive.
"""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
import urllib.parse
import urllib.request

PINS = json.loads(Path(__file__).with_name('firmware-pins.json').read_text())
WIFI_EXPECTED = {k: v['sha256'] for k, v in PINS['wifi'].items() if k != 'CYPRESS-COPYRIGHT.txt'}
MAX_FILE = 16 * 1024 * 1024


def url_for(pin):
    return 'https://raw.githubusercontent.com/' + pin['repository'] + '/' + pin['revision'] + '/' + pin['path']


def download(pin, target):
    with urllib.request.urlopen(url_for(pin), timeout=60) as response:
        final = urllib.parse.urlparse(response.geturl())
        if final.scheme != 'https' or final.hostname != 'raw.githubusercontent.com':
            raise ValueError('unexpected firmware download origin')
        data = response.read(MAX_FILE + 1)
    if len(data) > MAX_FILE:
        raise ValueError('firmware file exceeds download limit: ' + target.name)
    if hashlib.sha256(data).hexdigest() != pin['sha256']:
        raise ValueError('firmware file SHA-256 mismatch: ' + target.name)
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as f:
        temporary = Path(f.name)
        f.write(data)
    try:
        temporary.replace(target)
    finally:
        temporary.unlink(missing_ok=True)
    return data


def read_verified(path, pin):
    if path.stat().st_size > MAX_FILE:
        raise ValueError('firmware file too large: ' + path.name)
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != pin['sha256']:
        raise ValueError('firmware file SHA-256 mismatch: ' + path.name)
    return data


def collect(cache, offline=False, wifi=True):
    cache = Path(cache)
    cache.mkdir(parents=True, exist_ok=True)
    files = {}
    for group in ('boot', 'wifi') if wifi else ('boot',):
        for name, pin in PINS[group].items():
            path = cache / name
            if path.is_file():
                files[name] = read_verified(path, pin)
            elif offline:
                raise ValueError('offline firmware file missing: ' + name)
            else:
                print('Downloading', name, 'from', pin['repository'], pin['revision'][:12])
                files[name] = download(pin, path)
    return files


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--cache-dir', type=Path, required=True, help='directory for the verified files (reusable offline)')
    p.add_argument('--offline', action='store_true')
    a = p.parse_args()
    try:
        files = collect(a.cache_dir, a.offline)
        print('Verified official firmware files:', len(files))
    except (OSError, ValueError) as error:
        p.exit(1, 'Firmware download failed: ' + str(error) + '\n')


if __name__ == '__main__':
    main()
