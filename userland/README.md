# AetherOS userland

Natywny, amigowy userland AetherOS na jądrze Linuksa. Czyste C (C11), `make`, licencja
**GPL-3.0-or-later** (tekst: `../LICENSE.GPL-3`). Architektura: `../docs/architektura.md`.

```
make          # build/libaether.a, build/libaether.so
make test     # testy jednostkowe i skrypty Shella (tests/scripts/*, wynik porównany z *.expected)
```

## Programy

| Plik | Co robi |
| --- | --- |
| `init/aether-init.c` | proces 1: montowanie, partycje ext4 `AETHEROS_<NAZWA>` jako woluminy (SYS → „System”, WORK → „Work”), `Ram Disk:` (tmpfs), standardowe przypisania (`SYS:`, `C:`, `S:`, `LIBS:`, `ENV:` = `RAM:Env`, `ENVARC:`, `T:`…), klawisze laptopa, bateria, uśpienie, Wi-Fi (wpa_supplicant), DHCP (busybox udhcpc), start `S:Startup-Sequence` |
| `c/Shell.c` | `C:Shell`: interpreter AmigaDOS — skrypty (`.KEY`, `If`/`Else`/`EndIf`, `Skip`/`Lab`, `FailAt`, `Quit`), zmienne `$x` i `ENV:`, `` `polecenie` ``, aliasy, `>` `>>` `<`, `Run`, `Execute`, `Path`, `Prompt`; `S:Shell-Startup` przy każdym nowym Shellu |
| `c/*.c` | polecenia `C:`: Assign, Avail, Copy, Date, Delete, Dir, Eval, Info, List, MakeDir, Rename, Status, Type, Version, Wait — szablony argumentów jak w AmigaOS 3.x |

Obraz USB nowej architektury: `TARGET=qemu|x280 scripts/build-aether.sh` → `image-aether-$TARGET/aether-usb.img`
(EFI + `AETHEROS_SYS` + `AETHEROS_WORK`). Dziennik startu: `AetherOS/aetheros-boot.log` na partycji EFI.

## libaether

| Plik | Co daje |
| --- | --- |
| `lib/dos_readargs.c` | ReadArgs: argumenty według szablonu AmigaDOS (`FROM/M/A,TO/A,ALL/S`) |
| `lib/dos_util.c` | wzorce AmigaDOS (`#?`, `?`, `(a\|b)`, `~`, `[a-z]`), daty i bity ochrony w stylu Amigi |
| `include/aether/dos.h`, `lib/dos_path.c` | ścieżki AmigaDOS: woluminy, Assign (także wielokrotny), `/` = katalog wyżej, `:` = korzeń woluminu, nazwy bez względu na wielkość liter |
| `include/aether/exec.h`, `lib/exec_ports.c` | zadania (wątki), 32 bity sygnałów, `Signal()`/`Wait()`, porty publiczne i prywatne, wiadomości przez kopię |

Stan wspólny dla wszystkich procesów leży w katalogu `$AETHER_RUN` (domyślnie `/run/aether`):
`vol/<Nazwa>` (dowiązanie do korzenia woluminu), `assign/<Nazwa>` (katalogi, jeden na wiersz),
`ports/<nazwa>` (gniazda portów publicznych).

### Wiadomości

`PutMsg()` wysyła kopię: odbiorca dostaje własny egzemplarz, nadawca od razu może użyć swojego
bufora ponownie, a żaden wskaźnik nie przechodzi między procesami. `ReplyMsg()` odsyła zmieniony
egzemplarz z tym samym `mn_ID`. Największa wiadomość: 64 KB; większe dane pójdą przez `MEMF_SHARED`.

Pomiar (29.12.2026, maszyna wirtualna z 2 rdzeniami): wymiana tam i z powrotem między dwoma
procesami trwa 6,7 µs na jednym rdzeniu (zwykły potok Linuksa: 2,5 µs) i 32 µs między rdzeniami
(potok: 24 µs). Na prawdziwym sprzęcie budzenie między rdzeniami jest kilka razy szybsze.

## N3: Workbench, Prefs, gadżety

- `include/aether/gadtools.h`, `lib/gadtools.c` — gadżety AmigaOS 3.x: przycisk, checkbox, cycle,
  pole tekstowe (UTF-8, hasło), liczba, suwak, lista, MX, tekst; requestery `ag_easy_request`,
  `ag_string_request`.
- Menu okien (`aeth_set_menu`, `ANewMenu`): pasek menu ekranu pod prawym przyciskiem, podmenu,
  znaczniki, skróty Amiga+klawisz (prawy lub lewy klawisz Windows).
- `include/aether/prefs.h`, `lib/prefs.c` — pliki ENV:Sys / ENVARC:Sys (Zapisz / Użyj).
- `SYS:System/Workbench` — woluminy na tle, szuflady (ikony / nazwy), uruchamianie, menu
  Workbench / Okno / Ikony / Narzędzia, odświeżanie przez inotify. `C:LoadWB`, `C:NewShell`.
- `SYS:Prefs/Input` (układ XKB, powtarzanie, touchpad — od razu), `SYS:Prefs/Font`,
  `SYS:Prefs/Network` (Wi-Fi: lista sieci, hasło wpisuje użytkownik, plik 0600; Użyj = tylko w RAM).
