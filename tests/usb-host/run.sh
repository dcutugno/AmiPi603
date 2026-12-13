#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
B=$(mktemp -d "${TMPDIR:-/tmp}/usb-host.XXXXXX")
trap 'rm -rf "$B"' EXIT HUP INT TERM
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-builtin \
    -fsanitize=address,undefined -fno-sanitize-recover=all -DPPC_BOARD=1 -DPPC_USB=1 \
    -I"$ROOT/firmware/include" -I"$ROOT/firmware/src/usb" \
    "$ROOT/tests/usb-host/test.c" "$ROOT/tests/usb-host/model.c" \
    "$ROOT/firmware/src/usb/usb_xhci.c" "$ROOT/firmware/src/usb/usb_storage.c" -o "$B/test"
"$B/test"
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-builtin \
    -fsanitize=address,undefined -fno-sanitize-recover=all -DPPC_BOARD=1 -DPPC_USB=1 \
    -I"$ROOT/firmware/include" -I"$ROOT/firmware/src/usb" \
    "$ROOT/tests/usb-host/pcie.c" "$ROOT/firmware/src/usb/usb_pcie.c" -o "$B/pcie"
"$B/pcie"
for name in dt mailbox boot cooperate hub_enum; do
    extra=""
    if [ "$name" = boot ] || [ "$name" = cooperate ] || [ "$name" = hub_enum ]; then extra="$ROOT/tests/usb-host/model.c"; fi
    ${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-builtin \
        -fsanitize=address,undefined -fno-sanitize-recover=all -DPPC_BOARD=1 -DPPC_USB=1 \
        -I"$ROOT/firmware/include" -I"$ROOT/firmware/src/usb" \
        "$ROOT/tests/usb-host/$name.c" $extra \
        "$ROOT/firmware/src/usb/usb_pcie.c" "$ROOT/firmware/src/usb/usb_xhci.c" \
        "$ROOT/firmware/src/usb/usb_storage.c" "$ROOT/firmware/src/usb/usb_diag.c" \
        "$ROOT/firmware/src/usb/usb_dt.c" "$ROOT/firmware/src/usb/usb_mailbox.c" -o "$B/$name"
    "$B/$name"
done
python3 "$ROOT/tests/usb-host/integration.py" "$B"
python3 "$ROOT/tests/usb-host/client.py"
python3 "$ROOT/tests/usb-host/compile_check.py" "$B"
