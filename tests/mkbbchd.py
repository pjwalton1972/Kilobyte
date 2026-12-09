# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# mkbbchd.py FILE MB: a blank old-map ADFS Winchester image (as the app makes them).
import sys
mb = int(sys.argv[2]); secs = mb * 4096 // 132 * 132
d = bytearray(7 * 256)
def put3(o, v): d[o:o+3] = bytes([v & 255, (v >> 8) & 255, (v >> 16) & 255])
def adfs_sum(o):
    t = 255
    for i in range(254, -1, -1):
        if t > 255: t = (t + 1) & 255
        t += d[o + i]
    return t & 255
put3(0, 7); put3(0xFC, secs); put3(256, secs - 7)
d[256+0xFB] = 0x42; d[256+0xFC] = 0x13; d[256+0xFE] = 3
d[0xFF] = adfs_sum(0); d[256+0xFF] = adfs_sum(256)
r = 512
d[r] = 1; d[r+1:r+5] = b"Hugo"
d[r+0x4CC:r+0x4CC+10] = b"$" + b"\r" * 9
put3(r+0x4D6, 2)
d[r+0x4D9:r+0x4D9+19] = b"$" + b"\r" * 18
d[r+0x4FA] = 1; d[r+0x4FB:r+0x4FF] = b"Hugo"
with open(sys.argv[1], "wb") as f:
    f.write(d); f.truncate(secs * 256)
