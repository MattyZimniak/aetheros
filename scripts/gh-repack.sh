#!/bin/sh
# gh-repack.sh <url archiwum (np. z GitHuba)> <nazwa katalogu, np. libpng-1.6.59> [rozszerzenie: tar.gz]
# Pobiera archiwum źródeł i przepakowuje je tak, jak wydanie, którego szuka AROS (ports/<nazwa>.tar.gz).
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
set -eu
TOP=$(cd "$(dirname "$0")/.." && pwd)
url=$1 name=$2
out=$TOP/ports/$name.tar.gz
[ -f "$out" ] && exit 0
t=$(mktemp -d)
curl -fsSL -o "$t/a" "$url"
mkdir "$t/x"
case "$url" in *.zip) (cd "$t/x" && unzip -q ../a) ;; *) tar -xf "$t/a" -C "$t/x" ;; esac
set -- "$t"/x/*
mv "$1" "$t/$name"
tar -czf "$out" -C "$t" "$name"
rm -rf "$t"
echo "ports/$name.tar.gz"
