#!/bin/sh
# git-file.sh <repo url> <ref (tag/commit)> <katalog docelowy> <ścieżka w repo>...
# Pobiera pojedyncze pliki z repozytorium git bez pobierania całej historii ani wszystkich plików.
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
set -eu
repo=$1 ref=$2 dest=$3; shift 3
t=$(mktemp -d)
git -C "$t" init -q
git -C "$t" remote add origin "$repo"
git -C "$t" fetch -q --depth 1 --filter=blob:none origin "$ref"
mkdir -p "$dest"
for p in "$@"; do
    git -C "$t" show "FETCH_HEAD:$p" > "$dest/$(basename "$p")"
done
rm -rf "$t"
