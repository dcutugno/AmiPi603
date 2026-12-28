#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build the archive of the GL host: Mesa's V3D driver, the server that takes the OpenGL calls of the PPC
# (drivers/gl/server.c) and the libraries they load, as the Pi 5 kernel unpacks it at the start of a GL program.
# Run from the public root on a machine with Docker (arm64, or Docker's arm64 emulation).
# Output: build/artifacts/AmiPi603-gl.tgz, and AmiPi603-gl-LICENSES.txt with the versions and licences of its parts.
# Mesa is built from its release tarball as it is, in Debian 13; the other libraries are Debian's own files.
# The Docker volume amipi603-gl keeps the Mesa build between runs.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
OUT=${OUT:-"$ROOT/build/artifacts"}
MESA=${MESA:-26.3.3}
MESA_SHA256=${MESA_SHA256:-36d5dd6f96244ceb3ab27e93cd20da63c8c57800151d032955d4d7adc81df025}
mkdir -p "$OUT"
docker build --platform linux/arm64 -t amipi603-gl - <<'EOF'
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential meson ninja-build pkg-config python3 python3-mako python3-yaml python3-packaging \
    bison flex libdrm-dev libexpat1-dev zlib1g-dev curl xz-utils ca-certificates \
 && rm -rf /var/lib/apt/lists/*
EOF
docker run --rm --platform linux/arm64 -v amipi603-gl:/b -v "$ROOT/drivers/gl:/gl:ro" -v "$ROOT/tools/build:/t:ro" \
  -v "$OUT:/o" -e MESA="$MESA" -e SHA="$MESA_SHA256" amipi603-gl sh -c '
  set -e; cd /b; T=mesa-$MESA.tar.xz
  [ -f $T ] || curl -fsS -o $T https://archive.mesa3d.org/$T
  echo "$SHA  $T" | sha256sum -c - >/dev/null
  [ -d mesa ] || { mkdir mesa && tar -xJf $T -C mesa --strip-components=1; }
  # The prefix is where the libraries look for each other at run time: the archive keeps the same paths.
  [ -f out/build.ninja ] || meson setup out mesa --prefix=/b/inst --libdir=lib -Dbuildtype=release -Db_ndebug=true \
    -Dgallium-drivers=v3d -Dvulkan-drivers= -Dplatforms= -Dglx=disabled -Degl=enabled -Dgbm=enabled \
    -Dgles1=disabled -Dgles2=enabled -Dopengl=true -Dllvm=disabled \
    -Dshader-cache=disabled -Dzstd=disabled -Dxmlconfig=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
    -Dglvnd=disabled -Dvideo-codecs= -Dgallium-va=disabled >/dev/null
  ninja -C out install >/dev/null
  mkdir -p g; python3 /gl/gen.py /gl/calls.def g
  gcc -O2 -Wall -Werror -Wno-unused-parameter -o g/server /gl/server.c -Ig -I/gl -Iinst/include -Linst/lib \
    -Wl,-rpath-link,inst/lib -lEGL -lgbm
  # What the parts are and under which terms: Mesa from its tarball, the rest as Debian describes its packages
  P="libc6 libdrm2 libexpat1 zlib1g libgcc-s1 libstdc++6"
  {
    echo "AmiPi603-gl.tgz: the programs and libraries of the GL host"
    echo
    echo "init: the server of AmiPi603 (drivers/gl/server.c), MPL-2.0"
    echo "libEGL, libgbm, libgallium, dri_gbm: Mesa $MESA, built unchanged from https://archive.mesa3d.org/$T"
    echo "  (SHA-256 $SHA); its licences follow below"
    echo "The other libraries are files of Debian 13 (arm64), unchanged, from these packages; their sources are"
    echo "the Debian source packages of the same versions (https://snapshot.debian.org/):"
    dpkg-query -W -f "  \${Package} \${Version} (source: \${source:Package} \${source:Version})\n" $P
    printf "\n======== Mesa $MESA: docs/license.rst\n\n"; cat mesa/docs/license.rst
    for p in $P; do printf "\n======== Debian package $p: copyright\n\n"; cat /usr/share/doc/$p/copyright; done
  } > g/LICENSES.txt
  L=/lib/aarch64-linux-gnu; I=/b/inst/lib; S=sys/dev/char/226:128/device; : > g/empty
  printf "DRIVER=v3d\nOF_NAME=v3d\nOF_FULLNAME=/axi/v3d@2000000\nOF_COMPATIBLE_0=brcm,2712-v3d\nOF_COMPATIBLE_N=1\nMODALIAS=of:Nv3dT(null)Cbrcm,2712-v3d\n" > g/uevent
  set -- init=g/server LICENSES.txt=g/LICENSES.txt lib/ld-linux-aarch64.so.1=/lib/ld-linux-aarch64.so.1
  for n in libc.so.6 libm.so.6 libdrm.so.2 libz.so.1 libexpat.so.1 libstdc++.so.6 libgcc_s.so.1; do set -- "$@" lib/aarch64-linux-gnu/$n=$L/$n; done
  for n in libEGL.so.1 libgbm.so.1 libgallium-$MESA.so; do set -- "$@" lib/aarch64-linux-gnu/$n=$I/$n; done
  python3 -I /t/gl-archive.py g/gl.tar "$@" b/inst/lib/gbm/dri_gbm.so=$I/gbm/dri_gbm.so dev/dri/renderD128@226:128 \
    dev/amipi603-gl@240:0 $S/uevent=g/uevent "$S/subsystem->../../../../bus/platform" $S/drm/renderD128/dev=g/empty
  gzip -9 -n -c g/gl.tar > /o/AmiPi603-gl.tgz; cp g/LICENSES.txt /o/AmiPi603-gl-LICENSES.txt'
ls -l "$OUT/AmiPi603-gl.tgz" | awk '{ print "AmiPi603 GL archive: " $5 " bytes" }'
