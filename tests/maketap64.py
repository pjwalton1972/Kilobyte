# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Encodes a .PRG as a C64 KERNAL-format .TAP (header + data, each recorded twice).
import struct, sys
S, M, L = 0x30, 0x42, 0x56
def byte_pulses(b):
    out = [L, M]                                   # new-data marker
    ones = 0
    for i in range(8):
        bit = (b >> i) & 1; ones += bit
        out += [M, S] if bit else [S, M]
    parity = 1 ^ (ones & 1)
    out += [M, S] if parity else [S, M]
    return out
def block(data, pilot, countdown):
    out = [S] * pilot
    for c in countdown: out += byte_pulses(c)
    chk = 0
    for b in data: out += byte_pulses(b); chk ^= b
    out += byte_pulses(chk)
    out += [L, S]                                  # end-of-data marker
    return out
def record(data, first_pilot):
    p = block(data, first_pilot, range(0x89, 0x80, -1))
    p += [S] * 0x4F
    p += block(data, 0x4F, range(0x09, 0x00, -1))
    p += [S] * 0x4E
    return p
prg = open(sys.argv[1], 'rb').read()
start = prg[0] | prg[1] << 8; body = prg[2:]; end = start + len(body)
name = sys.argv[3].encode().ljust(16, b' ')
hdr = bytes([1]) + struct.pack('<HH', start, end) + name
hdr = hdr.ljust(192, b' ')
pulses = record(hdr, 0x6A00)
pulses += [0] * 0                                    # (no silence needed between)
pulses += record(body, 0x1A00)
data = bytes(pulses)
open(sys.argv[2], 'wb').write(b'C64-TAPE-RAW' + bytes([1, 0, 0, 0]) + struct.pack('<I', len(data)) + data)
