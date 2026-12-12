#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Container: scripts/toolbox.sh sh /work/tests/sd-driver/run.sh
# Native host: sh tests/sd-driver/run.sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
# The development container mounts Drivers/ at /work/drivers
D="$ROOT/drivers"; [ -d "$D" ] || D="$ROOT/drivers"
B=$(mktemp -d "${TMPDIR:-/tmp}/sd-driver.XXXXXX")
trap 'rm -rf "$B"' EXIT HUP INT TERM
for force in 0 1; do
for trace in 0 1; do
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-strict-aliasing \
      -fsanitize=address,undefined -fno-sanitize-recover=all \
      -DSD_FORCE_SYNC=$force -DSD_TRACE_REQUESTS=$trace -I"$ROOT/tests/sd-driver/include" \
      -DDRIVER_C="\"$D/sd/os4_device.c\"" "$ROOT/tests/sd-driver/test.c" -o "$B/test"
    "$B/test" 0
    "$B/test" 1
done
done
# First-sleep diagnostics with both WAIT policies; still native, no SDK build.
for all_wait in 0 1; do
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-strict-aliasing \
      -fsanitize=address,undefined -fno-sanitize-recover=all \
      -DSD_TRACE_WAKE=1 -DSD_WAIT_ALL=$all_wait -I"$ROOT/tests/sd-driver/include" \
      -DDRIVER_C="\"$D/sd/os4_device.c\"" "$ROOT/tests/sd-driver/test.c" -o "$B/test"
    "$B/test" 1
done
# Compile real MMIO (trace off/on) and loopback, without sanitizer instrumentation.
for variant in normal trace trace2 wake forced loopback; do
    case "$variant" in
        normal) flag=-DSD_TRACE_REQUESTS=0 ;;
        trace) flag=-DSD_TRACE_REQUESTS=1 ;;
        trace2) flag=-DSD_TRACE_REQUESTS=2 ;;
        wake) flag=-DSD_TRACE_WAKE=1 ;;
        forced) flag=-DSD_FORCE_SYNC=1 ;;
        loopback) flag=-DSD_LOOPBACK ;;
    esac
    cc -std=gnu11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin \
      "$flag" -D_start=sd_device_start -I"$ROOT/tests/sd-driver/include" \
      -c "$D/sd/os4_device.c" -o "$B/device.o"
    nm -u "$B/device.o" > "$B/undefined"
    if grep -E 'mem(set|cpy|move)|bzero|bcopy' "$B/undefined"; then
        echo "FAIL: $variant object references a memory runtime helper" >&2
        exit 1
    fi
done
echo 'PASS: freestanding MMIO/trace/trace2/wake/forced-sync/loopback objects have no memory runtime helpers'

python3 "$ROOT/tests/sd-driver/decode-wake.py" --self-test

cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$ROOT/tests/sd-driver/include" "$ROOT/tests/sd-driver/chipread-test.c" -o "$B/chipread-test"
"$B/chipread-test"
sh -n "$ROOT/tests/sd-driver/build.sh"
