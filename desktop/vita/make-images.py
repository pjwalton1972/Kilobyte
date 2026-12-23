#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# The Vita's pictures of RetroBeeb: the bubble, and its LiveArea page (all of
# them 256-colour PNGs of an exact size, or the Vita won't install the .vpk).
#   python3 make-images.py
import os
from PIL import Image, ImageDraw, ImageFont
here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, "sce_sys")
icon = Image.open(os.path.join(here, "../products/retrobeeb/retrobeeb.png")).convert("RGBA")
font = lambda size: ImageFont.truetype(os.path.join(here, "../../site-retrobeeb/bedstead.otf"), size)
COLOURS = ["#ff0000", "#00ff00", "#ffff00", "#0000ff", "#ff00ff", "#00ffff", "#ffffff"]

def save(im, name):
    im.convert("RGB").quantize(256, dither=Image.Dither.NONE).save(os.path.join(out, name))

def put(im, size, x, y):
    i = icon.resize((size, size), Image.LANCZOS)
    im.paste(i, (x, y), i)

b = Image.new("RGB", (128, 128), "#000000")
put(b, 128, 0, 0)
save(b, "icon0.png")

bg = Image.new("RGB", (840, 500), "#000000")
d = ImageDraw.Draw(bg)
for i, c in enumerate(COLOURS):
    d.rectangle([i * 120, 484, i * 120 + 119, 499], fill=c)
d.text((40, 30), "RetroBeeb", font=font(80), fill="#ffff00")
d.text((42, 118), "The BBC Micro and Master", font=font(30), fill="#00ffff")
save(bg, "livearea/contents/bg.png")

st = Image.new("RGB", (280, 158), "#000000")
put(st, 110, 85, 8)
ImageDraw.Draw(st).text((140, 138), ">*RUN", font=font(24), fill="#ffffff", anchor="mm")
save(st, "livearea/contents/startup.png")
