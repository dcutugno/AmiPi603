# Building

Run the commands from the repository root. Use the toolbox image on Linux or Docker Desktop. Two inputs are not in this repository and are not downloaded by the build scripts: the AmigaOS 4 SDK (from Hyperion Entertainment), and the Picasso96 card driver headers `boardinfo.h` and `settings.h` (for example from the `platforms/amiga/rtg/rtg_driver_amiga` directory of the PiStorm project). The prebuilt release artifacts were produced with exactly these scripts.

```sh
docker build -t amipi603-toolbox -f docker/Dockerfile .
```

Set `SDK_SOURCE` and `P96_SOURCE` to the corresponding local input directories, then launch the toolbox:

```sh
docker run --rm -it -v "$PWD:/work" -v "$SDK_SOURCE:/sdk:ro" \
  -v "$P96_SOURCE:/p96:ro" \
  -w /work amipi603-toolbox bash
```

This mounts source at `/work`, your SDK at `/sdk` and the Picasso96 headers at `/p96`. The SDK mount must expose `base/Include/include_h` and `newlib-53.87/newlib/include`. In the container:

```sh
cd /work
SDK=/sdk P96=/p96 sh tools/build/build-drivers.sh
sh tools/build/build-minirom.sh
```

The driver builder emits all five product binaries plus `w3dtest` and `chipread` in `build/artifacts`. The network source is `drivers/net/os4_wifi.c`. In development it was built by a separate network script, not by the SD-only script. The minirom builder emits only our minirom, never a combined Kickstart ROM.

## Firmware

The copied upstream CMake project uses GNU AArch64 and PowerPC cross tools. Set the toolchain executables to the installed GCC 15 names if your distribution does not provide unversioned aliases. The toolbox creates the big-endian AArch64 stubs header required by the upstream build. Release builds use `AMIPI603_SKIP_BOOT_FILES=ON`: Pi boot firmware is obtained later by the card builder and is never packaged in our binary archive.

```sh
sh tools/build/build-firmware.sh                     # NTSC Amiga, Paula copy starts by itself
PAULA_CLOCK=3546895 sh tools/build/build-firmware.sh # PAL Amiga
```

The script holds the exact configuration of the reference hardware (PowerPC 603e in system mode, Blizzard PPC board model with 512 MB, software TLB of 8 ways with 4096 data and 512 instruction sets, USB storage, V3D, HDMI audio, Paula copy) and writes `build/artifacts/AmiPi603.img` and `emu68.dtbo`. It refuses to produce an image with embedded Wi-Fi files.

`3579545` is the NTSC Paula clock, matching the reference A1200. Use `3546895` for PAL. Do not select a clock merely from the HDMI monitor refresh rate. `AUTOSTART=OFF sh tools/build/build-firmware.sh` builds the manual variant, enabled later through the console. Record the clock and autostart setting in each artifact's release metadata. The feature flags above include the HDMI sink, listen-only Paula path and V3D backend.

The release firmware reads the Cypress Wi-Fi files from the AP603WF1 container the card builder appends to `rom-bppc.bin`; see [FIRMWARE.md](FIRMWARE.md). `-DWIFI_FIRMWARE_DIR=...` (embedding the files) is meant for private builds only: do not distribute such an image.

Upstream CMake still uses its historical internal target names. The published firmware artifact is renamed AmiPi603. 

## Host verification

A C/C++ compiler, Clang with AArch64 big-endian support, CMake, Python and a POSIX shell are needed for the native suites. Run from the exported tree:

```sh
sh tests/run-host.sh
python3 -m pip install -r tools/mkcard/requirements.txt
python3 -B tests/mkcard/test_mkcard.py
```

Optional reference checks accept `MESA_SOURCE` pointing to the `src` directory of Mesa revision `5719eb72fdfa70add61954c51e066b7d3642c729`. Mesa sources are not bundled. `W3D_INTERFACE_TABLE` can supply an independent local interface table; its absence skips only those comparisons. `PAULA_BUS_BASELINE` can supply an older bus source for object comparison. Optional music fixtures belong under `tests/reference/mods`. Missing references produce explicit SKIP output, not passes. The approved inherited headers are present, so their firmware call-site compilation checks run again.

## Inherited inputs and hardware acceptance

The AROS files, WarpOS header and PiStorm FPGA images are included byte for byte from Emu68 61a61f7. See NOTICE and [PROVENANCE.md](PROVENANCE.md). No Pi boot or Cypress payloads are added to the release artifact directory. Follow [FIRMWARE.md](FIRMWARE.md) for the network-boot container check before declaring the new loader hardware-validated.
