#!/bin/sh
# Display tests: aether-display in memory mode, the window demo, then Console with the Shell.
# SPDX-License-Identifier: LicenseRef-LCL-1.5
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
cleanup() { kill $DPID 2>/dev/null; wait $DPID 2>/dev/null; [ -n "$KEEP_SHOTS" ] && cp "$T"/shots/*.ppm "$KEEP_SHOTS"/ 2>/dev/null; true; }
trap cleanup EXIT
i=0; while [ ! -S "$AETHER_RUN/display" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done

"$B/tests/display_demo" "$T/shots/demo" >/dev/null
echo "display_demo: ok"
"$B/tests/screen_test" "$T/shots/screen" | grep -v ": ok$" || true
"$B/tests/screen_test" "$T/shots/screen2" >/dev/null || { echo "screen_test: BŁĄD"; exit 1; }
echo "screens: ok"

"$B/tests/menu_test" "$T/shots/menu"
echo "menu: ok"

"$B/tests/gadget_test" "$T/shots/gad"
echo "gadget: ok"

mkdir -p "$T/sys/System"
cp "$B/System/Console" "$T/sys/System/"
echo "do przeciągnięcia" > "$AETHER_RUN/ram/plik.txt"
"$B/tests/wb_test" "$B/System/Workbench" "$T/shots/wb"
echo "workbench: ok"

mkdir -p "$T/sys/Prefs/Env-Archive/Sys" "$T/layout"
export AETHER_LAYOUT_DUMP="$T/layout"
printf '%s\n' "$T/sys/Prefs/Env-Archive" > "$AETHER_RUN/assign/ENVARC"
"$B/tests/prefs_test" "$B/Prefs" "$T/shots/prefs" || { [ -n "$KEEP_SHOTS" ] && cp "$T"/shots/*.ppm "$KEEP_SHOTS"/; exit 1; }
echo "prefs: ok"

# pictures and text for MultiView: a PNG, an IFF ILBM (ByteRun1, 4 planes), text
python3 - "$T" <<'PY'
import struct, sys, zlib
t = sys.argv[1]
w, h = 64, 48
def png(path):
    raw = b''.join(b'\0' + b''.join(bytes((x * 4, y * 5, 128)) for x in range(w)) for y in range(h))
    def chunk(k, d): return struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                          + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))
def ilbm(path):
    planes = 4
    rowbytes = ((w + 15) // 16) * 2
    body = b''
    for y in range(h):
        for p in range(planes):
            row = bytearray(rowbytes)
            for x in range(w):
                if ((x // 8 + y // 8) % 16 >> p) & 1:
                    row[x // 8] |= 0x80 >> (x % 8)
            body += bytes((rowbytes - 1,)) + bytes(row)        # ByteRun1: a literal run
    bmhd = struct.pack('>HHhhBBBBHBBhh', w, h, 0, 0, planes, 0, 1, 0, 0, 10, 11, w, h)
    cmap = b''.join(bytes((i * 16, 255 - i * 16, (i * 40) & 255)) for i in range(16))
    def ch(k, d): return k + struct.pack('>I', len(d)) + d + (b'\0' if len(d) & 1 else b'')
    form = b'ILBM' + ch(b'BMHD', bmhd) + ch(b'CMAP', cmap) + ch(b'BODY', body)
    open(path, 'wb').write(b'FORM' + struct.pack('>I', len(form)) + form)
png(t + '/obraz.png')
ilbm(t + '/obraz.iff')
open(t + '/tekst.txt', 'w').write('MultiView — tekst\n\tz tabulatorem\nZażółć gęślą jaźń\n' + ''.join('wiersz %d\n' % i for i in range(100)))
PY
"$B/tests/apps_test" "$B" "$T" "$T/shots/apps"
echo "apps: ok"

"$B/tests/widget_test" "$T/shots/widget"
echo "widget: ok"

"$B/tests/reaction_test" "$T/shots/reaction" | grep -v ": ok$" || true
"$B/tests/reaction_test" "$T/shots/reaction2" >/dev/null || { echo "reaction_test: BŁĄD"; exit 1; }
echo "reaction: ok"

# Linux programs through aether-wayland (when foot is there): a line typed with AltGr letters
if command -v foot >/dev/null 2>&1; then
    rm -f "$T/wl-out"
    "$B/System/aether-wayland" foot sh -c "read x; printf '%s' \"\$x\" > $T/wl-out" >/dev/null 2>&1 &
    WLPID=$!
    sleep 3
    "$B/tests/wl_keys" "Zaba @@ #
"
    sleep 1
    printf '%s\n' '{"type":"shot"}' >/dev/null
    kill $WLPID 2>/dev/null; wait $WLPID 2>/dev/null || true
    if [ "$(cat "$T/wl-out" 2>/dev/null)" != "Zaba żż ł" ]; then
        echo "wayland: foot dostał \"$(cat "$T/wl-out" 2>/dev/null)\""; exit 1
    fi
    echo "wayland: ok"
fi

# X11 programs through Xwayland (when xterm is there): the X window is an AetherOS window
if command -v xterm >/dev/null 2>&1 && command -v Xwayland >/dev/null 2>&1; then
    rm -f "$T/x-out" "$AETHER_RUN/wayland"
    "$B/System/aether-wayland" >/dev/null 2>&1 &
    WLPID=$!
    i=0; while ! grep -q '^DISPLAY=' "$AETHER_RUN/wayland" 2>/dev/null && [ $i -lt 50 ]; do sleep 0.2; i=$((i+1)); done
    XD=$(sed -n 's/^DISPLAY=//p' "$AETHER_RUN/wayland")
    DISPLAY=$XD xterm -geometry 40x6+100+100 -e sh -c "read x; printf '%s' \"\$x\" > $T/x-out" >/dev/null 2>&1 &
    XTPID=$!
    sleep 3
    "$B/tests/wl_click" 150 150
    "$B/tests/wl_keys" "aether
"
    sleep 1
    kill $XTPID $WLPID 2>/dev/null || true; wait $XTPID 2>/dev/null || true; wait $WLPID 2>/dev/null || true
    if [ "$(cat "$T/x-out" 2>/dev/null)" != "aether" ]; then
        echo "x11: xterm dostał \"$(cat "$T/x-out" 2>/dev/null)\" (DISPLAY=$XD)"; exit 1
    fi
    echo "x11: ok"
fi

"$B/tests/console_test" "$B/System/Console" "$T/shots/console" "$T/sys"
echo "console: ok"
if [ -n "$KEEP_SHOTS" ]; then cp "$T"/shots/*.ppm "$KEEP_SHOTS"/; fi
cleanup
trap - EXIT
case "$T" in /tmp/aether-dt.*) find "$T" -depth -delete ;; esac
