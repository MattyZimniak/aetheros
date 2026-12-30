#!/bin/sh
# AetherOS: runs tests/scripts/* in C:Shell inside a throw-away environment; compares with *.expected
# SPDX-License-Identifier: LicenseRef-LCL-1.5
set -u
cd "$(dirname "$0")/.."
U=$PWD
fail=0
for s in tests/scripts/*; do
    case "$s" in *.expected) continue ;; esac
    . tests/shell-env.sh
    cp "$s" "$T/sys/S/"
    name=$(basename "$s")
    out=$(cd "$T/sys" && "$U/build/C/Shell" "S:$name" Ala 2>&1)
    rc=$?
    if [ "$out" = "$(cat "$s.expected")" ]; then
        echo "ok   $name (rc $rc)"
    else
        echo "FAIL $name (rc $rc)"
        printf '%s\n' "$out" | diff "$s.expected" - | head -20
        fail=1
    fi
    rm -rf "$T"
done
exit $fail
