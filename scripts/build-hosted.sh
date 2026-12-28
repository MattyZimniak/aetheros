#!/bin/sh
# classicOS — budowa AROS linux-x86_64 hosted (etap M0).
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
B=$TOP/build-hosted
mkdir -p "$B"
cd "$B"
if [ ! -f config.status ]; then
    "$TOP/aros-src/configure" --target=linux-x86_64 \
        --with-binutils-version=2.38 --with-gcc-version=10.5.0 \
        --with-portssources="$TOP/ports" --enable-ccache=no
fi
make -j"$(nproc)"
echo "Gotowe: $B/bin/linux-x86_64/AROS (start: boot/linux/AROSBootstrap)"
