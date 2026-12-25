# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# The icons for Haiku, in its own vector format (HVIF): kilobyte.hvif.h and
# retrobeeb.hvif.h, hex for the resource files. The same shapes as the other
# systems' icons (macos/make-icon.py, products/retrobeeb/make-icon.py).
import os
HERE = os.path.dirname(os.path.abspath(__file__))

def coord(v):                       # on a 64 x 64 grid
    v = max(-32.0, min(95.0, v))
    if abs(v - round(v)) < 0.005: return bytes([int(round(v)) + 32])
    n = int(round((v + 128) * 102)) | 0x8000
    return bytes([n >> 8, n & 0xFF])

def outline(x0, y0, x1, y1, r=(0, 0, 0, 0)):       # corners: top left, top right, bottom right, bottom left
    k = 0.293                                      # a corner as three edges, near enough at these sizes
    p = []
    a, b, c, d = r
    p += [(x0, y0 + a), (x0 + a * k, y0 + a * k), (x0 + a, y0)] if a else [(x0, y0)]
    p += [(x1 - b, y0), (x1 - b * k, y0 + b * k), (x1, y0 + b)] if b else [(x1, y0)]
    p += [(x1, y1 - c), (x1 - c * k, y1 - c * k), (x1 - c, y1)] if c else [(x1, y1)]
    p += [(x0 + d, y1), (x0 + d * k, y1 - d * k), (x0, y1 - d)] if d else [(x0, y1)]
    return p

def hvif(shapes):                   # (outline, colour) from the back forwards
    colours, paths, runs = [], [], []
    for p, c in shapes:
        if c not in colours: colours.append(c)
        paths.append(p); i = colours.index(c)
        if runs and runs[-1][0] == i: runs[-1][1].append(len(paths) - 1)
        else: runs.append((i, [len(paths) - 1]))
    assert len(paths) < 256 and len(runs) < 256
    b = b"ncif" + bytes([len(colours)])
    for c in colours: b += bytes([3]) + bytes.fromhex(c[1:])
    b += bytes([len(paths)])
    for p in paths:
        b += bytes([0x02 | 0x08, len(p)])          # closed, all straight lines
        for x, y in p: b += coord(x) + coord(y)
    b += bytes([len(runs)])
    for i, ps in runs: b += bytes([10, i, len(ps)]) + bytes(ps) + bytes([0])
    return b

def write(name, shapes):
    b = hvif(shapes)
    with open(os.path.join(HERE, name + ".icon.txt"), "w") as f:
        for i in range(0, len(b), 32): f.write('\t$"%s"\n' % b[i:i + 32].hex().upper())
    print(name, len(b), "bytes")

def mapped(scale, cx, cy): return lambda x, y: (32 + (x - cx) * scale, 32 + (y - cy) * scale)

# Kilobyte: on Haiku icons stand free, so the clamshell without the square behind it
P = mapped(1.08, 54, 53.5); s = []
def R(x0, y0, x1, y1, c, r=(0, 0, 0, 0)):
    a, b = P(x0, y0), P(x1, y1); s.append((outline(*a, *b, tuple(v * 1.08 for v in r)), c))
R(30, 26, 78, 52, "#D0D4DE", (4, 4, 0, 0)); R(33, 29, 75, 49, "#0E1220")
R(26, 55, 82, 81, "#B8BCC8", (0, 0, 4, 4)); R(37, 58, 71, 74, "#0E1220")
for x, y, w, h in [(48, 31, 3, 16), (57, 31, 3, 3), (55, 34, 3, 3), (53, 37, 3, 3), (51, 39, 2, 2), (53, 40, 3, 3), (55, 43, 3, 2), (57, 45, 3, 2)]:
    R(x, y, x + w, y + h, "#FFD23F")
for row in (60, 65):
    for x in (39, 45, 51, 57, 63): R(x, row, x + 4, row + 3, "#4F8BFF")
R(42, 70, 66, 72, "#4F8BFF")
write("kilobyte", s)

# RetroBeeb: the BBC Micro itself
P = mapped(0.8, 54, 55); s = []
def Q(x0, y0, x1, y1, c, r=0):
    a, b = P(x0, y0), P(x1, y1); s.append((outline(*a, *b, (r * 0.8,) * 4), c))
Q(16, 28, 92, 82, "#B9AE93", 6); Q(17, 29, 91, 81, "#E9E0CB", 5.5); Q(22, 38, 86, 76, "#1A1716", 3.5)
for i in range(10): Q(25 + i * 5.9, 41, 29.9 + i * 5.9, 46, "#DA5A40")
for y, x0, n in [(49, 25, 10), (55, 27.9, 9), (61, 30.8, 8)]:
    for i in range(n): Q(x0 + i * 5.9, y, x0 + i * 5.9 + 4.9, y + 4.6, "#4A4340")
Q(37, 67, 71, 71.5, "#4A4340"); Q(22, 32.5, 26, 35, "#C8402A", 1)
write("retrobeeb", s)
