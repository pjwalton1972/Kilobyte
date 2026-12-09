# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Builds test.d64: a disk named KILOBYTE TEST with one BASIC program "HELLO".
import struct, sys
def spt(t): return 21 if t <= 17 else 19 if t <= 24 else 18 if t <= 30 else 17
def off(t, s): return (sum(spt(x) for x in range(1, t)) + s) * 256
d = bytearray(174848)
prg = open(sys.argv[1], 'rb').read()
# BAM (18/0)
b = off(18, 0)
d[b:b+4] = bytes([18, 1, 0x41, 0])
for t in range(1, 36):
    n = spt(t); free = n
    bits = (1 << n) - 1
    if t == 18: free -= 2; bits &= ~3
    if t == 17: free -= 1; bits &= ~1
    d[b + 4*t: b + 4*t + 4] = bytes([free, bits & 0xFF, (bits >> 8) & 0xFF, (bits >> 16) & 0xFF])
name = b'KILOBYTE TEST'.ljust(16, b'\xa0')
d[b+0x90:b+0xA0] = name
d[b+0xA0:b+0xA2] = b'\xa0\xa0'
d[b+0xA2:b+0xA4] = b'KD'
d[b+0xA4] = 0xA0
d[b+0xA5:b+0xA7] = b'2A'
# directory (18/1)
s = off(18, 1)
d[s:s+2] = bytes([0, 0xFF])
e = s
d[e+2] = 0x82; d[e+3] = 17; d[e+4] = 0
d[e+5:e+21] = b'HELLO'.ljust(16, b'\xa0')
d[e+30] = 1
# file data at 17/0 (fits in one sector)
f = off(17, 0)
d[f] = 0; d[f+1] = len(prg) + 1
d[f+2:f+2+len(prg)] = prg
open('test.d64', 'wb').write(d)
