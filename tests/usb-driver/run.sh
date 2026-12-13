#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
B=$(mktemp -d "${TMPDIR:-/tmp}/usb-driver.XXXXXX")
trap 'rm -rf "$B"' EXIT HUP INT TERM
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-builtin -fno-strict-aliasing \
 -fsanitize=address,undefined -fno-sanitize-recover=all -DPPC_BOARD=1 -DPPC_USB=1 \
 -I"$ROOT/tests/usb-driver/include" -I"$ROOT/tests/sd-driver/include" -I"$ROOT/firmware/include" -I"$ROOT/firmware/src/usb" \
 "$ROOT/tests/usb-driver/test.c" "$ROOT/tests/usb-host/model.c" \
 "$ROOT/firmware/src/usb/usb_xhci.c" "$ROOT/firmware/src/usb/usb_storage.c" \
 "$ROOT/firmware/src/usb/usb_port.c" -o "$B/test"
"$B/test"
python3 "$ROOT/tests/usb-driver/dispatch.py" "$B"
cc -std=gnu11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -D_start=usb_device_start \
 -I"$ROOT/tests/usb-driver/include" -I"$ROOT/tests/sd-driver/include" -I"$ROOT/firmware/src/usb" \
 -c "$ROOT/drivers/usb/os4_device.c" -o "$B/device.o"
nm -u "$B/device.o" > "$B/undefined"
if grep -E 'mem(set|cpy|move)|bzero|bcopy' "$B/undefined"; then
 echo 'FAIL USB native device requires a memory runtime helper'; exit 1
fi
echo 'PASS USB native freestanding object has no memory runtime helpers'
SDK=${OS4SDK:-"$ROOT/sdk"}
if [ -f "$SDK/base/Include/include_h/interfaces/exec.h" ]; then
 clang --target=powerpc-unknown-linux-gnu -mcpu=603e -fsyntax-only -ffreestanding -fno-builtin \
 -D__amigaos4__ -DSD_EXPLICIT_SELF -U__linux__ -Wall -Werror -Wno-ignored-attributes -Wno-deprecated-declarations \
 -isystem "$SDK/base/Include/include_h" -isystem "$SDK/newlib-53.87/newlib/include" \
 -I"$ROOT/firmware/src/usb" "$ROOT/drivers/usb/os4_device.c"
 echo 'PASS real OS4 SDK PPC frontend/API compile (not a linked hardware binary)'
else echo 'SKIP OS4 SDK frontend check: set OS4SDK'; fi
