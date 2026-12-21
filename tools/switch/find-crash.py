#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Names the functions on an Atmosphere crash screen, whose addresses are of a
# program loaded who knows where: finds the load address at which every
# return address follows a call.
#   find-crash.py RetroBeeb.elf PC LR RETURN...     (hex; a|b for a digit that can't be read)
import struct, subprocess, sys
elf = sys.argv[1]
want = [[int(x, 16) for x in a.split('|')] for a in sys.argv[2:]]
d = open(elf, 'rb').read()
shoff, = struct.unpack_from('<Q', d, 40)
phoff, = struct.unpack_from('<Q', d, 32)
phn, = struct.unpack_from('<H', d, 56)
off, va, size = next((o, v, s) for o, v, s in (struct.unpack_from('<4xI QQQQ', d, phoff + i * 56)[1:3] + (struct.unpack_from('<Q', d, phoff + i * 56 + 32)[0],)
                     for i in range(phn) if struct.unpack_from('<II', d, phoff + i * 56) == (1, 5)))
text = d[off:off + size]
def call(at):       # a bl or blr there?
    if at < va or at + 4 > va + size: return False
    w, = struct.unpack_from('<I', text, at - va)
    return w >> 26 == 0x25 or w & 0xFFFFFC1F == 0xD63F0000
rets = want[1:]
best = []
for first in rets[-1]:
    for page in range(va & ~0xFFF, va + size, 0x1000):
        base = (first & ~0xFFF) - page
        n = sum(any(call(a - base - 4) for a in r) for r in rets)
        best.append((n, base))
best.sort(reverse=True)
print('code is', hex(va), hex(size), '; matches:', [(n, hex(b)) for n, b in best[:4]], 'of', len(rets))
base = best[0][1]
for name, alts in zip(['PC', 'LR'] + ['BT%d' % i for i in range(99)], want):
    for a in alts:
        o = a - base - (0 if name == 'PC' else 4)
        if name != 'PC' and len(alts) > 1 and not call(o): continue
        print(name, hex(a - base), subprocess.run(['/opt/devkitpro/devkitA64/bin/aarch64-none-elf-addr2line', '-fCe', elf, hex(o)], capture_output=True, text=True).stdout.replace('\n', '  '))
