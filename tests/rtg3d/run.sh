#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
build=$(mktemp -d "${TMPDIR:-/tmp}/rtg3d.XXXXXX")
trap 'rm -rf "$build"' EXIT HUP INT TERM
compiler=${CC:-cc}
flags='-std=c11 -O2 -Wall -Wextra -Werror -pedantic'
if [ "${1:-}" = --bench ]; then
    flags="$flags -O3"
    printf '%s\n' 'BUILD host benchmark: -O3, no sanitizers'
else
    printf 'int main(void) { return 0; }\n' > "$build/probe.c"
    if "$compiler" -fsanitize=address,undefined "$build/probe.c" -o "$build/probe" 2>/dev/null &&
       "$build/probe"; then
        flags="$flags -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all"
        printf '%s\n' 'BUILD host tests: AddressSanitizer + UndefinedBehaviorSanitizer'
    else
        printf '%s\n' 'BUILD host tests: sanitizers unavailable'
    fi
fi
# Deliberate word splitting for compiler flags, never for paths.
# shellcheck disable=SC2086
"$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
    "$here/test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/test"
cd "$build"
./test "$@"
if [ "${1:-}" != --bench ]; then
    python3 "$root/tests/rtg3d/verify_frame.py" frame-A.rgba frame-B.rgba
    # The encoder of the Warp3D driver (drivers/warp3d/enc.c) into the same rasterizer: its
    # acceptance frames must be the frames of test.c, byte for byte.
    # shellcheck disable=SC2086
    "$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
        "$here/enc-test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/enc-test"
    ./enc-test
    "$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
        "$here/residency-test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/residency-test"
    ./residency-test
    cmp frame-A.rgba enc-A.rgba
    cmp frame-B.rgba enc-B.rgba
    printf '%s\n' 'PASS driver frames: identical to the frames of test.c'
    "$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
        "$here/fixed-test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/fixed-test"
    ./fixed-test
    "$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
        "$here/mip-test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/mip-test"
    ./mip-test
    "$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
        "$here/fog-test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/fog-test"
    ./fog-test
    python3 "$here/array-test.py"
    "$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
        "$here/primitive-test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/primitive-test"
    ./primitive-test
    "$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
        "$here/combine-test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/combine-test"
    ./combine-test
    "$compiler" $flags -DRTG3D_HOST -I"$root/firmware/include" -I"$root/firmware/src/boards" \
        "$here/stencil-test.c" "$root/firmware/src/boards/rtg3d.c" -lm -o "$build/stencil-test"
    ./stencil-test

fi
