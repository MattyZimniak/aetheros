#!/usr/bin/env python3
# AetherOS — the default icons (DefIcons: ENV:Sys/def_*.info) in the Darkroom style, drawn here:
# warm black and graphite, cream paper, safelight red. Each is drawn 4× larger and scaled down
# (smooth edges), into a 48×44 picture with room for the selected image's glow.
# Writes icons/png/NAME.png (and NAME-sel.png where the selected look is drawn, as the open
# drawer); C:MakeIcon turns them into GlowIcons.
# SPDX-License-Identifier: LicenseRef-LCL-1.5
import os
import sys
from PIL import Image, ImageDraw, ImageFilter

S = 4                    # supersampling
W, H = 48, 44            # the icon; 3 pixels round the art stay free for the glow
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "png")

PAPER = (216, 207, 199)
PAPER_D = (176, 166, 158)
INK = (58, 51, 49)
SAFE = (200, 70, 48)
EMBER = (224, 93, 68)
LAMP = (46, 20, 20)
GRAPH = (28, 25, 25)
DARK = (11, 9, 9)
METAL = (143, 133, 126)
METAL_L = (190, 180, 172)


def canvas():
    im = Image.new("RGBA", (W * S, H * S), (0, 0, 0, 0))
    return im, ImageDraw.Draw(im)


def R(x0, y0, x1, y1):
    return [x0 * S, y0 * S, x1 * S - 1, y1 * S - 1]


def vgrad(d, box, top, bottom):
    x0, y0, x1, y1 = box
    for y in range(y0, y1 + 1):
        t = (y - y0) / max(1, y1 - y0)
        c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3))
        d.line([(x0, y), (x1, y)], fill=c + (255,))


def save(im, name):
    small = im.resize((W, H), Image.LANCZOS)
    small.save(os.path.join(OUT, name + ".png"))


def bevel_box(d, box, fill_top, fill_bottom, light, shade, outline=DARK):
    x0, y0, x1, y1 = box
    d.rectangle(box, fill=outline + (255,))
    inner = [x0 + S, y0 + S, x1 - S, y1 - S]
    vgrad(d, inner, fill_top, fill_bottom)
    d.line([(inner[0], inner[1]), (inner[2], inner[1])], fill=light + (255,), width=S)
    d.line([(inner[0], inner[1]), (inner[0], inner[3])], fill=light + (255,), width=S)
    d.line([(inner[0], inner[3]), (inner[2], inner[3])], fill=shade + (255,), width=S)
    d.line([(inner[2], inner[1]), (inner[2], inner[3])], fill=shade + (255,), width=S)


