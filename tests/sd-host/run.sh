#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Production sdcard.c against an SDHCI model; native AArch64, no hardware or network.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
B=$(mktemp -d "${TMPDIR:-/tmp}/sd-host.XXXXXX")
trap 'rm -rf "$B"' EXIT HUP INT TERM
python3 "$ROOT/tests/sd-host/startup.py" "$B" "${CC:-cc}"
python3 "$ROOT/tests/sd-host/wake.py" "$B" "${CXX:-c++}"
# The boot partition slice for the OS4 updater, once per port model.
for async in 0 1; do
    ${CC:-cc} -std=gnu11 -pthread -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
      -DSD_TEST -DSD_ASYNC="$async" -DPPC_SD_BOOT=1 \
      -I"$ROOT/tests/sd-host/include" -I"$ROOT/firmware/include" \
      "$ROOT/tests/sd-host/test.c" "$ROOT/tests/sd-host/board.c" -o "$B/test"
    printf 'PPC_SD_BOOT=1 SD_ASYNC=%s\n' "$async"
    "$B/test"
done
# Optional extra batch ceilings, e.g. SD_HOST_EXTRA_LIMITS="32 64 256".
for async in 0 1; do
for limit in 8 default ${SD_HOST_EXTRA_LIMITS:-}; do
    if [ "$limit" = default ]; then set --; else set -- "-DSD_MAX_SECTORS=$limit"; fi
    for pre_erase in 0 1; do
        for perf in 0 1; do
            # PERF-off is covered with the production pre-erase default; omit redundant pre-erase=1/PERF=0.
            if [ "$pre_erase" = 1 ] && [ "$perf" = 0 ]; then continue; fi
            for high_speed in 0 1; do
                ${CC:-cc} -std=gnu11 -pthread -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
                  -DSD_TEST -DSD_ASYNC="$async" -DPPC_PERF="$perf" -DSD_PRE_ERASE="$pre_erase" -DSD_HIGH_SPEED="$high_speed" "$@" \
                  -I"$ROOT/tests/sd-host/include" -I"$ROOT/firmware/include" \
                  "$ROOT/tests/sd-host/test.c" "$ROOT/tests/sd-host/board.c" -o "$B/test"
                printf 'SD_ASYNC=%s SD_MAX_SECTORS=%s SD_PRE_ERASE=%s PPC_PERF=%s SD_HIGH_SPEED=%s\n' \
                  "$async" "$limit" "$pre_erase" "$perf" "$high_speed"
                "$B/test"
            done
        done
    done
done
done
