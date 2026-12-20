#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
for suite in rtg3d v3d hdmi-audio paula-hdmi sd-driver sd-host wifi lru; do
    printf '\nSUITE %s\n' "$suite"
    sh "$ROOT/tests/$suite/run.sh"
done
sh "$ROOT/tests/rtg/draw.sh"
sh "$ROOT/tests/rtg/softcomp-test.sh"
B=$(mktemp -d "${TMPDIR:-/tmp}/amipi603-fprf.XXXXXX")
trap 'rm -rf "$B"' EXIT HUP INT TERM
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -I"$ROOT/firmware/include" "$ROOT/tests/t28fprf/classify_test.cpp" -o "$B/classify"
"$B/classify"
python3 -B "$ROOT/tests/t28fprf/emit_test.py" "$ROOT/firmware"
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -I"$ROOT/firmware/include" "$ROOT/tests/t26flags/liveness.cpp" -o "$B/liveness"
"$B/liveness"
python3 -B "$ROOT/tests/t26flags/emitter_check.py"
python3 -B "$ROOT/tests/minirom/check.py"
python3 -B "$ROOT/tests/wifi-firmware/test_container.py"
python3 -B "$ROOT/tests/mkcard/test_firmware_fetch.py"
