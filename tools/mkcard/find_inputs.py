# This Source Code Form is subject to the Mozilla Public License, v. 2.0.
# https://mozilla.org/MPL/2.0/
"""Find the user's AmigaOS 4.1 ISO, Kickstart ROM and official updates in one folder (for the card wizard)."""
import hashlib
from pathlib import Path
import os4_updates

KICK_SIZE = 512 * 1024
# Kickstarts the reference A1200 was tested with, by SHA-1 of the whole dump.
TESTED = {'e21545723fe8374e91342617604f1b3d703094f1': 'Tested: Kickstart 3.1 A1200'}


def kickstart_version(path):
    """(version, revision) of a plain 512 KiB Kickstart dump, None for anything else."""
    try:
        if path.stat().st_size != KICK_SIZE:
            return None
        with path.open('rb') as f:
            head = f.read(16)
    except OSError:
        return None
    if head[:4] != b'\x11\x14\x4e\xf9':      # byte-swapped or Cloanto-encrypted dumps are not plain ROMs
        return None
    version = int.from_bytes(head[12:14], 'big'), int.from_bytes(head[14:16], 'big')
    return version if version[0] >= 40 else None    # AmigaOS 4.1 Classic needs Kickstart 3.1 or later


def kickstart_label(path, version):
    """Shown next to the file name; tested A1200 dumps are named so, other 3.x ROMs carry a warning."""
    digest = hashlib.sha1(path.read_bytes()).hexdigest()
    return TESTED.get(digest) or 'Untested: Kickstart %d.%d' % version


def update_number(path):
    digest = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            digest.update(block)
    return os4_updates.ARCHIVES.get(digest.hexdigest())


def scan(folder):
    """{'iso': [paths], 'kickstart': [(path, version)], 'updates': {number: path}, 'unknown_lha': [paths]}.
    Only the folder itself and one level of subfolders are searched."""
    folder = Path(folder)
    found = {'iso': [], 'kickstart': [], 'updates': {}, 'unknown_lha': []}
    files = [p for p in folder.iterdir() if p.is_file()]
    for sub in (p for p in folder.iterdir() if p.is_dir() and not p.name.startswith('.')):
        try:
            files += [p for p in sub.iterdir() if p.is_file()]
        except OSError:
            pass
    for path in sorted(files):
        suffix = path.suffix.lower()
        if suffix == '.iso':
            found['iso'].append(path)
        elif suffix == '.lha':
            number = update_number(path)
            if number and number not in found['updates']:
                found['updates'][number] = path
            elif not number:
                found['unknown_lha'].append(path)
        else:
            version = kickstart_version(path)
            if version:
                found['kickstart'].append((path, version, kickstart_label(path, version)))
    found['kickstart'].sort(key=lambda k: k[2] not in TESTED.values())    # tested A1200 ROMs first
    return found

