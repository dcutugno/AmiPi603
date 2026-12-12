#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
v3d_test_dir=$(mktemp -d "${TMPDIR:-/tmp}/v3d.XXXXXX")
trap 'rm -rf "$v3d_test_dir"' EXIT HUP INT TERM
compiler=${CC:-cc}
xml="${MESA_SOURCE:-$root/tests/reference/mesa/src}/broadcom/cle/v3d_packet.xml"
check_xml() {
    if [ -r "$xml" ]; then python3 -B "$@" "$xml"; else printf "%s\n" "SKIP optional Mesa XML oracle"; fi
}
for mode in native big; do
    mkdir "$v3d_test_dir/$mode"
    flags=''
    if [ "$mode" = big ]; then flags='-DV3D_TEST_BIG_ENDIAN'; fi
    # Deliberate splitting of a fixed compiler flag, never paths.
    "$compiler" -std=c11 -O2 -Wall -Wextra -Werror -pedantic $flags -DV3D_HOST_TEST \
        -I"$root/firmware/include" -I"$root/firmware/src/raspi" \
        "$here/encode_test.c" "$root/firmware/src/raspi/v3d_encode.c" -o "$v3d_test_dir/$mode/test"
    printf 'MODE %s\n' "$mode"
    (cd "$v3d_test_dir/$mode" && ./test && check_xml "$here/xml_check.py")
    "$compiler" -std=c11 -O2 -Wall -Wextra -Werror -pedantic $flags -DV3D_HOST_TEST \
        -I"$root/firmware/include" -I"$root/firmware/src/raspi" \
        "$here/scene_test.c" "$root/firmware/src/raspi/v3d_encode.c" \
        "$root/firmware/src/raspi/v3d_scene.c" -o "$v3d_test_dir/$mode/scene-test"
    (cd "$v3d_test_dir/$mode" && ./scene-test && check_xml "$here/scene_check.py")
    for test in guest job window clear mip fog primitive combine stencil direct residency submit; do
        backend=""
        if [ "$test" != job ]; then backend="$root/firmware/src/boards/rtg3d_v3d.c"; fi
        "$compiler" -std=c11 -O2 -Wall -Wextra -Werror -pedantic $flags -DV3D_HOST_TEST \
            -fsanitize=address,undefined -fno-sanitize-recover=all \
            -I"$root/firmware/include" -I"$root/firmware/src/raspi" -I"$root/firmware/src/boards" \
            "$here/${test}_test.c" ${backend:+"$backend"} \
            "$root/firmware/src/raspi/v3d_job.c" "$root/firmware/src/raspi/v3d_scene.c" \
            "$root/firmware/src/raspi/v3d_encode.c" -o "$v3d_test_dir/$mode/${test}-test"
        (cd "$v3d_test_dir/$mode" && "./${test}-test")
    done
    (cd "$v3d_test_dir/$mode" && check_xml "$here/guest_check.py" && check_xml "$here/window_check.py")

done
for file in rcl.bin tile.bin rcl-alt.bin tile-alt.bin ptes.bin draw.bin draw-alt.bin bcl.bin record.bin triangle-rcl.bin triangle-tile.bin; do
    cmp "$v3d_test_dir/native/$file" "$v3d_test_dir/big/$file"
done
for file in "$v3d_test_dir/native"/scene-*.bin "$v3d_test_dir/native"/guest-*.bin "$v3d_test_dir/native"/job-*.bin "$v3d_test_dir/native"/window-*.bin "$v3d_test_dir/native"/mip-*.bin "$v3d_test_dir/native"/primitive-*.bin "$v3d_test_dir/native"/factor-*.bin "$v3d_test_dir/native"/mt-*.bin "$v3d_test_dir/native"/stencil-*.bin "$v3d_test_dir/native"/direct-*.bin; do
    cmp "$file" "$v3d_test_dir/big/$(basename "$file")"
done
printf '%s\n' 'PASS native and simulated big-endian output identical'
if [ -r "$xml" ]; then
# Negative control: prove that changing an XML field is detected, without changing the source collection.
python3 - "$xml" "$v3d_test_dir/mutated.xml" <<'PY'
import sys, xml.etree.ElementTree as ET
tree = ET.parse(sys.argv[1])
for enum in tree.getroot().findall('enum'):
    if enum.get('name') == 'Output Image Format':
        for value in enum.findall('value'):
            if value.get('name') == 'rgba8':
                value.set('value', '28')
tree.write(sys.argv[2])
PY
if (cd "$v3d_test_dir/native" && python3 -B "$here/xml_check.py" "$v3d_test_dir/mutated.xml") >"$v3d_test_dir/negative.log" 2>&1; then
    printf '%s\n' 'FAIL XML mutation was not detected' >&2
    exit 1
