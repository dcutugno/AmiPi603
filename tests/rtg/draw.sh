#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Exercise production RTG drawing functions with a host reference.
set -e
H=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/amipi603-rtg.XXXXXX")
trap 'rm -rf "$W"' EXIT HUP INT TERM
sed -n '/^static uint32_t draw\[7\]/,/^uint32_t RTGPort/p' "$H/../../firmware/src/boards/rtg.c" | sed '$d' > "$W/drawing.inc"
${CC:-cc} -O1 -Wall -fsanitize=address,undefined -I"$W" "$H/draw-test.c" -o "$W/t"
"$W/t"
