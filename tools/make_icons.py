#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Draw the app's icons, metadata/icon{16,32,64}.png: a golden ankh on a
dark blue stone. Original art, nothing from the game."""
import os

from PIL import Image, ImageDraw

S = 1024


def disc(d, box, r, c):
    d.rounded_rectangle(box, r, fill=c)


def ankh(d, dx, dy, c, hole):
    d.ellipse((330 + dx, 110 + dy, 694 + dx, 560 + dy), fill=c)
    d.ellipse((436 + dx, 214 + dy, 588 + dx, 474 + dy), fill=hole)
    d.polygon([(470 + dx, 500 + dy), (554 + dx, 500 + dy), (584 + dx, 910 + dy), (440 + dx, 910 + dy)], fill=c)
    d.polygon([(210 + dx, 500 + dy), (512 + dx, 545 + dy), (814 + dx, 500 + dy), (814 + dx, 650 + dy),
               (512 + dx, 612 + dy), (210 + dx, 650 + dy)], fill=c)


im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
disc(d, (24, 24, 1000, 1000), 190, (18, 22, 52, 255))
disc(d, (64, 64, 960, 960), 160, (40, 52, 112, 255))
ankh(d, 22, 26, (14, 18, 44, 255), (40, 52, 112, 255))
ankh(d, 0, 0, (236, 184, 62, 255), (40, 52, 112, 255))
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "metadata")
for n in (16, 32, 64):
    im.resize((n, n), Image.LANCZOS).save(os.path.join(out, f"icon{n}.png"))
im.resize((256, 256), Image.LANCZOS).save(os.path.join(out, "../host/icon-look.png"))
