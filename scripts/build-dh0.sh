#!/bin/sh
# AetherOS — obraz partycji DH0: System (SFS) z drzewa image/system/AROS.
# SPDX-License-Identifier: GPL-3.0-or-later OR APL-1.1
#
# Linux nie umie zapisać SFS, więc partycję przygotowuje sam AROS: AROS hosted z drzewa budowania
# (okno X11 na Xvfb) startuje z kopii systemu, formatuje obraz przez hostdisk.device jako DH0:
# i kopiuje na niego system. Potrzebne: Xvfb (xvfb-run) i uprawnienia root (dowiązanie w /dev/aetheros).
#
#   OUT=image DH0_MB=1024 scripts/build-dh0.sh   →  image/dh0.img
set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
BUILD=$TOP/build-hosted/bin/linux-x86_64/AROS
OUT=${OUT:-$TOP/image}
SYS=$OUT/system/AROS
DH0_MB=${DH0_MB:-1024}
IMG=$OUT/dh0.img

[ -d "$SYS" ] || { echo "brak $SYS — najpierw scripts/build-image.sh" >&2; exit 1; }
command -v xvfb-run >/dev/null || { echo "potrzebny xvfb-run (pakiet xvfb)" >&2; exit 1; }

R=$(mktemp -d)
cleanup() { rm -f /dev/aetheros/dh0; rm -rf "$R"; }
trap cleanup EXIT

# AROS do budowania: kopia systemu + ekran X11 i start bez linuxfb (to tylko tutaj, nie trafia na DH0:)
cp -a "$SYS" "$R/AROS"
A=$R/AROS
grep -v '^arguments' "$BUILD/boot/linux/AROSBootstrap.conf" > "$A/boot/linux/AROSBootstrap.conf"
printf 'module Devs/hostdisk.device\nmodule L/sfs-handler\n' >> "$A/boot/linux/AROSBootstrap.conf"
cp -a "$BUILD"/Devs/Monitors/X11* "$A/Devs/Monitors/"
mv "$A/S/Startup-Sequence" "$A/S/Startup-Sequence.aetheros"
rm -f "$A/S/User-Startup"
cat > "$A/S/Startup-Sequence" <<'EOS'
; AetherOS build-dh0: formatowanie DH0: i kopia systemu, potem wyłączenie AROS
FailAt 21
Assign T: RAM:
; SFS sprawdza DH0: chwilę po starcie — formatowanie w tym czasie kończy się „brak dysku”
Wait 5
SYS:System/Format <S:AetherOS-Return DRIVE=DH0: NAME=System QUICK NOICONS >RAM:dh0.log
If WARN
    Echo "FORMAT-FAIL" >EMU:dh0.result
    C:Shutdown
EndIf
; SFS montuje wolumin chwilę po formatowaniu
Set n 0
Lab czekaj
If NOT EXISTS "DH0:"
    If $n GT 30
        Echo "MOUNT-FAIL" >EMU:dh0.result
        C:Shutdown
    EndIf
    Set n `Eval $n + 1`
    Wait 1
    Skip czekaj BACK
EndIf
; WARN = pojedyncze pliki w użyciu (AROSBootstrap) — niepotrzebne na DH0:
Copy SYS: DH0: ALL CLONE NOREQ BUF=256 >>RAM:dh0.log
If ERROR
    Echo "COPY-FAIL" >EMU:dh0.result
    Copy RAM:dh0.log EMU:dh0.log
    C:Shutdown
EndIf
Copy SYS:S/Startup-Sequence.aetheros DH0:S/Startup-Sequence
Delete >NIL: DH0:S/Startup-Sequence.aetheros DH0:Devs/Monitors/X11 DH0:Devs/Monitors/X11.info QUIET
Delete >NIL: DH0:boot ALL QUIET
; SFS zapisuje bufor po sekundzie bezczynności; Shutdown kończy AROS od razu
Lock DH0: ON
Wait 3
Copy RAM:dh0.log EMU:dh0.log
Echo "OK" >EMU:dh0.result
C:Shutdown
EOS

rm -f "$IMG"
truncate -s "${DH0_MB}M" "$IMG"
mkdir -p /dev/aetheros
ln -sf "$IMG" /dev/aetheros/dh0
(cd "$A" && timeout "${DH0_TIMEOUT:-3600}" xvfb-run -a ./boot/linux/AROSBootstrap >"$R/aros.out" 2>&1) || true
RES=$(cat "$A/dh0.result" 2>/dev/null || echo "BRAK")
if [ "$RES" != "OK" ]; then
    echo "build-dh0: nie udało się ($RES)" >&2
    tail -20 "$A/dh0.log" 2>/dev/null | tr '\r' '\n' >&2 || true
    exit 1
fi
echo "DH0: gotowe — $IMG ($(du -h "$IMG" | cut -f1) zajęte, ${DH0_MB} MB partycja)"
