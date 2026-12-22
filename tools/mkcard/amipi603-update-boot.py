#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Update the firmware on an existing AmiPi603 card's boot partition, without reinstalling AmigaOS.

The card's FAT boot partition is mounted by your computer (macOS, Windows, Linux) when you insert the card.
Replaces AmiPi603.img (and AmiPi603-pi5.img on a card that has it) and overlays/emu68.dtbo, and rebuilds rom-bppc.bin with the new minirom while keeping
the Kickstart and Wi-Fi files already in it. config.txt (and any Wi-Fi settings in it) is left untouched.
The previous files are kept as *.prev. AmigaOS drivers are updated separately, from AmigaOS (Update-AmiPi603).
"""
import argparse
from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import wifi_container  # noqa: E402

KICK_SIZE = 512 * 1024


def new_rom(old, minirom):
    """Same Kickstart and Wi-Fi payload, new minirom."""
    if len(old) < wifi_container.ROM_SIZE:
        raise ValueError('rom-bppc.bin is too short to be an AmiPi603 ROM')
    if not 2 <= len(minirom) < KICK_SIZE or minirom[:2] != b'\x11\x11':
        raise ValueError('minirom.bin is not an AmiPi603 minirom')
    wifi = wifi_container.parse(old)
    rom = old[:KICK_SIZE] + minirom + b'\xff' * (KICK_SIZE - len(minirom))
    image = wifi_container.append(rom, wifi)
    wifi_container.parse(image)
    return image


def update(boot, artifacts):
    boot, artifacts = Path(boot), Path(artifacts)
    for name in ('config.txt', 'AmiPi603.img', 'rom-bppc.bin', 'overlays/emu68.dtbo'):
        if not (boot / name).is_file():
            raise ValueError(f'{boot} does not look like an AmiPi603 boot partition: {name} missing')
    for name in ('AmiPi603.img', 'emu68.dtbo', 'minirom.bin'):
        if not (artifacts / name).is_file():
            raise ValueError(f'{name} missing in {artifacts}')
    rom = new_rom((boot / 'rom-bppc.bin').read_bytes(), (artifacts / 'minirom.bin').read_bytes())
    changes = (('AmiPi603.img', (artifacts / 'AmiPi603.img').read_bytes()),
               ('overlays/emu68.dtbo', (artifacts / 'emu68.dtbo').read_bytes()),
               ('rom-bppc.bin', rom))
    if (boot / 'AmiPi603-pi5.img').is_file() and (artifacts / 'AmiPi603-pi5.img').is_file():
        # one card for the Pi 4 and the Pi 5 (0.3.0 on): its Pi 5 kernel too
        changes += (('AmiPi603-pi5.img', (artifacts / 'AmiPi603-pi5.img').read_bytes()),)
    for name, data in changes:  # all inputs checked above: only now touch the card
        target = boot / name
        shutil.copyfile(target, target.with_name(target.name + '.prev'))
        target.write_bytes(data)
    return [name for name, _ in changes]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--boot', type=Path, required=True,
                        help='the mounted boot partition of the card, named AMIPI603 (on Windows a drive letter such as E:\\)')
    parser.add_argument('--artifacts', type=Path, required=True, help='the unpacked release artifacts folder')
    args = parser.parse_args(argv)
    for name in update(args.boot, args.artifacts):
        print('updated', name)
    print('Done. Eject the card safely, then update the AmigaOS drivers with Update-AmiPi603 (see docs/INSTALL.md).')


if __name__ == '__main__':
    main()
