#!/bin/sh
# AetherOS: a throw-away System:/Ram Disk: like aether-init sets up, for testing C: commands on the host.
# SPDX-License-Identifier: LicenseRef-LCL-1.5
#   . tests/shell-env.sh   -> $T (root), AETHER_RUN set, System:C holds build/C/*
T=$(mktemp -d /tmp/aeth-shell.XXXXXX)
export AETHER_RUN=$T/run
mkdir -p "$T/sys/C" "$T/sys/S" "$T/sys/Libs" "$T/sys/Prefs/Env-Archive" "$T/ram/T" "$T/ram/Env" "$T/work"
cp build/C/* "$T/sys/C/"
A=build/C/Assign
build/tests/mkvol "$T" 2>/dev/null || true
