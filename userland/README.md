# AetherOS userland

Natywny, amigowy userland AetherOS na jądrze Linuksa. Czyste C (C11), `make`, licencja
**GPL-3.0-or-later** (tekst: `../LICENSE.GPL-3`). Architektura: `../docs/architektura.md`.

```
make          # build/libaether.a, build/libaether.so
make test     # testy jednostkowe
```

## libaether

| Plik | Co daje |
| --- | --- |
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
