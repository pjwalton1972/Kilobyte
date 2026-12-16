#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes an ADFS (old map) Winchester image from a folder, directories and
# all, as Acorn's ACB-4000 discs: 256-byte sectors, 33 to a track. Files keep
# their load and execution addresses from ".inf" files beside them.
# Usage: mkadfstree.py out.hdf cylinders heads folder [boot-option]
#        mkadfstree.py out.adl L - folder [boot-option]   (a 640K ADFS L floppy)
import os, sys

def csum(sec):
    s = 255
    for i in range(254, -1, -1):
        if s > 255: s = (s & 255) + 1
        s += sec[i]
    return s & 255

def u3(b, o, v): b[o:o+3] = v.to_bytes(3, 'little')

def inf(path):
    try:
        w = open(path + '.inf').read().split()
        return int(w[1], 16), int(w[2], 16)
    except (OSError, IndexError, ValueError):
        return 0xFFFFFFFF, 0xFFFFFFFF

class Disc:
    def __init__(s, total):
        s.img = bytearray(total * 256); s.next = 2; s.total = total
    def alloc(s, n):
        a = s.next; s.next += n
        if s.next > s.total: sys.exit('disc full')
        return a
    def directory(s, folder, name, parent, at):
        names = sorted((n for n in os.listdir(folder) if not n.lower().endswith('.inf')), key=str.upper)
        if len(names) > 47: sys.exit(f'{folder}: more than 47 entries')
        d = bytearray(0x500)
        d[1:5] = b'Hugo'
        for n, nm in enumerate(names):
            p = os.path.join(folder, nm)
            e = 5 + n * 26
            enc = nm[:10].encode('latin-1')
            nb = bytearray(enc + (b'\r' if len(enc) < 10 else b'')); nb += bytes(10 - len(nb))
            if os.path.isdir(p):
                sec = s.alloc(5)
                nb[0] |= 0x80; nb[2] |= 0x80; nb[3] |= 0x80              # R, L, D
                load = exe = 0; length = 0x500
                s.directory(p, nm[:10], at, sec)
            else:
                data = open(p, 'rb').read()
                load, exe = inf(p)
                length = len(data)
                sec = s.alloc((length + 255) // 256)
                s.img[sec * 256:sec * 256 + length] = data
                nb[0] |= 0x80; nb[1] |= 0x80                              # R, W
            d[e:e+10] = nb
            d[e+10:e+14] = load.to_bytes(4, 'little'); d[e+14:e+18] = exe.to_bytes(4, 'little')
            d[e+18:e+22] = length.to_bytes(4, 'little'); u3(d, e+22, sec)
        enc = name.encode('latin-1')[:10]
        nb = bytearray(enc + (b'\r' if len(enc) < 10 else b'')); nb += bytes(10 - len(nb))
        d[0x4CC:0x4D6] = nb; u3(d, 0x4D6, parent)
        t = bytearray(enc + b'\r'); t += bytes(19 - len(t)); d[0x4D9:0x4EC] = t[:19]
        d[0x4FB:0x4FF] = b'Hugo'
        s.img[at * 256:at * 256 + 0x500] = d

def main():
    out, folder = sys.argv[1], sys.argv[4]
    boot = int(sys.argv[5]) if len(sys.argv) > 5 else 0
    total = 2560 if sys.argv[2] == 'L' else int(sys.argv[2]) * int(sys.argv[3]) * 33
    disc = Disc(total)
    root = disc.alloc(5)
    disc.directory(folder, '$', root, root)
    s0 = bytearray(256); s1 = bytearray(256)
    u3(s0, 0, disc.next); u3(s1, 0, total - disc.next)
    u3(s0, 0xFC, total); s1[0xFE] = 3
    s1[0xFB] = 0x12; s1[0xFC] = 0x34; s1[0xFD] = boot
    s0[0xFF] = csum(s0); s1[0xFF] = csum(s1)
    disc.img[0:256] = s0; disc.img[256:512] = s1
    img = disc.img
    if sys.argv[2] == 'L':
        # ADFS counts an L floppy's sectors along side 0 (tracks 0-79), then
        # side 1; an .adl file holds them track by track, both sides.
        img = bytearray(len(disc.img))
        for n in range(total):
            t, side, sec = (n // 16) % 80, n // 1280, n % 16
            p = ((t * 2 + side) * 16 + sec) * 256
            img[p:p + 256] = disc.img[n * 256:n * 256 + 256]
    open(out, 'wb').write(img)
    print(f'{out}: {total} sectors, used {disc.next}')

main()
