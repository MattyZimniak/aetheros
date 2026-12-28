#!/bin/sh
# NewOS — przygotowanie źródeł do budowy AROS (linux-x86_64 hosted).
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
#
# Pobiera wyłącznie z GitHuba i archiwum Ubuntu (serwery GNU bywają niedostępne):
#  - AROS (przypięty commit) + łatki NewOS z patches/aros
#  - external-sources AROS (lokalna pamięć podręczna zamiast cache://)
#  - gcc 10.5.0 i binutils 2.38 z puli źródeł Ubuntu (oryginalne tarballe wydań)
set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
AROS_COMMIT=${AROS_COMMIT:-b48fa15b6870f6d6a9fab620e6ab00b0b03090da}
PORTS=$TOP/ports
UBUNTU=http://archive.ubuntu.com/ubuntu/pool/main

mkdir -p "$PORTS"

if [ ! -d "$TOP/aros-src/.git" ]; then
    git clone https://github.com/aros-development-team/AROS.git "$TOP/aros-src"
fi
cd "$TOP/aros-src"
git checkout -q -B newos "$AROS_COMMIT"
git -c user.name=NewOS -c user.email=newos@localhost am -q "$TOP"/patches/aros/*.patch

if [ ! -d "$TOP/extsrc/.git" ]; then
    git clone --depth 1 https://github.com/aros-development-team/external-sources.git "$TOP/extsrc"
fi

cd "$PORTS"
if [ ! -f gcc-10.5.0.tar.xz ]; then
    curl -fL -o gcc-10.orig.tar.gz "$UBUNTU/g/gcc-10/gcc-10_10.5.0.orig.tar.gz"
    tar -xzf gcc-10.orig.tar.gz --strip-components=1 gcc-10-10.5.0/gcc-10.5.0.tar.xz
    rm -f gcc-10.orig.tar.gz
fi
if [ ! -f binutils-2.38.tar.gz ]; then
    curl -fL "$UBUNTU/b/binutils/binutils_2.38.orig.tar.xz" | xz -dc | gzip -1 > binutils-2.38.tar.gz
fi
# GLU: AROS chce 9.0.3 z archive.mesa3d.org; external-sources ma 9.0.2, a łatka AROS pasuje do obu
if [ ! -f glu-9.0.3.tar.gz ]; then
    t=$(mktemp -d)
    tar -xJf "$TOP/extsrc/glu-9.0.2.tar.xz" -C "$t" && mv "$t/glu-9.0.2" "$t/glu-9.0.3"
    tar -czf glu-9.0.3.tar.gz -C "$t" glu-9.0.3 && rm -rf "$t"
fi
# genctbl pobiera dane Unicode z unicode.org — bierzemy kopie z external-sources
cp -f "$TOP/extsrc/UnicodeData.txt" "$TOP/extsrc/SpecialCasing.txt" .

echo "Źródła gotowe. Dalej: scripts/build-hosted.sh"
