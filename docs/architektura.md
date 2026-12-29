# AetherOS — nowa architektura (od 29.12.2026)

Pełny plan: dokument „AetherOS — plan projektu”. Ten plik streszcza decyzje dla kodu.

## Decyzje

| Temat | Decyzja |
| --- | --- |
| Jądro | Linux w `Kickstart.efi` (UKI) — jedyne jądro; daje sterowniki, SMP i ochronę pamięci |
| AROS | do wyrzucenia; obraz z AROS zostaje wersją testową do etapu N4 |
| Userland | od zera, w C, maksymalnie amigowy (wzór: AmigaOS 3.2.3, clean-room według dokumentacji) |
| Licencja | GPL-3.0-or-later dla całego nowego kodu |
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
