# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# GCR-encodes a .D64 into .NIB and .G64 the way a 1541 writes a disk.
import struct, sys
ENC = [0x0A,0x0B,0x12,0x13,0x0E,0x0F,0x16,0x17,0x09,0x19,0x1A,0x1B,0x0D,0x1D,0x1E,0x15]
def spt(t): return 21 if t <= 17 else 19 if t <= 24 else 18 if t <= 30 else 17
def gcr(data):
    out = bytearray()
    for i in range(0, len(data), 4):
        bits = 0
        for b in data[i:i+4]: bits = (bits << 10) | (ENC[b >> 4] << 5) | ENC[b & 15]
        out += bits.to_bytes(5, 'big')
    return bytes(out)
d = open(sys.argv[1], 'rb').read()
id1, id2 = ord('K'), ord('D')
off = 0; tracks = []
for t in range(1, 36):
    tr = bytearray()
    for s in range(spt(t)):
        sec = d[(off + s) * 256:(off + s + 1) * 256]
        hdr = bytes([0x08, s ^ t ^ id2 ^ id1, s, t, id2, id1, 0x0F, 0x0F])
        chk = 0
        for b in sec: chk ^= b
        blk = bytes([0x07]) + sec + bytes([chk, 0, 0])
        tr += b'\xff' * 5 + gcr(hdr) + b'\x55' * 9 + b'\xff' * 5 + gcr(blk) + b'\x55' * 8
    off += spt(t)
    tracks.append(bytes(tr))
# NIB: 8192 bytes per track (track repeated to fill, as a real read covers >1 revolution)
nib = bytearray(256)
nib[0:13] = b'MNIB-1541-RAW'; nib[13] = 3
for i in range(35): nib[0x10 + i*2] = (i + 1) * 2; nib[0x11 + i*2] = 0
for tr in tracks:
    # start mid-track, like a real drive
    rot = tr[len(tr)//3:] + tr[:len(tr)//3]
    nib += (rot * 3)[:8192]
open(sys.argv[2], 'wb').write(nib)
# G64
n = 84; maxlen = 7928
g = bytearray(b'GCR-1541' + bytes([0, n]) + struct.pack('<H', maxlen))
table = len(g); g += bytes(n * 4) + bytes(n * 4)
for i, tr in enumerate(tracks):
    pos = len(g)
    struct.pack_into('<I', g, table + (i * 2) * 4, pos)
    g += struct.pack('<H', len(tr)) + tr.ljust(maxlen, b'\x55')
open(sys.argv[3], 'wb').write(g)
