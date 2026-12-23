# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# bootfd.py bootsector.bin out.img sectors: a floppy whose other sectors hold their own numbers.
import struct, sys
boot = open(sys.argv[1], "rb").read()
n = int(sys.argv[3])
out = bytearray(boot)
for i in range(len(boot) // 512, n):
    out += struct.pack("<H", i & 0xFFFF) + bytes(510)
open(sys.argv[2], "wb").write(out)
