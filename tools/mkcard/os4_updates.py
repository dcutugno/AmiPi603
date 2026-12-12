# SPDX-License-Identifier: MPL-2.0
"""Offline Classic/Blizzard update operations, implemented independently.

Only the three reviewed archive revisions are accepted. Installer scripts are
never imported or executed. Call on the temporary ISO tree, before AmiPi603 files.
"""
import hashlib
from pathlib import Path
import re
import shutil
import tempfile

import lha

# Archive identities, not redistributed payloads. Numbers are update numbers.
ARCHIVES = {
    '30674350d8cd4bff2d1d205369cc20345eb4d3450cb90231326c27159ec93396': 1,
    '7d9ebb5e9c6e5ae6f28b260c3ad03a4128d927bd9fec15f4ae6e751d55484365': 2,
    '12c4cdba16e2c3caf692f84d690d83765e8a27f2af022038b9a5892c6d1ce818': 3,
}
MUI = {1: ('MUI2016R1', (21, 1)), 2: ('MUI2020R3', (21, 200)), 3: ('MUI5', (21, 210))}
MINIMUM = {2: (53, 15), 3: (53, 18)}
LAYOUTS = ('KickLayout-A1200', 'KickLayout-A3000', 'KickLayout-A4000', 'KickLayout-A4000T')
Z_ALIASES = ('libz.so', 'libz.so.1', 'libz.so.1.2')


def locate(base, relative, required=True):
    """Use Amiga case-insensitive lookup, including on case-sensitive hosts."""
    path = Path(base)
    for component in relative.split('/'):
        if component in ('', '.', '..'):
            raise ValueError('invalid update destination')
        matches = [p for p in path.iterdir() if p.name.casefold() == component.casefold()] if path.is_dir() else []
        if len(matches) > 1:
            raise ValueError('ambiguous update path: ' + relative)
        path = matches[0] if matches else path / component
        if path.is_symlink():
            raise ValueError('symbolic link in update tree: ' + relative)
    if required and not path.exists():
        raise ValueError('required update file missing: ' + relative)
    return path


def version(path, library):
    if not path.is_file():
        raise ValueError('cannot determine installed ' + library + ' version: file missing')
    pattern = rb'\$VER:\s*' + re.escape(library.encode('ascii')) + rb'\s+(\d+)\.(\d+)\b'
    values = {tuple(map(int, match)) for match in re.findall(pattern, path.read_bytes(), re.IGNORECASE)}
    if len(values) != 1:
        raise ValueError('cannot determine installed ' + library + ' version unambiguously')
    return values.pop()


def copy_file(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)


def merge(source, destination):
    """Copy package contents into an existing SYS: or Kickstart directory."""
    if not source.is_dir():
        raise ValueError('required update package missing: ' + source.name)
    destination.mkdir(parents=True, exist_ok=True)
    for item in sorted(source.iterdir()):
        target = locate(destination, item.name, required=False)
        if item.is_symlink():
            raise ValueError('update package contains a symbolic link')
        if item.is_dir():
            merge(item, target)
        else:
            copy_file(item, target)


def remove(system, relative):
    path = locate(system, relative, required=False)
    if path.exists():
        if not path.is_file():
            raise ValueError('expected a regular file for update deletion: ' + relative)
        path.unlink()


def aliases(system, target, names):
    source = locate(system, 'SObjs/' + target)
    # Real byte-identical copies are portable and supported by the image writer.
    for name in names:
        copy_file(source, locate(system, 'SObjs/' + name, required=False))


