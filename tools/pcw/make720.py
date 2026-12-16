#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes a PCW 720K (CF2DD: 80 tracks, 2 sides, alternate sides) start-up disc
# from a 180K CP/M Plus start-up disc: the same files, and the boot sector's
# main loop swapped for one that reads both sides (boot720.asm).
# make720.py in180k.dsk boot720.bin out720.dsk [other.EMS]   (z80asm -o boot720.bin boot720.asm)
# The CP/M on the disc must know a 720K drive A (the 9512 releases do; CP/M
# Plus 1.5 for the 8256/8512 says "disk unsuitable").
import sys

def read_edsk(path):
    d = open(path, 'rb').read()
    ext = d[:8] == b'EXTENDED'
    nt, ns = d[48], d[49]
    pos, out = 256, {}
    for i in range(nt * ns):
        size = d[52 + i] * 256 if ext else d[50] | d[51] << 8
        if not size:
            continue
        t = d[pos:pos + size]
        n, p = t[21], 256
        for k in range(n):
            e = t[24 + k * 8:32 + k * 8]
            L = (e[6] | e[7] << 8) if ext else 128 << t[20]
            out[(t[16], t[17], e[2])] = t[p:p + L]
            p += L
        pos += size
    return out

def write_edsk(path, secs, tracks, sides):
    skew = [1, 6, 2, 7, 3, 8, 4, 9, 5]
    hdr = bytearray(256)
    hdr[:34] = b'EXTENDED CPC DSK File\r\nDisk-Info\r\n'
    hdr[34:48] = b'Kilobyte      '
    hdr[48], hdr[49] = tracks, sides
    body = bytearray()
    for c in range(tracks):
        for h in range(sides):
            t = bytearray(256)
            t[:12] = b'Track-Info\r\n'
            t[16], t[17], t[20], t[21], t[22], t[23] = c, h, 2, 9, 0x52, 0xE5
            for i, r in enumerate(skew):
                e = 24 + i * 8
                t[e:e + 4] = bytes([c, h, r, 2]); t[e + 6], t[e + 7] = 0, 2
                t += secs.get((c, h, r), bytes([0xE5]) * 512)
            hdr[52 + c * sides + h] = len(t) // 256
            body += t
    open(path, 'wb').write(hdr + body)

src = read_edsk(sys.argv[1])
boot = open(sys.argv[2], 'rb').read()

# ---- the 180K disc: 40 tracks, 1 side, 9 x 512, 1 reserved track, 1K blocks, 64 entries
def sec180(L):
    return src[(L // 9, 0, L % 9 + 1)]
def block180(b):
    return b''.join(sec180(9 + b * 2 + k) for k in range(2))
dirb = b''.join(sec180(9 + k) for k in range(4))
files = {}
for o in range(0, len(dirb), 32):
    e = dirb[o:o + 32]
    if e[0] > 15:
        continue
    key = (e[0], bytes(e[1:12]))
    files.setdefault(key, []).append(e)
out_files = []
for (user, name), exts in files.items():
    exts.sort(key=lambda e: e[12] + 32 * e[14])
    data = b''.join(block180(b) for e in exts for b in e[16:32] if b)
    last = exts[-1]
    recs = (last[12] + 32 * last[14]) * 128 + last[15]
    out_files.append((user, name, data[:recs * 128], recs))
plain = lambda n: bytes(x & 0x7F for x in n)
out_files.sort(key=lambda f: (plain(f[1])[8:] != b'EMS', plain(f[1])))   # the system file first
# optionally, another system file in place of the disc's own
if len(sys.argv) > 4:
    ems = open(sys.argv[4], 'rb').read()
    import os
    stem = os.path.splitext(os.path.basename(sys.argv[4]))[0].upper()[:8].ljust(8).encode()
    u, n, d, r = out_files[0]
    assert plain(n)[8:] == b'EMS'
    out_files[0] = (u, stem + b'EMS', ems, (len(ems) + 127) // 128)

# ---- the 720K disc: logical track t = cylinder t/2, side t&1; 1 reserved track,
# 2K blocks, 4 directory blocks (256 entries), 16-bit block numbers
def loc720(L):
    t, s = divmod(L, 9)
    return (t // 2, t & 1, s + 1)
secs = {}
def put(L, b):
    secs[loc720(L)] = bytes(b).ljust(512, b'\xE5')
dir720 = bytearray(b'\xE5' * 8192)
nexblk, slot = 4, 0
ems_start, ems_secs = None, 0
for user, name, data, recs in out_files:
    nblocks = (len(data) + 2047) // 2048
    blocks = list(range(nexblk, nexblk + nblocks))
    nexblk += nblocks
    for i, b in enumerate(blocks):
        chunk = data[i * 2048:(i + 1) * 2048]
        for k in range(4):
            put(9 + b * 4 + k, chunk[k * 512:(k + 1) * 512])
    if plain(name)[8:] == b'EMS':
        ems_start, ems_secs = 9 + blocks[0] * 4, (len(data) + 511) // 512
    nex = max(1, (recs + 127) // 128)
    for x in range(nex):
        e = bytearray(32)
        e[0] = user; e[1:12] = name
        e[12], e[14] = x % 32, x // 32
        e[15] = 128 if x < nex - 1 else recs - x * 128
        for i, b in enumerate(blocks[x * 8:(x + 1) * 8]):
            e[16 + i * 2], e[17 + i * 2] = b & 0xFF, b >> 8
        dir720[slot * 32:(slot + 1) * 32] = e
        slot += 1
assert nexblk <= 357 and slot <= 256
for k in range(16):
    put(9 + k, dir720[k * 512:(k + 1) * 512])

# ---- the boot sector: the 720K spec, the original routines, the new main loop
bs = bytearray(src[(0, 0, 1)])
bs[0:16] = bytes([0x03, 0x81, 0x50, 0x09, 0x02, 0x01, 0x04, 0x04, 0x2A, 0x52, 0, 0, 0, 0, 0, 0])
bs[0x10:0x10 + len(boot)] = boot
trk, sec = divmod(ems_start, 9)
bs[0x10 + 15], bs[0x10 + 16] = sec + 1, trk       # LD DE,trk*256+sec
assert ems_secs < 256
bs[0x4D] = ems_secs
bs[0x4E] = 0
bs[0x4E] = (0xFF - sum(bs)) & 0xFF
assert sum(bs) & 0xFF == 0xFF
secs[(0, 0, 1)] = bytes(bs)
write_edsk(sys.argv[3], secs, 80, 2)
print(f"{len(out_files)} files, {slot} entries, {nexblk} blocks used; system file at logical sector {ems_start}, {ems_secs} sectors")
