#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Same GCC/SDK/linker recipe as tests/sd/build.sh; native cross-toolchain, no Docker.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
D="$ROOT/drivers"; [ -d "$D" ] || D="$ROOT/drivers"
SDK=${OS4SDK:-"$ROOT/sdk"}
OUT=${SD_OUT:-"$ROOT/build/sd/out"}
CC=${PPC_CC:-powerpc-linux-gnu-gcc-15}
LD=${PPC_LD:-powerpc-linux-gnu-ld}
command -v "$CC" >/dev/null 2>&1 || { echo "Missing PPC compiler: $CC (set PPC_CC). No binary built." >&2; exit 1; }
command -v "$LD" >/dev/null 2>&1 || { echo "Missing PPC linker: $LD (set PPC_LD). No binary built." >&2; exit 1; }
test -r "$SDK/base/Include/include_h/interfaces/exec.h"
mkdir -p "$OUT"
compile() {
    "$CC" -std=gnu11 -O2 -Wall -mcpu=603e -msdata=none -ffreestanding -fno-builtin -fno-pic -fno-pie \
        -fno-tree-loop-distribute-patterns -fno-stack-protector -fno-asynchronous-unwind-tables \
        -D__amigaos4__ -DSD_EXPLICIT_SELF -U__linux__ \
        -isystem "$SDK/base/Include/include_h" -isystem "$SDK/newlib-53.87/newlib/include" "$@"
}
G=$("$CC" -print-libgcc-file-name)
compile -c "$D/sd/os4_device.c" -o "$OUT/dev.o"
"$LD" -m elf32ppc -static --emit-relocs -T "$ROOT/tools/build/os4.ld" "$OUT/dev.o" "$G" -o "$OUT/amigappc-sd.device"
compile -c "$ROOT/tests/sd-driver/chipread.c" -o "$OUT/chipread.o"
"$LD" -m elf32ppc -static --emit-relocs -T "$ROOT/tools/build/os4.ld" "$OUT/chipread.o" "$G" -o "$OUT/chipread"
printf 'Linked: %s\n' "$OUT/amigappc-sd.device" "$OUT/chipread"
