# AetherOS

AetherOS is an AmigaOS 3.2.3 workalike for modern PCs. The machine boots straight into the
Workbench — no X11, no Linux desktop. Underneath, a Linux kernel packed as **Kickstart**
(`Kickstart.efi`) drives the hardware; everything the user sees is new code written from scratch in
C: the Shell and the `C:` commands, volumes and assigns, windows, menus and gadgets, the Workbench,
Prefs and the applications.

**Function and use follow AmigaOS 3.2.3 one to one. The look is AetherOS's own** — "Darkroom":
the Amiga's window frames, gadgets and icons in the colours of a photographic darkroom (warm black
and graphite, cream text, a safelight red for what is selected or active).

![Workbench](docs/workbench.png)

The behaviour of AmigaOS 3.2.3 is rebuilt from its documentation, without copying its code,
headers or artwork. Underneath sit today's Linux standards: DRM/KMS, libinput, xkbcommon,
FreeType + HarfBuzz, udev, Wayland, UTF-8 everywhere.

The user interface is in Polish for now (the screenshots show it); localisation comes with
`locale.library`-style catalogs.

## What is there

### Workbench

![Workbench menus](docs/menu.png)

- Volumes on the backdrop (**System**, **Work**, **Ram Disk**), drawer windows by icons or by name,
  refreshed by themselves (inotify). The screen title shows the release, free memory, the CPU, the
  number of running programs and the date and time; a volume's window shows how full it is.
- **Icons are real Amiga `.info` files**, read and written as `icon.library` does: the DiskObject
  (type, default tool, tool types, position, drawer window, stack), classic planar images and
  **GlowIcons** (up to 256 colours, two images: normal and selected). A selected icon shows its
  second image — darker, with a glow round it (drawers open). Files and volumes without an icon get
  a default one from `ENV:Sys/def_*.info`, as with DefIcons; `C:MakeIcon` makes icons from PNGs.
- **Snapshot / Unsnapshot** (Amiga+S / Amiga+U), **Snapshot Window / All**: positions, window place
  and size, Show and View are kept in the `.info` files. Clean Up arranges icons without saving.
- Drag and drop: move within a volume, copy between volumes, drop onto a drawer, a disk or a
  program (which opens the file). Lasso and Shift+click select several icons.
- The menus of 3.2: Workbench (Backdrop, Execute Command, Redraw / Update All, Last Message, About,
  Quit), Window (New Drawer, Open Parent, Update, Select Contents, Clean Up, Resize to Fit,
  Snapshot, Show, View By Icon / Name / Date / Size / Type), Icons (Open, Copy, Rename,
  Information, Snapshot / Unsnapshot, Leave Out, Put Away, Delete, Empty Trash), Tools (Reset
  Workbench).
- A **Trashcan** on every volume, emptied after a question; **Leave Out / Put Away** keep icons on
  the backdrop through the volume's `.backdrop` file, as on 3.2.
- Menus under the right mouse button with sub-menus, check marks and **Amiga+key** shortcuts (the
  Amiga key is either Windows key — laptops often have only the left one).
- **File types** (as DataTypes / DefIcons): recognised by content, then by name, from an editable
  list `DEVS:DataTypes/filetypes` — pictures (IFF ILBM too), music modules, LhA/LZX/ZIP, ADF/DMS,
  documents, scripts, Amiga and Linux programs, AppImages. `C:WhatIs` tells what a file is.

### Shell and `C:`

![Shell](docs/shell.png)

- `C:Shell` — the AmigaDOS interpreter: scripts (`.KEY`, `If`/`Else`/`EndIf`, `Skip`/`Lab`,
  `FailAt`, `Quit`), local and global variables, `` `command` ``, aliases, redirection, `Run`,
  `Execute`, `Path`, `Prompt`; `S:Startup-Sequence` and `S:Shell-Startup`.
- Commands with AmigaDOS argument templates (`ReadArgs`): Assign, Avail, Copy, Date, Delete, Dir,
  Eval, Info, List, MakeDir, Rename, Status, Type, Version, Wait, WhatIs, MakeIcon, RunLinux…
- AmigaDOS paths everywhere: volumes, multi-directory assigns, `/` for the parent, `:` for the
  volume's root, names that ignore case, patterns (`#?`, `(a|b)`, `~`, `[a-z]`).
- The Shell window (`Console`): a terminal with a pty, VT100, UTF-8, selection with the mouse and
  the clipboard (Amiga+C / Amiga+V, middle button).

### Screen, windows, gadgets

- `aether-display` — AetherOS's own display server on DRM/KMS (double buffering with page flips,
  hardware pointer). Programs draw into sealed memfd buffers; the server draws the frames and the
  window gadgets (close, zoom, depth, size), with Intuition's behaviour: a click activates without
  bringing to front, dragging, sizing.
