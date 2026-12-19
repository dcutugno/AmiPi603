#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build the AmiPi603 firmware image and overlay with the configuration used on the reference hardware.
# Run from the public root inside the toolbox (docker/Dockerfile). Output: build/artifacts/AmiPi603.img, emu68.dtbo.
#   PAULA_CLOCK=3579545 (NTSC, default) or 3546895 (PAL): Paula clock of the Amiga the image is for
#   AUTOSTART=ON (default) or OFF: start the Paula copy on HDMI automatically once the system is up
#   PPC_USB=ON (default) or OFF: USB mass storage on the Pi 4 USB-A ports for AmigaOS
#   RELEASE=0.2.6: the AmiPi603 release number shown to AmiPi603Update (empty for other builds)
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
OUT=${OUT:-"$ROOT/build/artifacts"}
BUILD=${BUILD:-"$ROOT/build/firmware"}
PAULA_CLOCK=${PAULA_CLOCK:-3579545}
AUTOSTART=${AUTOSTART:-ON}
# PowerPC 603e in system mode on the Blizzard PPC board model, 512 MB of board memory.
# Software TLB: 8 ways, 4096 data sets (128 MiB of 4 KiB pages) and 512 instruction sets (16 MiB).
FLAGS="-DPPC_SO_PROPAGATION=1 -DPPC_SYSTEM_MODE=1 -DPPC_SYSTEM_PVR=0x00070101 -DPPC_TLB_WAYS=8 -DPPC_TLB_SETS_LOG2=12 -DPPC_ITLB_SETS_LOG2=9"
FLAGS="$FLAGS -DPPC_FLAG_OPT=1 -DPPC_STREAM_UNROLL=1"
FLAGS="$FLAGS -DPPC_BRIDGE=1 -DPPC_BOARD=1 -DBPPC_RAM_SIZE=0x20000000u -DPPC_FAST_INDIRECT=1"
# The wired network and the remote console are served by the SD/USB core instead of the housekeeper core.
FLAGS="$FLAGS -DPPC_NET_CORE1=1"
# The Ethernet controller is brought up and served from power-on, with or without "rc" in config.txt.
FLAGS="$FLAGS -DPPC_NET_ALWAYS=1"
# The card's FAT boot partition is unit 1 of amigappc-sd.device, for AmiPi603Update (AmigaOS).
FLAGS="$FLAGS -DPPC_SD_BOOT=1"
# RELEASE=0.2.6: the release number on the monitor port, so AmiPi603Update knows the installed firmware.
if [ -n "${RELEASE:-}" ]; then
  FLAGS="$FLAGS -DAMIPI603_RELEASE=$(echo "$RELEASE" | awk -F. '{ printf "0x%02x%02x%02x", $1, $2, $3 }')"
fi
cmake -S "$ROOT/firmware" -B "$BUILD" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DTARGET=raspi64 -DVARIANT=pistorm \
  -DCMAKE_TOOLCHAIN_FILE="$ROOT/firmware/toolchains/aarch64-linux-gnu.cmake" \
  -DENABLE_DISASM=OFF -DAMIPI603_SKIP_BOOT_FILES=ON -DWIFI_FIRMWARE_DIR= \
  "-DCMAKE_C_FLAGS=$FLAGS" "-DCMAKE_CXX_FLAGS=$FLAGS" \
  -DPPC_USB=${PPC_USB:-ON} -DPPC_USB_READ_ONLY=${PPC_USB_READ_ONLY:-OFF} \
  -DPPC_V3D=ON -DPPC_HDMI_AUDIO=ON -DPPC_PAULA_HDMI=ON \
  -DPPC_PAULA_CLOCK_HZ="$PAULA_CLOCK" -DPPC_PAULA_HDMI_AUTOSTART="$AUTOSTART" \
  -DBUILD_LABEL=AmiPi603
cmake --build "$BUILD"
mkdir -p "$OUT"
gzip -dc "$BUILD/Emu68.img.gz" > "$OUT/AmiPi603.img"
cp "$BUILD/overlays/emu68.dtbo" "$OUT/emu68.dtbo"
# A release image must not carry the Cypress Wi-Fi files; they are added by the card builder on the user's machine.
if aarch64-linux-gnu-nm "$BUILD/Emu68.elf" 2>/dev/null | grep -q 'wifi_fw_\(bin\|clm\|txt\)'; then
  echo "Wi-Fi firmware is embedded: not a release image" >&2; exit 1
fi
echo "AmiPi603 firmware: $OUT/AmiPi603.img (Paula clock $PAULA_CLOCK Hz, autostart $AUTOSTART)"
