# AetherOS — nowa architektura (od 29.12.2026)

Pełny plan: dokument „AetherOS — plan projektu”. Ten plik streszcza decyzje dla kodu.

## Decyzje

| Temat | Decyzja |
| --- | --- |
| Jądro | Linux w `Kickstart.efi` (UKI) — jedyne jądro; daje sterowniki, SMP i ochronę pamięci |
| AROS | do wyrzucenia; obraz z AROS zostaje wersją testową do etapu N4 |
| Userland | od zera, w C, maksymalnie amigowy (wzór: AmigaOS 3.2.3, clean-room według dokumentacji) |
| Licencja | Liberty & Reciprocity License (LCL) 1.5 dla całego kodu AetherOS (`LICENSE`); wcześniej GPL-3.0-or-later |
| Grafika | własny serwer `aether-display` na DRM/KMS (ekrany jak na Amidze, sprzętowy kursor, evdev) |
| Dyski | ext4 pod woluminami `SYS:` i `Work:`; `RAM:` = tmpfs; ścieżki Linuksa ukryte |
| Programy Linuksa | później (N5), Wayland na osobnym ekranie |
| SMP i pamięć | każdy program = proces Linuksa; `MEMF_PRIVATE` / `MEMF_SHARED` (memfd); bez globalnego `Forbid()` |

## Warstwy

1. Programy: Workbench, Prefs, Shell, polecenia `C:`.
2. `libaether`: exec (zadania, porty, wiadomości, sygnały, semafory), dos (woluminy, Assign, Lock/Open/Examine,
   ReadArgs), intuition, gadtools, locale, icon.
3. Usługi: `aether-display`, dźwięk (ALSA), sieć i Wi-Fi (wpa_supplicant, DHCP).
4. `aether-init` (proces 1): powstaje z `aros-src/arch/all-linux/bootstrap/aetheros_pid1.c` — montowanie,
   woluminy, klawisze laptopa, bateria, uśpienie, Wi-Fi, potem `S:Startup-Sequence` w natywnym Shellu.
5. Linux (Kickstart.efi).

## Etapy

| Etap | Wynik |
| --- | --- |
| N0 | repo userlandu, budowanie, libaether (porty, wiadomości, dos z woluminami), `aether-init`, ext4 |
| N1 | Shell i polecenia `C:`, Startup-Sequence; start do powłoki na konsoli |
| N2 | `aether-display`: ekrany, okna, wejście; okno `CON:`, intuition |
| N3 | toolkit w stylu 3.2, Workbench, Prefs; własne ikony |
| N4 | programy na co dzień; AetherOS zastępuje obraz z AROS |
| N5 | programy Linuksa (Wayland na osobnym ekranie) |
| N6 | OpenGL, emulator 68k |
| N7 | obraz USB/ISO, instalator, aktualizacje |

M4 (SMP wewnątrz AROS) wstrzymane — stan w `docs/m4-smp.md`.

## Technologie (decyzja 29.12.2026: „wszystko na nowoczesnych technologiach”)

Wygląd i zachowanie zostają amigowe, pod spodem obecne standardy Linuksa:

- **Ekran:** własny protokół AetherOS (gniazdo SEQPACKET), bez Waylanda pod spodem; programy Linuksa
  w N5 przez osobny ekran Wayland. DRM/KMS z dwoma buforami i page flipem (bez rwania),
  sprzętowy kursor; fbdev jako awaryjny.
- **Bufory okien:** memfd z pieczęciami (F_SEAL_SHRINK/GROW), sprawdzane po obu stronach; dma-buf
  dojdzie razem z GPU.
- **Czcionki:** FreeType + HarfBuzz (TTF/OTF, wygładzanie, kształtowanie, pełny Unicode). Czcionka
  systemowa DejaVu Sans Mono 14, ekranowa DejaVu Sans 13, zmiana w ENV:Sys/font.prefs; Terminus PSF
  jako awaryjna.
- **Wejście:** libinput (udev, hotplug, tap, akceleracja, przewijanie dwoma palcami, TrackPoint)
  i xkbcommon (układy XKB z DEVS:Keymaps/xkb, domyślnie „pl”). Ustawienia: ENV:Sys/keyboard.prefs
  i ENV:Sys/pointer.prefs. „Disable while typing” domyślnie wyłączone.
- **udev:** systemd-udevd w initramfs z krótkim zestawem reguł.
- **Tekst:** UTF-8 wszędzie (LANG=C.UTF-8, IUTF8 w terminalach, kolumny liczone w znakach).

## N4 (29.12.2026)

- AROS usunięty z repozytorium (łaty, skrypty budowy, opis M4/SMP); historia w git.
  Obraz budują tylko `scripts/build-aether.sh` i `make -C userland`.
- Zamiast dosłownego BOOPSI (TagItem, IPTR, Hook): widżety w C z tablicą funkcji klasy
  (`include/aether/widget.h`) — dziedziczenie przez osadzanie struktur, typowane wartości, sygnały
  i łącza, układ jak layout.gadget. GadTools zostaje jako prostszy zestaw.
- Typy plików jak DataTypes/DefIcons: `DEVS:DataTypes/filetypes` (zawartość, potem nazwa).
- Schowek w serwerze ekranu (memfd), przeciąganie z obrazem przy wskaźniku, zapytanie o okno
  w punkcie ekranu.
- Czas: strefa z `SYS:Locale/zoneinfo` przez `/etc/localtime` → `/run/aether/localtime`, SNTP.
