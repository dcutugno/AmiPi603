#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Same stock PPC GCC/SDK/static-ELF recipe as tests/sd/build.sh. No Docker calls.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
D="$ROOT/drivers"; [ -d "$D" ] || D="$ROOT/drivers"   # the toolbox mounts Drivers/ as drivers/
SDK=${OS4SDK:-"$ROOT/sdk"}
OUT=${USB_OUT:-"$ROOT/build/usb/out"}
CC=${PPC_CC:-powerpc-linux-gnu-gcc-15}
LD=${PPC_LD:-powerpc-linux-gnu-ld}
command -v "$CC" >/dev/null 2>&1 || { echo "Missing PPC compiler: $CC (set PPC_CC). No binary built." >&2; exit 1; }
command -v "$LD" >/dev/null 2>&1 || { echo "Missing PPC linker: $LD (set PPC_LD). No binary built." >&2; exit 1; }
mkdir -p "$OUT"
"$CC" -std=gnu11 -O2 -Wall -mcpu=603e -msdata=none -ffreestanding -fno-builtin -fno-pic -fno-pie \
 -fno-tree-loop-distribute-patterns -fno-stack-protector -fno-asynchronous-unwind-tables \
 -DUSB_AUTOMOUNT=${USB_AUTOMOUNT:-1} -D__amigaos4__ -DSD_EXPLICIT_SELF -U__linux__ \
 -isystem "$SDK/base/Include/include_h" -isystem "$SDK/newlib-53.87/newlib/include" \
 -I"$ROOT/firmware/src/usb" -c "$D/USB/os4_device.c" -o "$OUT/usb.o"
G=$("$CC" -print-libgcc-file-name)
"$LD" -m elf32ppc -static --emit-relocs -T "$ROOT/tools/build/os4.ld" "$OUT/usb.o" "$G" -o "$OUT/amigappc-usb.device"
printf 'Linked: %s\n' "$OUT/amigappc-usb.device"
