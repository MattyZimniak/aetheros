# AetherOS userland

AetherOS's native, Amiga-like userland on the Linux kernel. Plain C (C11) and `make`; licence
**LCL 1.5** (`../LICENSE`). Architecture notes: `../docs/architektura.md`.

```
make          # build/libaether.a, build/libaether.so, the programs, the default icons
make test     # unit tests, Shell scripts (tests/scripts/*, compared with *.expected), screen tests
```

## Programs

| Source | What it does |
| --- | --- |
| `init/aether-init.c` | process 1: moves onto a tmpfs, mounts the ext4 partitions `AETHEROS_<NAME>` as volumes (SYS → "System", WORK → "Work"), `Ram Disk:` (tmpfs) and the Linux base; the standard assigns (`SYS:`, `C:`, `S:`, `LIBS:`, `ENV:` = `RAM:Env`, `ENVARC:`, `T:`…); laptop keys, battery, sleep, Wi-Fi (wpa_supplicant), DHCP (busybox udhcpc), time zone and NTP; starts `S:Startup-Sequence` |
| `c/Shell.c` | `C:Shell`: the AmigaDOS interpreter — scripts (`.KEY`, `If`/`Else`/`EndIf`, `Skip`/`Lab`, `FailAt`, `Quit`), variables `$x` and `ENV:`, `` `command` ``, aliases, `>` `>>` `<`, `Run`, `Execute`, `Path`, `Prompt`; `S:Shell-Startup` for every new Shell |
| `c/*.c` | the `C:` commands, with AmigaOS 3.x argument templates; `MakeIcon` (icons from PNGs), `RunLinux` (a program in the Linux base) |
| `display/` | `aether-display`: the display server (DRM/KMS), window frames and gadgets, menus, input, clipboard |
| `wayland/` | `aether-wayland`: the Wayland compositor and the X window manager for rootless Xwayland |
| `system/` | `Workbench`, `Console` (the Shell window) |
| `prefs/` | `Input`, `Font`, `Network`, `Time` |
| `tools/`, `utilities/` | `Ed`, `MultiView` |
| `icons/` | `make-icons.py` draws the default icons; `make` turns them into `def_*.info` |

## libaether

| Source | What it gives |
| --- | --- |
| `lib/dos_*.c` | AmigaDOS paths (volumes, assigns, `/`, `:`), ReadArgs, patterns, dates and protection bits |
| `lib/exec_ports.c` | tasks, 32 signal bits, `Signal()`/`Wait()`, public and private ports, messages by copy |
| `lib/gfx.c`, `lib/font_ft.c` | drawing, fonts (FreeType + HarfBuzz, PSF) |
| `lib/intuition.c` | windows, events (IDCMP), menus, clipboard, drag images, screen titles |
| `lib/gadtools.c`, `lib/requester.c` | 3.x gadgets and requesters |
| `lib/widget.c` | the typed widget system (classes with a function table, layout groups, signals) |
| `lib/reaction.c`, `lib/reaction_text.c` | the other ReAction classes of 3.2 on the widget system |
| `lib/asl.c` | asl requesters (file, font, screen mode), the colour requester, the get* gadgets |
| `lib/prefs.c`, `lib/timeprefs.c` | ENV:Sys / ENVARC:Sys files (Save / Use), time zone, NTP |
| `lib/filetype.c` | file types (by content, then by name) |
| `lib/amigaicon.c`, `lib/iconimage.c` | `.info` icons: DiskObject, classic images, GlowIcons; PNG icons |
| `lib/appimage.c` | AppImages and a read-only squashfs reader (gzip, xz, zstd) |
| `lib/linuxbase.c` | the Linux base in `SYS:Linux`: listing, choosing, mounting |

The state shared by all processes lives in `$AETHER_RUN` (default `/run/aether`): `vol/<Name>`
(link to a volume's root), `assign/<Name>` (directories, one per line), `ports/<name>` (public
ports' sockets), `display` (the display server's socket), `wayland` (where Wayland and X11 are).

### Messages

`PutMsg()` sends a copy: the receiver gets its own, the sender may reuse its buffer at once, and no
pointer passes between processes. `ReplyMsg()` sends the changed copy back with the same `mn_ID`.
The largest message is 64 KB.
