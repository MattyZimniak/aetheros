#!/bin/sh
# classicOS — przygotowanie źródeł do budowy AROS (linux-x86_64 hosted).
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
#
# Pobiera wyłącznie z GitHuba i archiwum Ubuntu (serwery GNU bywają niedostępne):
#  - AROS (przypięty commit) + łatki classicOS z patches/aros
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
git checkout -q -B classicos "$AROS_COMMIT"
git submodule update --init --depth 1 --jobs 8
git -c user.name=classicOS -c user.email=classicos@localhost am -q "$TOP"/patches/aros/*.patch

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
# Biblioteki, których serwery bywają niedostępne (SourceForge, archives.boost.io, storage.googleapis.com):
# te same wydania z oficjalnych repozytoriów na GitHubie, przepakowane pod nazwy, których szuka AROS.
R=$TOP/scripts/gh-repack.sh
$R https://github.com/freetype/freetype/archive/refs/tags/VER-2-15-0.tar.gz freetype-2.15.0
$R https://github.com/pnggroup/libpng/archive/refs/tags/v1.6.59.tar.gz libpng-1.6.59
$R https://github.com/boostorg/boost/releases/download/boost-1.92.0/boost-1.92.0-b2-nodocs.tar.gz boost_1_92_0
$R https://github.com/webmproject/libwebp/archive/refs/tags/v1.6.0.tar.gz libwebp-1.6.0
# Czcionki Noto: AROS bierze je przez raw.githubusercontent.com — tu przez git, tylko potrzebne pliki
G=$TOP/scripts/git-file.sh
[ -f noto-cjk-Sans2.004/NotoSansCJK-Regular.ttc ] || \
    $G https://github.com/notofonts/noto-cjk.git Sans2.004 noto-cjk-Sans2.004 Sans/OTC/NotoSansCJK-Regular.ttc LICENSE
[ -f noto-emoji-v2.051/NotoColorEmoji.ttf ] || \
    $G https://github.com/googlefonts/noto-emoji.git v2.051 noto-emoji-v2.051 fonts/NotoColorEmoji.ttf LICENSE
M=noto-monoemoji-8b0a1d0f5983c89bc2b93f1b5fb55f9e252744b5
if [ ! -f "$M/NotoEmoji%5Bwght%5D.ttf" ]; then
    $G https://github.com/google/fonts.git 8b0a1d0f5983c89bc2b93f1b5fb55f9e252744b5 "$M" \
        "ofl/notoemoji/NotoEmoji[wght].ttf" ofl/notoemoji/OFL.txt
    cp "$M/NotoEmoji[wght].ttf" "$M/NotoEmoji%5Bwght%5D.ttf"
fi
# genctbl pobiera dane Unicode z unicode.org — bierzemy kopie z external-sources
cp -f "$TOP/extsrc/UnicodeData.txt" "$TOP/extsrc/SpecialCasing.txt" .

echo "Źródła gotowe. Dalej: scripts/build-hosted.sh"
