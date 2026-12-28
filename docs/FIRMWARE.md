# Firmware downloads and Wi-Fi initramfs

## Pinned downloads

The AmiPi603 firmware archives contain neither Raspberry Pi boot firmware nor Cypress Wi-Fi firmware. AmiPi603 Card Maker carries the files below, unmodified and with their licence files, as its licences permit; the command-line card builder downloads each file on the user's machine from its official repository at a fixed revision and checks its SHA-256 (`tools/mkcard/firmware-pins.json`). The pinned files are byte-identical to the ones the reference A1200 runs with; the boot files come from two revisions because that is the combination that was tested.

| File | Repository | Revision | Path | SHA-256 |
|---|---|---|---|---|
| `start4.elf` | raspberrypi/firmware | `511dd35ba1fa` | `boot/start4.elf` | `61d198caf99fdf3b82467dc7b5319a6bae1a99fe22c94fdafaa86711490a0c23` |
| `fixup4.dat` | raspberrypi/firmware | `511dd35ba1fa` | `boot/fixup4.dat` | `304b53a7a5a7129531b2674b0fd55240086c5bbd276ff029c63cd68fcf28c0e1` |
| `bcm2711-rpi-4-b.dtb` | raspberrypi/firmware | `9d64ff892438` | `boot/bcm2711-rpi-4-b.dtb` | `4bc9dd6182025add23a750b18ff748e46d4e939434530e8057c6bfa1ce6f1c16` |
| `disable-bt.dtbo` | raspberrypi/firmware | `511dd35ba1fa` | `boot/overlays/disable-bt.dtbo` | `ea69d22dedc607fee75eec57d8a4cc0f0eab93cd75393e61a64c49fbac912d02` |
| `LICENCE.broadcom` | raspberrypi/firmware | `511dd35ba1fa` | `boot/LICENCE.broadcom` | `c7283ff51f863d93a275c66e3b4cb08021a5dd4d8c1e7acc47d872fbe52d3d6b` |
| `COPYING.linux` | raspberrypi/firmware | `511dd35ba1fa` | `boot/COPYING.linux` | `af8067302947c01fd9eee72befa54c7e3ef8a48fecde7fd71277f2290b2bf0f7` |
| `cyfmac43455-sdio.bin` | RPi-Distro/firmware-nonfree | `3db4164cfd89` | `debian/config/brcm80211/cypress/cyfmac43455-sdio-standard.bin` | `d408faa9d0d5b1a2f9912dcea53ab0be48217288e398406d117f0edafe7c3edd` |
| `cyfmac43455-sdio.clm_blob` | RPi-Distro/firmware-nonfree | `3db4164cfd89` | `debian/config/brcm80211/cypress/cyfmac43455-sdio.clm_blob` | `9823842cae9fb9a5dd1e5fb31f595516ec7deee341354bef30bb3026eee29cc1` |
| `brcmfmac43455-sdio.txt` | RPi-Distro/firmware-nonfree | `3db4164cfd89` | `debian/config/brcm80211/brcm/brcmfmac43455-sdio.txt` | `ca709be81a78bdb6932936374f39943acbd7af07fae6151011127599a3ce9e3d` |
| `CYPRESS-COPYRIGHT.txt` | RPi-Distro/firmware-nonfree | `3db4164cfd89` | `debian/copyright` | `8eac53f5b6f873de238ba57c46edffdd62c9a283d5995140f96fdd51d3145dc6` |

`cyfmac43455-sdio.bin` is the `cyfmac43455-sdio-standard.bin` variant saved under its runtime name. Licences: `LICENCE.broadcom` (binary redistribution without modification, for Raspberry Pi devices) and the Cypress licence in `CYPRESS-COPYRIGHT.txt` (object code, unmodified, for use with Cypress chips); both are written next to the files on the FAT partition.

## AP603WF1 layout

All integer fields are unsigned little-endian. Offsets are measured from the start of the complete initramfs.

| Location | Content |
|---|---|
| 0 through 1048575 | Unchanged 1 MiB combined Kickstart/minirom |
| 1048576 | Eight ASCII bytes `AP603WF1` |
| 1048584 | 32-bit file count, exactly 3 |
| 1048588 | 32-bit reserved zero |
| Each next 4096-byte boundary | 32-byte zero-padded ASCII filename, 32-bit data length, 32-bit reserved zero, 32-byte SHA-256 |
| Next 4096-byte boundary after that 72-byte header | Unchanged file bytes |
| After each payload | Zero padding to the next 4096-byte boundary |

File order is `cyfmac43455-sdio.bin`, `cyfmac43455-sdio.clm_blob`, `brcmfmac43455-sdio.txt`. No unknown, duplicate or omitted entries are accepted. Names, count, lengths, reserved fields, padding, hashes, total bounds and trailing data are checked. The complete initramfs must not exceed 8 MiB. Hashes detect corruption; this format does not authenticate the boot source.

Emu68 already reads `/chosen/linux,initrd-start` and `linux,initrd-end`. The release path validates the 32-bit range and copies it into 4096-aligned safe memory before MMU setup. After optional FPGA gzip-prefix handling, it registers the container before network initialization. ROM consumers see exactly the first 1 MiB in Blizzard mode, even when the suffix is rejected. Accepted firmware and CLM pointers refer into the retained allocation; only the chip's packed NVRAM representation uses another buffer. Failed validation exposes no partial files. Firmware missing is checked before GPIO, clock or SDIO initialization. The embedded development path remains available.

## Verified on the reference hardware

- Download of all pinned files from the official repositories, SHA-256 checks, and offline reuse of the downloaded folder.
- Firmware built from this source tree with `tools/build/build-firmware.sh` (no embedded Wi-Fi files), booted with `rom-bppc.bin` = Kickstart + minirom + AP603WF1 container: `[WiFi] initramfs container verified`, chip started, firmware loaded and answering, scan working (`wifi_selftest`: PASS); AmigaOS 4.1 started, the Paula copy started by itself with DMA, wired Ethernet and the remote console worked.
- The same firmware with the plain 1 MiB ROM: `[WiFi] firmware missing`, Wi-Fi off, everything else normal.
- OS4 drivers built from this source tree: machine code identical to the builds used on the reference A1200.
- A complete card image built from an OS4 Classic disc tree (Kickstart layout, boot configuration, drivers and file names checked on the image).

Wi-Fi joined a network with the release firmware on a Raspberry Pi 5 (0.3.1). Not yet verified: the same on a Pi 4, and running the builder on Windows.
