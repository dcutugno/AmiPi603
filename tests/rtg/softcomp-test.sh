#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Host test of SoftComposite (drivers/rtg/softcomp.c) with sanitizers.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
B=$(mktemp -d "${TMPDIR:-/tmp}/softcomp.XXXXXX")
trap 'rm -rf "$B"' EXIT HUP INT TERM
${CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined \
  "$ROOT/tests/rtg/softcomp-test.c" -o "$B/t"
"$B/t"