def label_plate(d, cx, y, w, h):
    bevel_box(d, R(cx - w // 2, y, cx + w // 2, y + h), PAPER, PAPER_D, (240, 232, 224), (120, 110, 104))
    for k in range(2):
        d.line([((cx - w // 2 + 3) * S, (y + 3 + k * 2) * S), ((cx + w // 2 - 4 - k * 3) * S, (y + 3 + k * 2) * S)],
               fill=INK + (255,), width=S // 2 + 1)


def drawer(open_=False):
    im, d = canvas()
    # the cabinet: a dark wooden box seen a little from above
    d.polygon([(6 * S, 12 * S), (10 * S, 6 * S), (40 * S, 6 * S), (44 * S, 12 * S)], fill=(52, 44, 40, 255), outline=DARK + (255,))
    bevel_box(d, R(5, 12, 44, 40), (44, 37, 34), (30, 25, 23), (70, 60, 55), DARK)
    if not open_:
        # the drawer's front, flush, with a label and a handle
        bevel_box(d, R(8, 15, 41, 37), (62, 52, 47), (40, 33, 30), (88, 76, 70), DARK)
        label_plate(d, 24, 18, 14, 7)
        bevel_box(d, R(18, 28, 31, 32), METAL_L, METAL, (230, 222, 214), (70, 62, 58))
    else:
        # pulled out: the inside dark, papers and a red folder standing in it, the front lower
        d.rectangle(R(8, 14, 41, 22), fill=(14, 11, 10, 255))
        d.polygon([(12 * S, 22 * S), (14 * S, 9 * S), (27 * S, 9 * S), (27 * S, 22 * S)], fill=PAPER + (255,), outline=INK + (255,))
        d.polygon([(22 * S, 22 * S), (24 * S, 11 * S), (37 * S, 11 * S), (37 * S, 22 * S)], fill=SAFE + (255,), outline=DARK + (255,))
        d.rectangle(R(26, 9, 32, 12), fill=SAFE + (255,))
        bevel_box(d, R(6, 21, 43, 42), (70, 59, 53), (46, 38, 34), (96, 84, 76), DARK)
        label_plate(d, 24, 24, 14, 7)
        bevel_box(d, R(18, 34, 31, 38), METAL_L, METAL, (230, 222, 214), (70, 62, 58))
    return im


def disk():
    im, d = canvas()
    # a hard disk: graphite case seen from above, the front strip with a red light
    d.polygon([(5 * S, 16 * S), (11 * S, 9 * S), (43 * S, 9 * S), (43 * S, 16 * S)], fill=(74, 66, 63, 255), outline=DARK + (255,))
    bevel_box(d, R(4, 16, 44, 34), (58, 51, 49), (34, 30, 29), (96, 86, 82), DARK)
    for k in range(5):
        d.line([((9 + k * 3) * S, 21 * S), ((9 + k * 3) * S, 29 * S)], fill=(20, 17, 16, 255), width=S)
    d.ellipse(R(35, 23, 40, 28), fill=SAFE + (255,), outline=DARK + (255,))
    d.ellipse(R(36, 24, 38, 26), fill=EMBER + (255,))
    d.line([(26 * S, 25 * S), (32 * S, 25 * S)], fill=METAL + (255,), width=S)
    return im


def ram():
    im, d = canvas()
    # a memory module: dark board, black chips, gold contacts, a red light
    bevel_box(d, R(4, 12, 44, 30), (40, 34, 32), (26, 22, 21), (70, 60, 56), DARK)
    for k in range(4):
        x = 7 + k * 9
        bevel_box(d, R(x, 15, x + 7, 25), (24, 21, 20), (14, 12, 11), (60, 52, 50), DARK)
    for k in range(14):
        x = 6 + k * 2.7
        d.rectangle([x * S, 30 * S, (x + 1.6) * S, 35 * S], fill=(196, 154, 82, 255))
    d.ellipse(R(39, 13, 42, 16), fill=SAFE + (255,))
    return im


def tool():
    im, d = canvas()
    # a program: a little window, the lamp's red title bar, a dark screen with a prompt
    bevel_box(d, R(5, 7, 43, 38), (52, 46, 44), (36, 31, 30), (80, 70, 66), DARK)
    d.rectangle(R(7, 9, 41, 14), fill=LAMP + (255,))
    d.line([(7 * S, 14 * S), (41 * S, 14 * S)], fill=SAFE + (255,), width=S)
    d.rectangle(R(8, 10, 11, 13), fill=SAFE + (255,))
    d.rectangle(R(8, 16, 40, 36), fill=(10, 8, 8, 255))
    d.line([(11 * S, 20 * S), (15 * S, 23 * S), (11 * S, 26 * S)], fill=SAFE + (255,), width=S)
    d.line([(17 * S, 27 * S), (24 * S, 27 * S)], fill=PAPER + (255,), width=S)
    return im


def sheet(d, x0=12, y0=4, x1=36, y1=40, fold=7):
    d.polygon([(x0 * S, y0 * S), ((x1 - fold) * S, y0 * S), (x1 * S, (y0 + fold) * S), (x1 * S, y1 * S), (x0 * S, y1 * S)],
              fill=PAPER + (255,), outline=DARK + (255,))
    d.polygon([((x1 - fold) * S, y0 * S), ((x1 - fold) * S, (y0 + fold) * S), (x1 * S, (y0 + fold) * S)],
              fill=PAPER_D + (255,), outline=DARK + (255,))


def project():
    im, d = canvas()
    sheet(d)
    for k in range(6):
        d.line([(15 * S, (15 + k * 4) * S), ((33 - (k % 3) * 3) * S, (15 + k * 4) * S)], fill=(120, 110, 104, 255), width=S)
    return im


def text():
    im = project()
    d = ImageDraw.Draw(im)
    # a red pencil across the page
    d.line([(26 * S, 38 * S), (41 * S, 17 * S)], fill=SAFE + (255,), width=3 * S)
    d.line([(26 * S, 38 * S), (28 * S, 35 * S)], fill=PAPER_D + (255,), width=3 * S)
    return im


def picture():
    im, d = canvas()
    # a photographic print: a cream border, a red sunset over dark ground
    bevel_box(d, R(6, 7, 42, 37), PAPER, PAPER_D, (240, 232, 224), (120, 110, 104))
    vgrad(d, R(9, 10, 39, 34), (90, 30, 24), (30, 14, 12))
    d.ellipse(R(23, 14, 33, 24), fill=SAFE + (255,))
    d.rectangle(R(9, 27, 39, 34), fill=(18, 15, 14, 255))
    return im


def trashcan():
    im, d = canvas()
    # a wire basket with a red rim
    d.polygon([(9 * S, 11 * S), (39 * S, 11 * S), (35 * S, 41 * S), (13 * S, 41 * S)], fill=(30, 26, 25, 255), outline=DARK + (255,))
    for k in range(7):
        xt = 11 + k * 4.4
        xb = 14 + k * 3.4
        d.line([(xt * S, 12 * S), (xb * S, 40 * S)], fill=(84, 76, 72, 255), width=S)
    for y in (20, 29, 37):
        t = (y - 11) / 30
        d.line([((9 + 4 * t) * S, y * S), ((39 - 4 * t) * S, y * S)], fill=(84, 76, 72, 255), width=S)
    d.ellipse(R(7, 7, 41, 15), fill=SAFE + (255,), outline=DARK + (255,))
    d.ellipse(R(10, 9, 38, 13), fill=(30, 22, 20, 255))
    # crumpled paper inside
    d.polygon([(16 * S, 11 * S), (21 * S, 6 * S), (27 * S, 9 * S), (25 * S, 12 * S)], fill=PAPER + (255,), outline=DARK + (255,))
    return im


def music():
    im, d = canvas()
    # a record: black vinyl, a red label
    d.ellipse(R(6, 4, 42, 40), fill=(14, 12, 11, 255), outline=DARK + (255,))
    for r in (15, 12, 9):
        d.ellipse(R(24 - r, 22 - r, 24 + r, 22 + r), outline=(48, 42, 40, 255), width=S // 2 + 1)
    d.ellipse(R(18, 16, 30, 28), fill=SAFE + (255,))
    d.ellipse(R(23, 21, 25, 23), fill=DARK + (255,))
    return im


def archive():
    im, d = canvas()
    # a parcel tied with red string
    bevel_box(d, R(7, 12, 41, 38), (120, 96, 70), (86, 66, 48), (150, 124, 96), DARK)
    d.polygon([(7 * S, 12 * S), (12 * S, 6 * S), (36 * S, 6 * S), (41 * S, 12 * S)], fill=(140, 114, 86, 255), outline=DARK + (255,))
    d.line([(24 * S, 6 * S), (24 * S, 38 * S)], fill=SAFE + (255,), width=2 * S)
    d.line([(7 * S, 24 * S), (41 * S, 24 * S)], fill=SAFE + (255,), width=2 * S)
    return im


def main():
    os.makedirs(OUT, exist_ok=True)
    save(drawer(), "drawer")
    save(drawer(True), "drawer-open")
    for name, fn in (("disk", disk), ("ram", ram), ("tool", tool), ("project", project), ("text", text),
                     ("picture", picture), ("trashcan", trashcan), ("music", music), ("archive", archive)):
        save(fn(), name)
    print("ikony:", ", ".join(sorted(os.listdir(OUT))))


if __name__ == "__main__":
    sys.exit(main())
