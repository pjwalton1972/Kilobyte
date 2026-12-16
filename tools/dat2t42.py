#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Turn BeebEm's teletext captures (txt0.dat ...: 860 bytes a TV field, the
teletext on lines 3-18 of 43 bytes) into T42 files for the Teletext Adapter
in Kilobyte and RetroBeeb.

  dat2t42.py txt0.dat [out.t42]
"""
import sys

if len(sys.argv) < 2:
    sys.exit(__doc__)
src = sys.argv[1]
out = sys.argv[2] if len(sys.argv) > 2 else src.rsplit('.', 1)[0] + '.t42'
d = open(src, 'rb').read()
fields = (len(d) // 860) & ~1
o = bytearray()
for f in range(fields):
    base = f * 860 + 3 * 43
    for i in range(16):
        line = d[base + i * 43: base + i * 43 + 42]
        o += line if line[0] else bytes(42)
open(out, 'wb').write(o)
print('%d fields (%.1f s) -> %s' % (fields, fields / 50, out))