fi
printf '%s\n' 'PASS XML mutation negative control rejected'
fi
python3 -B "$here/client_test.py"
python3 -B "$here/cache_test.py"
python3 -B "$here/driver_test.py"
python3 -B "$here/driver_residency_test.py"
python3 -B "$here/vector_source_test.py"
"$compiler" -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
    -I"$root/firmware/include" -I"$root/drivers/warp3d" \
    "$here/driver_combine_test.c" -o "$v3d_test_dir/driver-combine-test"
"$v3d_test_dir/driver-combine-test"
"$compiler" -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
    -I"$root/firmware/include" -I"$root/drivers/warp3d" \
    "$here/driver_stencil_test.c" -o "$v3d_test_dir/driver-stencil-test"
"$v3d_test_dir/driver-stencil-test"
python3 -B "$here/upload_test.py"
python3 -B "$here/mip_layout_test.py"
"$compiler" -std=c11 -O2 -Wall -Wextra -Werror -pedantic -pthread -DV3D_HOST_TEST \
    -I"$root/firmware/include" -I"$root/firmware/src/raspi" \
    "$here/mailbox_test.c" -o "$v3d_test_dir/mailbox-test"
"$v3d_test_dir/mailbox-test"

python3 -B "$here/qpu_asm.py"
python3 -B "$here/mesa_qpu_test.py"
python3 -B "$here/shader_semantics.py" "$v3d_test_dir/native"

# Compile the actual core-3 call graph for big-endian AArch64, without NEON/FP or builtin memcpy.
if command -v clang >/dev/null 2>&1; then
    for source in boards/rtg3d_v3d raspi/v3d_job raspi/v3d_scene raspi/v3d_encode; do
        clang --target=aarch64_be-none-elf -ffreestanding -mgeneral-regs-only -fno-builtin \
            -mno-outline-atomics -std=gnu11 -O2 -Wall -Wextra -Werror -DPPC_BOARD=1 -DPPC_V3D=1 \
            -I"$root/firmware/include" -I"$root/firmware/src/raspi" \
            -S "$root/firmware/src/$source.c" -o "$v3d_test_dir/$(basename "$source").s"
    done
    printf '%s\n' 'PASS AArch64 big-endian core-3 call graph compiled with -mgeneral-regs-only -fno-builtin'
    # Clang cannot parse GCC global q19..q26 register variables; skip only those declarations.
    # The actual core-2 worker body is compiled with FP/SIMD available, as in the firmware.
    if [ -r "$root/firmware/include/nodes.h" ] && [ -r "$root/firmware/include/lists.h" ]; then
    clang --target=aarch64_be-none-elf -ffreestanding -fno-builtin -mno-outline-atomics \
        -std=gnu11 -O2 -Wall -Wextra -Werror -DPPC_BOARD=1 -DPPC_V3D=1 -D_REGLOCK_H \
        -I"$root/firmware/include" -I"$root/firmware/src/raspi" \
        -S "$root/firmware/src/raspi/v3d.c" -o "$v3d_test_dir/v3d-worker.s"
    printf '%s\n' 'PASS AArch64 big-endian core-2 worker compile (Clang skips GCC RegLock declarations only)'
    else
        printf '%s\n' 'SKIP core-2 worker firmware compile: inherited list headers withheld pending licence review'
    fi
    for source in boards/rtg3d_v3d raspi/v3d_job raspi/v3d_scene raspi/v3d_encode; do
        clang --target=aarch64_be-none-elf -ffreestanding -mgeneral-regs-only -fno-builtin \
            -mno-outline-atomics -std=gnu11 -O2 -Wall -Wextra -Werror -DPPC_BOARD=1 -DPPC_V3D=0 \
            -I"$root/firmware/include" -I"$root/firmware/src/raspi" \
            -S "$root/firmware/src/$source.c" -o "$v3d_test_dir/$(basename "$source")-off.s"
    done
    clang --target=aarch64_be-none-elf -ffreestanding -fno-builtin -mno-outline-atomics \
        -std=gnu11 -O2 -Wall -Wextra -Werror -DPPC_BOARD=1 -DPPC_V3D=0 \
        -I"$root/firmware/include" -I"$root/firmware/src/raspi" \
        -S "$root/firmware/src/boards/rtg3d.c" -o "$v3d_test_dir/software-off.s"
    printf '%s\n' 'PASS AArch64 big-endian PPC_V3D=0 guards and software backend compile'
else
    printf '%s\n' 'SKIP AArch64 cross-check: build firmware with per-file -mgeneral-regs-only on build host'
fi