def apply_tree(system, package, update):
    """Apply one verified package to an expendable system tree; no native tools."""
    current = version(locate(system, 'Libs/version.library'), 'version.library')
    minimum = MINIMUM.get(update)
    if minimum and current < minimum:
        raise ValueError(f'Update {update} requires version.library {minimum[0]}.{minimum[1]} or newer; '
                         f'found {current[0]}.{current[1]}. Supply earlier updates first.')
    # None of the reviewed installers imposes an upper version bound.
    mui_package, mui_minimum = MUI[update]
    mui_path = locate(system, 'MUI/Libs/muimaster.library', required=False)
    install_mui = not mui_path.exists() or version(mui_path, 'muimaster.library') < mui_minimum
    if update in (1, 2):
        merge(locate(package, 'Preinstall'), system)
    kickstart = locate(system, 'Kickstart')
    if update == 2:
        startup = locate(system, 'S/Startup-Sequence')
        copy_file(startup, startup.with_name(startup.name + '-preUpd2'))
        for name in ('KickLayout', *LAYOUTS):
            layout = locate(kickstart, name, required=False)
            if layout.exists():
                # The official installer writes these backups as Kicklayout-...-preUpd2 (lower-case l).
                copy_file(layout, layout.with_name('Kicklayout' + layout.name[len('KickLayout'):] + '-preUpd2'))
    content = locate(package, 'Content')
    for name, destination in (('Workbench', system), ('Kickstart', kickstart),
                              ('WorkbenchClassic', system), ('KickstartClassic', kickstart)):
        merge(locate(content, name), destination)
    if install_mui:
        merge(locate(content, mui_package), system)
    if update in (1, 2):
        aliases(system, 'libz.so.1.2.3', Z_ALIASES)
        aliases(system, 'libpng12.so', ('libpng.so',))
        if update == 1:
            aliases(system, 'libbz2.so.1.0.4', ('libbz2.so', 'libbz2.so.1.0'))
            aliases(system, 'libfontconfig.so.2.12.1', ('libfontconfig.so',))
            aliases(system, 'libharfbuzz.so.0.9.28', ('libharfbuzz.so',))
        for old, new in (('Utilities/Installation_Utility', 'Utilities/Installation Utility'),
                         ('System/Media_Toolbox', 'System/Media Toolbox'),
                         ('System/Media_Toolbox.info', 'System/Media Toolbox.info')):
            source = locate(system, old, required=False)
            if source.exists():
                target = locate(system, new, required=False)
                copy_file(source, target)
                source.unlink()
        remove(system, 'Utilities/CatComp')
    if update == 1:
        for name in LAYOUTS:
            layout = locate(kickstart, name, required=False)
            if layout.exists():
                data = layout.read_bytes()
                if not any(b'MODULE' in line.lstrip() and b'mounter.library' in line for line in data.splitlines()):
                    # Preserve the installer-produced layout, including its short marker.
                    layout.write_bytes(data + b';\n; Update 1\nMODULE Kickstart/mounter.library\n')
    elif update == 3:
        locate(system, 'SObjs/libz.so.1.2.13')  # Fail instead of silently omitting post-install work.
        for name in (*Z_ALIASES, 'libz.so.1.2.3', 'libz.so.1.2.11'):
            remove(system, 'SObjs/' + name)
        aliases(system, 'libz.so.1.2.13', Z_ALIASES)
        guides = [p for p in package.iterdir() if p.name.casefold().startswith('changelog.guide')]
        if not guides:
            raise ValueError('Update 3 change log missing')
        for source in guides:
            copy_file(source, locate(system, source.name, required=False))
    return {'update': update, 'mui_installed': install_mui,
            'version': list(version(locate(system, 'Libs/version.library'), 'version.library'))}


def identify(archive):
    digest = hashlib.sha256()
    with Path(archive).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    result = ARCHIVES.get(digest.hexdigest())
    if result is None:
        raise ValueError('unreviewed OS4 update archive (SHA-256 not recognized); '
                         'only the documented Update 1, Update 2 53.14 and Update 3 53.34 revisions are supported')
    return result


def apply_updates(system, archives):
    """Apply to an installed root in order; discard the temporary tree on error."""
    system = Path(system)
    # Reject all unknown archive revisions before making any system changes.
    plan = [(Path(archive), identify(archive)) for archive in archives]
    reports = []
    for archive, update in plan:
        print(f'Applying AmigaOS Final Edition Update {update} for Classic/Blizzard...')
        with tempfile.TemporaryDirectory(prefix='os4-update-', dir=system.parent) as temp:
            lha.extract(archive, temp)
            root = locate(Path(temp), f'AmigaOS 4.1 Final Edition Update {update}')
            reports.append(apply_tree(system, root, update))
        print(f'Update {update} applied; MUI ' + ('installed.' if reports[-1]['mui_installed'] else 'retained.'))
    return reports
