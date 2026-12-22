# This Source Code Form is subject to the Mozilla Public License, v. 2.0.
# https://mozilla.org/MPL/2.0/
"""Write a card image to a removable disk and verify it by reading it back (card wizard).

Only external disks and SD cards in a built-in reader are offered, never the disk the running system starts from, and none
larger than MAX_DISK. macOS writes through a short helper run with administrator rights (the system asks for
the password); Windows needs the wizard started as administrator. Linux: save the image and use Raspberry Pi
Imager.
"""
import hashlib
import json
import os
import plistlib
import subprocess
import sys

CHUNK = 4 << 20
HEAD = 1 << 20          # written last, so Windows sees the partition table only once the rest is in place
MAX_DISK = 512 * 10**9  # larger disks are not SD cards or USB sticks for this purpose


class Disk:
    def __init__(self, ident, name, size, path):
        self.ident, self.name, self.size, self.path = ident, name, size, path

    def label(self):
        return '%s  %s  (%.1f GB)' % (self.ident, self.name, self.size / 1e9)


def write_verify(image, target, progress=lambda phase, done, total: None):
    """Copy image into target (an open-able device or file path) head last, then compare a read-back hash."""
    total = os.path.getsize(image)
    if total % 512:
        raise ValueError('image size is not a multiple of 512 bytes')
    digest = hashlib.sha256()
    with open(image, 'rb') as src, open(target, 'r+b', buffering=0) as dst:
        head = src.read(min(HEAD, total))
        digest.update(head)
        done = len(head)
        dst.seek(done)
        while True:
            block = src.read(CHUNK)
            if not block:
                break
            digest.update(block)
            dst.write(block)
            done += len(block)
            progress('write', done, total)
        dst.seek(0)
        dst.write(head)
        os.fsync(dst.fileno())
    check = hashlib.sha256()
    with open(target, 'rb', buffering=0) as dst:
        done = 0
        while done < total:
            block = dst.read(min(CHUNK, total - done))
            if not block:
                break
            check.update(block)
            done += len(block)
            progress('verify', done, total)
    if done != total or check.digest() != digest.digest():
        raise ValueError('verification failed: the card does not read back what was written')


def _run(args):
    return subprocess.run(args, check=True, capture_output=True).stdout


def list_disks():
    if sys.platform == 'darwin':
        return _mac_disks()
    if sys.platform == 'win32':
        return _windows_disks()
    return []


def _mac_disks():
    boot = plistlib.loads(_run(['diskutil', 'info', '-plist', '/'])).get('ParentWholeDisk')
    disks = []
    for ident in plistlib.loads(_run(['diskutil', 'list', '-plist', 'physical'])).get('WholeDisks', []):
        info = plistlib.loads(_run(['diskutil', 'info', '-plist', ident]))
        size = info.get('TotalSize') or info.get('Size') or 0
        # The SD slot of a Mac is an internal disk too; the bus tells a card from the Mac's own drive.
        if info.get('Internal', True) and info.get('BusProtocol') != 'Secure Digital':
            continue
        if ident == boot or not size or size > MAX_DISK:
            continue
        disks.append(Disk(ident, info.get('MediaName') or 'disk', size, '/dev/' + ident))
    return disks


def _windows_disks():
    script = ('Get-Disk | Where-Object { $_.BusType -in "USB","SD","MMC" -and -not $_.IsBoot -and -not $_.IsSystem } | '
              'Select-Object Number,FriendlyName,Size | ConvertTo-Json -Compress')
    out = _run(['powershell', '-NoProfile', '-NonInteractive', '-Command', script]).decode('utf-8', 'replace').strip()
    rows = json.loads(out) if out else []
    rows = [rows] if isinstance(rows, dict) else rows
    return [Disk('Disk %d' % r['Number'], r['FriendlyName'] or 'disk', int(r['Size']), r'\\.\PhysicalDrive%d' % r['Number'])
            for r in rows if 0 < int(r['Size']) <= MAX_DISK]


def helper_command():
    """How to start this program again in helper mode (frozen app or script)."""
    if getattr(sys, 'frozen', False):
        return [sys.executable]
    return [sys.executable, os.path.abspath(sys.argv[0])]


def write_disk(image, disk, status_file, progress):
    """Write and verify; progress(phase, done, total). Raises on failure."""
    if sys.platform == 'darwin':
        # The helper runs as root (system password dialog), reports progress through status_file.
        args = helper_command() + ['--write-helper', image, disk.path, status_file]
        script = ['-e', 'on run argv',
                  '-e', 'set cmd to ""',
                  '-e', 'repeat with a in argv',
                  '-e', 'set cmd to cmd & quoted form of (a as text) & " "',
                  '-e', 'end repeat',
                  '-e', 'do shell script cmd with administrator privileges',
                  '-e', 'end run']
        proc = subprocess.Popen(['osascript'] + script + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        while proc.poll() is None:
            _report(status_file, progress)
            try:
                proc.wait(0.5)
            except subprocess.TimeoutExpired:
                pass
        _report(status_file, progress)
        err = proc.stderr.read().decode('utf-8', 'replace')
        if proc.returncode:
            raise ValueError('writing failed or was cancelled: ' + (err.strip() or 'helper exit %d' % proc.returncode))
        return
    if sys.platform == 'win32':
        number = int(disk.path.rsplit('PhysicalDrive', 1)[1])
        script = status_file + '.diskpart'
        with open(script, 'w') as f:
            f.write('select disk %d\nclean\nrescan\n' % number)  # no volumes stay mounted on the card
        try:
            _run(['diskpart', '/s', script])
        finally:
            os.remove(script)
        write_verify(image, disk.path, progress)
        return
    raise ValueError('writing cards is supported on macOS and Windows; save the image and use Raspberry Pi Imager')


def _report(status_file, progress):
    try:
        with open(status_file) as f:
            lines = f.read().split()
    except OSError:
        return
    if len(lines) >= 3:
        progress(lines[-3], int(lines[-2]), int(lines[-1]))


def helper_main(image, device, status_file):
    """macOS, as root: unmount, write the raw device, verify, eject."""
    if not device.startswith('/dev/disk') or not device[9:].isdigit() or device not in [d.path for d in _mac_disks()]:
        raise SystemExit('refusing device %s: not an external disk or SD card' % device)
    subprocess.run(['diskutil', 'unmountDisk', 'force', device], check=True, capture_output=True)
    last = [0]

    def progress(phase, done, total):
        if done - last[0] >= 32 << 20 or done == total:
            last[0] = 0 if done == total else done
            with open(status_file, 'a') as f:
                f.write('%s %d %d\n' % (phase, done, total))
    write_verify(image, device.replace('/dev/disk', '/dev/rdisk'), progress)
    subprocess.run(['diskutil', 'eject', device], capture_output=True)
