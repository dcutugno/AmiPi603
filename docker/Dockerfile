# SPDX-License-Identifier: MPL-2.0
# AmiPi603 cross-build toolbox. Both ARM host header locations are supported.
FROM ubuntu:26.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential ninja-build cmake git ca-certificates device-tree-compiler xxd zip python3 \
      gcc-15-aarch64-linux-gnu g++-15-aarch64-linux-gnu \
      gcc-15-powerpc-linux-gnu g++-15-powerpc-linux-gnu \
      qemu-system-ppc qemu-system-arm qemu-user binutils-m68k-linux-gnu python3-venv \
 && for d in /usr/aarch64-linux-gnu/include/gnu /usr/include/aarch64-linux-gnu/gnu; do \
      [ -f $d/stubs-lp64.h ] && cp $d/stubs-lp64.h $d/stubs-lp64_be.h; done; \
    ls /usr/aarch64-linux-gnu/include/gnu/stubs-lp64_be.h /usr/include/aarch64-linux-gnu/gnu/stubs-lp64_be.h 2>/dev/null | grep -q . \
 && rm -rf /var/lib/apt/lists/*
RUN dpkg-query -W -f='${Package}\t${Version}\n' > /toolbox-packages.tsv
