#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Host test for LRUCache.cpp. Run from any working directory.
set -e
H=$(cd "$(dirname "$0")" && pwd)
F=$H/../../firmware
W=$(mktemp -d "${TMPDIR:-/tmp}/amipi603-lru.XXXXXX")
trap 'rm -rf "$W"' EXIT HUP INT TERM
${CXX:-g++} -std=c++17 -O1 -Wall -fsanitize=address,undefined -I"$F/include" "$H/test.cpp" "$F/src/LRUCache.cpp" -o "$W/t"
"$W/t"
