#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes an ADFS (old map) Winchester image with files in its root directory.
# Usage: mkadfshd.py out.hdf cylinders heads file[:load:exec] ...
# (sectors of 256 bytes, 33 per track, as Acorn's ACB-4000 discs)
import sys

def csum(sec):
    s = 255
    for i in range(254, -1, -1):
        if s > 255: s = (s & 255) + 1
        s += sec[i]
    return s & 255

def u3(b, o, v): b[o:o+3] = v.to_bytes(3, 'little')

def main():
    out, cyls, heads = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    total = cyls * heads * 33
    files = []
    for a in sys.argv[4:]:
        p = a.split(':'); path = p[0]
        data = open(path, 'rb').read()
        name = path.rsplit('/', 1)[-1][:10]
        if len(p) == 3: load, exe = int(p[1], 16), int(p[2], 16)
        elif data[:1] == b'\r': load, exe = 0xFFFF1900, 0xFFFF8023     # BASIC
        else: load = exe = 0xFFFF0000
        files.append((name, load, exe, data))
    files.sort(key=lambda f: f[0].upper())
    assert len(files) <= 47
    img = bytearray(total * 256)
    d = bytearray(0x500)
    d[0] = 0; d[1:5] = b'Hugo'
    sec = 7
    for n, (name, load, exe, data) in enumerate(files):
        e = 5 + n * 26
        nm = name.encode('latin-1')
        nb = bytearray(nm + (b'\r' if len(nm) < 10 else b''))
        nb += bytes(10 - len(nb))
        nb[0] |= 0x80; nb[1] |= 0x80                       # R and W
        d[e:e+10] = nb
        d[e+10:e+14] = load.to_bytes(4, 'little'); d[e+14:e+18] = exe.to_bytes(4, 'little')
        d[e+18:e+22] = len(data).to_bytes(4, 'little'); u3(d, e+22, sec); d[e+25] = 0
        img[sec*256:sec*256+len(data)] = data
        sec += (len(data) + 255) // 256
    d[0x4CB] = 0
    d[0x4CC:0x4D6] = b'$\r' + bytes(8); u3(d, 0x4D6, 2)
    d[0x4D9:0x4EC] = b'$\r' + bytes(17)
    d[0x4FA] = 0; d[0x4FB:0x4FF] = b'Hugo'
    img[0x200:0x700] = d
    s0 = bytearray(256); s1 = bytearray(256)
    u3(s0, 0, sec); u3(s1, 0, total - sec)
    u3(s0, 0xFC, total); s1[0xFE] = 3
    s1[0xFB] = 0x12; s1[0xFC] = 0x34
    s0[0xFF] = csum(s0); s1[0xFF] = csum(s1)
    img[0:256] = s0; img[256:512] = s1
    open(out, 'wb').write(img)
    print(f'{out}: {total} sectors, {len(files)} files, free from {sec}')

main()
