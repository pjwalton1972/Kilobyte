# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Builds test.tap: an auto-running BASIC program.
import struct, sys
def num(n): return str(n).encode() + bytes([0x0E, 0, 0, n & 0xFF, n >> 8, 0])
BORDER, PAPER, CLS, PRINT, BEEP, INK = 0xE7, 0xDA, 0xFB, 0xF5, 0xD7, 0xD9
body = bytes([BORDER]) + num(1) + b':' + bytes([PAPER]) + num(6) + b':' + bytes([INK]) + num(1) + b':' + bytes([CLS]) + b':' \
     + bytes([PRINT]) + b'"HELLO FROM THE DUO"' + b':' + bytes([BEEP]) + num(1) + b',' + num(0) + b'\r'
line = struct.pack('>H', 10) + struct.pack('<H', len(body)) + body
def block(flag, data):
    b = bytes([flag]) + data
    cs = 0
    for x in b: cs ^= x
    b += bytes([cs])
    return struct.pack('<H', len(b)) + b
hdr = bytes([0]) + b'duotest   ' + struct.pack('<HHH', len(line), 10, len(line))
open(sys.argv[1], 'wb').write(block(0, hdr) + block(0xFF, line))
