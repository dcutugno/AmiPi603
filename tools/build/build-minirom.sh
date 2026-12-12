#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
OUT=${OUT:-"$ROOT/build/artifacts"}
mkdir -p "$OUT"
m68k-linux-gnu-as -m68040 -o "$OUT/minirom.o" "$ROOT/firmware/minirom/minirom.S"
m68k-linux-gnu-ld -Ttext=0xf00000 -e rom -o "$OUT/minirom.elf" "$OUT/minirom.o"
m68k-linux-gnu-objcopy -O binary -j .text "$OUT/minirom.elf" "$OUT/minirom.bin"
