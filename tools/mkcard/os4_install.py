# SPDX-License-Identifier: MPL-2.0
"""Construct an installed Classic/A1200 system from the user's FE CD contents.

This is an independent implementation of the persistent installer operations.
No supplied installer code is executed; all copied payloads come from the disc.
"""
from pathlib import Path
import re
import shutil
import struct

from os4_updates import locate, copy_file, merge, aliases

VOLUME_NAME = 'System'  # The CD invokes interactive Format and does not prescribe a label.


def startup_preferences(data):
    """Remove the CD post-install launcher from the supplied WBStartup records."""
    if data[:8] != bytes.fromhex('000c6fbd00000001'):
        raise ValueError('unsupported WBStartup preference format')
    result = bytearray(data[:8])
    pos = 8
    while pos < len(data):
        if pos + 8 > len(data):
            raise ValueError('truncated WBStartup preference record')
        length = struct.unpack_from('>I', data, pos + 4)[0]
        end = pos + 8 + length
        if length < 1 or end > len(data):
            raise ValueError('invalid WBStartup preference record length')
        name = data[pos + 8:end].decode('latin1')
        if name.casefold() != 'sys:storage/post-install':
            result.extend(data[pos:end])
        pos = end
    return bytes(result)


def without_extras_installer(xml):
    """Drop the dock entry for the Extras Installer: InstallExtras is not installed, AmiDock would ask at every boot."""
    entry = re.compile(rb'\s*<dict>\s*<key>Name</key>\s*<string>[^<]*</string>\s*<key>FileName</key>\s*'
                       rb'<string>SYS:Utilities/InstallExtras/[^<]*</string>.*?</dict>', re.S)
    result, count = entry.subn(b'', xml)
    if count > 1:
        raise ValueError('more than one Extras Installer entry in the dock preferences')
    return result


def prepare(disc, destination):
    """Create a fresh installed root, before official updates and project files."""
    destination = Path(destination)
    if destination.exists():
        raise ValueError('installed system destination already exists')
    source = locate(disc, 'System')
    shutil.copytree(source, destination)
    files = locate(disc, 'Installation-Files')
    for origin, target in (
        ('Startup-Sequence', 'S/Startup-Sequence'), ('User-Startup', 'S/User-Startup'),
        ('Disk.info', 'Disk.info'), ('AmiDock.amiga.com.xml', 'Prefs/Env-Archive/Sys/AmiDock.amiga.com.xml'),
        ('wbpattern.prefs', 'Prefs/Env-Archive/Sys/wbpattern.prefs'),
        ('Workbench.prefs', 'Prefs/Env-Archive/Sys/Workbench.prefs'),
    ):
        copy_file(locate(files, origin), locate(destination, target, required=False))
    dock = locate(destination, 'Prefs/Env-Archive/Sys/AmiDock.amiga.com.xml')
    dock.write_bytes(without_extras_installer(dock.read_bytes()))
    wb = startup_preferences(locate(files, 'wbstartup.prefs').read_bytes())
    locate(destination, 'Prefs/Env-Archive/Sys/wbstartup.prefs', required=False).write_bytes(wb)
    # The CD removes active monitors; the original Storage/Monitors set remains.
    monitors = locate(destination, 'Devs/Monitors')
    for item in monitors.iterdir():
        if not item.is_file():
            raise ValueError('unexpected monitor subdirectory')
        item.unlink()
    layout = locate(destination, 'Kickstart/KickLayout-A1200')
    lines = []
    # A1200 defaults: IDEFIX off, CyberStorm SCSI off, BootVGA on, working DF0.
    choices = {'ATAPIismajik': False, 'cybppc': False, 'BootVGA': True, 'ATechA1200Fix': False}
    for line in layout.read_bytes().splitlines(keepends=True):
        for name, enabled in choices.items():
            if name.encode() in line:
                line = line[1:] if line.startswith(b';') else line
                if not enabled:
                    line = b';' + line
        lines.append(line)
    layout.write_bytes(b''.join(lines))
    # Post-install library aliases: real copies are portable in the image writer.
    aliases(destination, 'libbz2.so.1.0.4', ('libbz2.so',))
    aliases(destination, 'libpng12.so', ('libpng.so',))
    aliases(destination, 'libz.so.1.2.3', ('libz.so', 'libz.so.1', 'libz.so.1.2'))
    # Fonts and their drawer icon already match the CD's final recopy operation.
    # Language/input choices have no running ENV: offline; retain disc defaults.
    # InstallExtras and the transient CDPostInstall wizard are intentionally absent.
    return destination
