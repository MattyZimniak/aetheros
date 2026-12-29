#!/bin/sh
# Display tests: aether-display in memory mode, the window demo, then Console with the Shell.
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
B=${BUILD:-build}
T=$(mktemp -d /tmp/aether-dt.XXXXXX)
export AETHER_RUN="$T/run"
mkdir -p "$AETHER_RUN" "$T/shots" "$T/sys/C" "$T/sys/Fonts" "$T/sys/S"
cp fonts/Uni2-Terminus16.psf "$T/sys/Fonts/default.psf"
cp fonts/*.ttf "$T/sys/Fonts/"
cp "$B"/C/* "$T/sys/C/"
printf 'Prompt "%%N.%%S> "\n' > "$T/sys/S/Shell-Startup"
"$B/tests/mkvol" "$AETHER_RUN" >/dev/null
mkdir -p "$AETHER_RUN/ram/Env/Sys" "$AETHER_RUN/ram/T" "$AETHER_RUN/work"
ln -sfn "$T/sys" "$AETHER_RUN/vol/System"
for a in SYS:System C:System/C FONTS:System/Fonts S:System/S; do
    n=${a%%:*}; d=${a#*:}
    case $d in System) p="$T/sys";; *) p="$T/sys/${d#System/}";; esac
    printf '%s\n' "$p" > "$AETHER_RUN/assign/$n"
done
"$B/System/aether-display" mem:960x600 2>"$T/display.log" &
DPID=$!
cleanup() { kill $DPID 2>/dev/null; wait $DPID 2>/dev/null; }
trap cleanup EXIT
i=0; while [ ! -S "$AETHER_RUN/display" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done

"$B/tests/display_demo" "$T/shots/demo" >/dev/null
echo "display_demo: ok"

"$B/tests/menu_test" "$T/shots/menu"
echo "menu: ok"

"$B/tests/gadget_test" "$T/shots/gad"
echo "gadget: ok"

mkdir -p "$T/sys/System"
cp "$B/System/Console" "$T/sys/System/"
"$B/tests/wb_test" "$B/System/Workbench" "$T/shots/wb"
echo "workbench: ok"

mkdir -p "$T/sys/Prefs/Env-Archive/Sys"
printf '%s\n' "$T/sys/Prefs/Env-Archive" > "$AETHER_RUN/assign/ENVARC"
"$B/tests/prefs_test" "$B/Prefs" "$T/shots/prefs" || { [ -n "$KEEP_SHOTS" ] && cp "$T"/shots/*.ppm "$KEEP_SHOTS"/; exit 1; }
echo "prefs: ok"

"$B/tests/console_test" "$B/System/Console" "$T/shots/console" "$T/sys"
echo "console: ok"
if [ -n "$KEEP_SHOTS" ]; then cp "$T"/shots/*.ppm "$KEEP_SHOTS"/; fi
cleanup
trap - EXIT
case "$T" in /tmp/aether-dt.*) find "$T" -depth -delete ;; esac