- **Screens**, as Intuition's: programs may open screens of their own, each with its title bar;
  a screen dragged down by its bar shows the ones behind it, its depth gadget sends it to the back
  or brings it to the front, left Amiga+M / left Amiga+N cycle the screens and bring the Workbench
  to the front.
- Border scrollers in drawer windows (knob, page clicks, arrows that repeat while held).
- Fonts: FreeType + HarfBuzz. The default system and screen font is **Topaz Unicode** (the
  Amiga's Topaz redrawn with Unicode coverage); DejaVu and Terminus are included.
- Input: libinput (tap, drag, two-finger scrolling, TrackPoint, hotplug) and xkbcommon (any XKB
  layout; Polish programmer's by default).
- **Widgets** (`include/aether/widget.h`): what BOOPSI and ReAction give in 3.2, as a typed widget
  system in plain C — classes with a table of functions and inheritance, signals and links between
  values, groups that lay out the window for any font. The ReAction classes of 3.2
  (`include/aether/reaction.h`): window, layout, page, clicktab, button, checkbox, chooser (cycle or
  pop-up list), string, integer, slider, scroller, radio button, list browser (columns, sorting,
  tree, check boxes, multi-select), texteditor, virtual, fuelgauge, palette, speedbar, datebrowser,
  gradientslider, colorwheel, tapedeck, sketchboard, getfile, getfont, getscreenmode, getcolor,
  popupmenu, requester, and the glyph, label, led, bevel and bitmap images.
- asl.library requesters (file, font, screen mode) and a colour requester, as windows of widgets.
- Requesters, the clipboard (in the display server), `gadtools`-style gadgets.

### Prefs and applications

![Prefs/Time](docs/prefs.png)

Each with **Save** (ENVARC: — for good), **Use** (ENV: — until shutdown) and **Cancel**:

- **Input** — keyboard layout, key repeat; touchpad and mouse. Takes effect at once.
- **Font** — the system and screen fonts, with a preview.
- **Time** — time zone, date and time, time from the internet (NTP) at every start.
- **Network** — Wi-Fi: networks nearby with their signal, state and IP address, WPA2/WPA3 or open,
  remembered networks. The password is typed by the user only; its file is readable by root only,
  and "Use" keeps the network in RAM only.

- **Ed** (`SYS:Tools/Ed`) — text editor: UTF-8, mouse and Shift selection, clipboard, undo, find and
  replace, go to line, auto-indent.
- **MultiView** (`SYS:Utilities/MultiView`) — text and pictures: PNG, JPEG, GIF, BMP, PSD, TGA and
  IFF ILBM (EHB too).

### Linux programs as Amiga windows

![Linux programs](docs/linux.png)

- `aether-wayland` — a Wayland compositor whose windows are Amiga windows (xdg-shell, server-side
  decorations, keyboard and clipboard shared with the Amiga side).
- **Xwayland without a root window**: every X11 window is an Amiga window (an own X window manager
  over xcb).
- The **Linux base**: Ubuntu 24.04 with GTK, Qt, Mesa, multimedia and fonts in one read-only
  squashfs file in `SYS:Linux`, mounted at boot (`scripts/build-linuxbase.sh` builds it).
- `C:RunLinux` runs a program in the base, isolated by bubblewrap: the volumes at `/aether`, the
  home in `Work:Home/Linux`. **AppImages** start with a double click, without FUSE, and show their
  own icon (read straight from the squashfs inside the AppImage).
- GTK 3, GTK 4 and libadwaita draw no title bars of their own: the frame is the Amiga's
  (KDE's server decoration protocol and GTK-NoCSD).

### Hardware

- Ctrl + both Amiga keys (and Ctrl+Alt+Del) — reset; the power button — shutdown.
- Brightness, volume, sleep when the lid is closed, battery state.
- Sound: ALSA. Network: the Linux TCP/IP stack, DHCP, Wi-Fi through wpa_supplicant.
- Tested on a ThinkPad X280 and in QEMU.

## Booting

1. UEFI starts `EFI/AetherOS/Kickstart.efi` (kernel and initramfs in one file, a UKI).
2. Process 1 (`aether-init`) moves itself onto a tmpfs, mounts the volumes and the Linux base,
   starts udev, the network, the laptop keys, the display server and the Wayland compositor.
3. The Shell runs `S:Startup-Sequence`, which ends with `LoadWB` and `EndCLI`.
4. The Workbench remains.

## Volumes

| GPT partition | Volume | File system |
| --- | --- | --- |
| EFI (FAT32, label `AETHEROS`) | — (`Kickstart.efi`, systemd-boot, logs in `AetherOS/`) | FAT32 |
| `AETHEROS_SYS` | **System** (`SYS:`) | ext4 |
| `AETHEROS_WORK` | **Work** | ext4 |
| — | **Ram Disk** (`RAM:`, `T:`, `ENV:`) | tmpfs |

Assigns as on the Amiga: `C: S: L: LIBS: DEVS: FONTS: LOCALE: ENVARC: ENV: T:`.
Other disks in the computer are not touched.

## Roadmap

| Stage | What | State |
| --- | --- | --- |
| N0–N2 | `libaether` (dos, exec), `aether-init`, Shell and `C:`, the display server, the Shell window | done |
| N3–N4 | Workbench, menus, gadgets, requesters, Prefs, clipboard, file types, Ed, MultiView, widgets | done |
| N5 | Linux programs: Wayland, rootless Xwayland, the squashfs Linux base, AppImages; Amiga icons (`.info`, GlowIcons, DefIcons); the Darkroom look | done |
| N6 | the rest of 3.2.3: screens and border scrollers, ReAction classes, asl requesters, Trashcan, Leave Out / Put Away, lasso, the full Workbench menus (done); Palette and ScreenMode prefs | next |
| N7 | updates: a program for newer Kickstarts and Linux bases, system updates as packages with an Installer script | |
| N8 | installer, ISO | |

## Building (Ubuntu 24.04)

```
sudo apt install build-essential pkg-config libdrm-dev libinput-dev libudev-dev libxkbcommon-dev \
     libfreetype-dev libharfbuzz-dev libwayland-dev wayland-protocols libxcb1-dev \
     libxcb-composite0-dev zlib1g-dev libzstd-dev liblzma-dev python3-pil \
     systemd-ukify systemd-boot-efi e2fsprogs dosfstools mtools zstd cpio bubblewrap \
     debootstrap squashfs-tools qemu-system-x86 ovmf
make -C userland                          # libaether, aether-init, the display server, Shell, C:, programs, icons
make -C userland test                     # unit tests, Shell scripts, the screen in memory (screenshots)
sudo sh scripts/build-linuxbase.sh        # the Linux base (optional): image-linux/base-24.04-*.sqfs
TARGET=qemu sh scripts/build-aether.sh    # image-aether-qemu/aether-usb.img
TARGET=x280 sh scripts/build-aether.sh    # the image for a ThinkPad X280
sh scripts/run-qemu.sh                    # the QEMU image in a window
```

The screen tests need no graphics card: `aether-display mem:960x600` draws into memory, and the
test programs click, type and take screenshots.

## USB stick

```
sudo dd if=image-aether-x280/aether-usb.img of=/dev/sdX bs=4M conv=fsync   # sdX = the stick; it is erased
```

Secure Boot must be off. Kernel command line options (space in the systemd-boot menu):
`aetheros.debug=1` (input log), `aetheros.text=1` (text console without the display server),
`aetheros.sleep=freeze|off`, `aetheros.nolog=1`. The boot log: `AetherOS/aetheros-boot.log` on the
EFI partition.

## Repository

| Directory | Contents |
| --- | --- |
| `userland/include/aether`, `userland/lib` | `libaether`: dos, exec, graphics, fonts, intuition, gadtools, widgets, prefs, file types, icons, AppImages |
| `userland/init` | `aether-init` — process 1 |
| `userland/display` | `aether-display` — the display server, menus, input |
| `userland/wayland` | `aether-wayland` — the Wayland compositor and the X window manager |
| `userland/c` | the Shell and the `C:` commands |
| `userland/system`, `userland/prefs` | Workbench, Console; Prefs |
| `userland/tools`, `userland/utilities` | Ed; MultiView |
| `userland/icons` | the default icons (drawn by `make-icons.py`) |
| `userland/fonts`, `userland/third_party` | fonts; stb_image |
| `userland/tests` | tests |
| `scripts/` | the system image, the Linux base, QEMU |
| `docs/` | screenshots, architecture notes |

## Licence

AetherOS is released under the **Liberty & Reciprocity License (LCL) 1.5** — see `LICENSE`
(in the files: `SPDX-License-Identifier: LicenseRef-LCL-1.5`). Earlier versions (up to commit
`98280ca`) were released under GPL-3.0-or-later and remain available under it in the git history.

Parts by other authors keep their own licences: the DejaVu fonts (Bitstream Vera / DejaVu
licence), Terminus (SIL OFL 1.1), Topaz Unicode (ISC) — `userland/fonts/`; stb_image (MIT or
public domain) — `userland/third_party/stb/`; GTK-NoCSD (GPL-3.0-or-later), built separately inside
the Linux base by `scripts/build-linuxbase.sh`. The Linux kernel, busybox and the programs of the
Ubuntu base are separate programs on the same image, under their own licences.

AmigaOS is a trademark of its owners; AetherOS is an independent project, not affiliated with them.
