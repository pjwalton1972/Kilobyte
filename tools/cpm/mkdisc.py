#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Makes our own CP/M discs: Digital Research's CP/M 2.2 (dri/, see
COPYING.txt) with a BIOS of our own for each computer.

  mkdisc.py bbcz80 OUT.dsd        the BBC Micro's Z80 Second Processor
  mkdisc.py cpc OUT.dsk           the Amstrad CPC (464 with a disc drive, 664, 6128)
  mkdisc.py pcw OUT.dsk           the Amstrad PCW8256 and PCW8512
  mkdisc.py plus3 OUT.dsk         the Sinclair Spectrum +3

Needs z80asm (apt install z80asm)."""
import os, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
FILES = ['asm.com', 'ddt.com', 'dump.com', 'ed.com', 'load.com', 'pip.com', 'stat.com', 'submit.com', 'xsub.com', 'dump.asm']


def dri(name):
    return open(os.path.join(here, 'dri', name), 'rb').read()


def system(base):
    """The CCP and BDOS for a CCP at BASE, relocated as MOVCPM does it: a bit
    for each byte says which are the high halves of addresses."""
    m, size = dri('movcpm.com'), 0x1600
    out = bytearray(m[0x900:0x900 + size])
    for i in range(size):
        if m[0x2220 + i // 8] >> (7 - i % 8) & 1:
            out[i] = (out[i] + (base >> 8)) & 255
    # Digital Research's Application Note 1, for BIOSes that block and deblock
    at = 0xE6D2 - 0xD400
    assert out[at:at + 3] == b'\x0d\x0d\xc2'
    out[at:at + 5] = b'\x00\x00\x21\x00\x00'
    return bytes(out)


def assemble(name):
    with tempfile.TemporaryDirectory() as t:
        o = os.path.join(t, 'o')
        subprocess.run(['z80asm', '-o', o, name], check=True, cwd=here)
        return open(o, 'rb').read()


def directory(files, block, entries, extents, wide):
    """The directory and the files' blocks, from the first after it."""
    d, data, n = bytearray(b'\xe5' * (entries * 32)), bytearray(), 0
    first = (entries * 32 + block - 1) // block
    nxt = first
    for name, body in files:
        body += b'\x1a' * (-len(body) % 128)
        base, ext = name.upper().split('.')
        blocks = -(-len(body) // block)
        assert blocks <= (8 if wide else 16) and len(body) <= 16384 * extents   # (one entry each will do)
        recs = len(body) // 128
        ex = (recs - 1) // 128
        e = bytearray(32)
        e[1:12] = (base.ljust(8) + ext.ljust(3)).encode()
        e[12], e[15] = ex, recs - ex * 128
        for i in range(blocks):
            if wide: e[16 + i * 2], e[17 + i * 2] = nxt & 255, nxt >> 8
            else: e[16 + i] = nxt
            nxt += 1
        d[n * 32:n * 32 + 32] = e
        n += 1
        data += body.ljust(blocks * block, b'\x00')
    return bytes(d).ljust(first * block, b'\xe5') + bytes(data)


def bbcz80():
    bios = assemble('bbcz80.asm')
    code = bios[:2016]
    assert not any(bios[2016:]), 'the BIOS is too long for its place on the disc'
    code = code.ljust(2016, b'\x00')
    ccp = system(0xD400)
    # The first two sectors are a DFS catalogue too: one locked file over the
    # system tracks, so that the BBC's own *CAT makes sense of the disc.
    s0 = b'CP/M 2.2' + b'CPMDISC' + bytes([ord('$') | 0x80])
    s1 = b'    ' + bytes([0, 8, 3, 0x20]) + bytes([0, 0xD4, 0, 0, 0, 0x1E, 0x30, 2])
    disc = bytearray(b'\xe5' * 409600)

    def put(track, sector, body):
        cyl, side = (track, 0) if track < 80 else (159 - track, 1)
        at = ((cyl * 2 + side) * 10 + sector) * 256
        disc[at:at + len(body)] = body
    boot = s0 + code[:240] + s1 + code[240:]
    put(0, 0, boot + ccp[:512])
    put(1, 0, ccp[512:512 + 2560])
    put(2, 0, ccp[3072:])
    skew = [0, 1, 4, 5, 8, 9, 2, 3, 6, 7]
    body = directory([(f, dri(f)) for f in FILES], 2048, 128, 2, False)
    for i in range(0, len(body), 256):
        put(3 + i // 2560, skew[i // 256 % 10], body[i:i + 256])
    return bytes(disc)


def dsk(tracks, sides, ids, size, body):
    """A .DSK image: BODY's sectors in order of track, side and IDS; laid round
    each track alternately, as Amstrad's formatting has them."""
    n = len(ids)
    out = bytearray(b'MV - CPCEMU Disk-File\r\nDisk-Info\r\n'.ljust(34, b'\x00') + b'Kilobyte'.ljust(14, b'\x00'))
    tsize = 256 + n * size
    out += bytes([tracks, sides, tsize & 255, tsize >> 8])
    out = out.ljust(256, b'\x00')
    order = [0] * n
    for i in range(n):
        order[(i * 2) % n if n % 2 else (i * 2) % n + (i * 2) // n] = i
    for t in range(tracks):
        for h in range(sides):
            th = bytearray(b'Track-Info\r\n'.ljust(16, b'\x00') + bytes([t, h, 0, 0, size >> 8, n, 0x4E, 0xE5]))
            for i in order:
                th += bytes([t, h, ids[i], size >> 8, 0, 0, 0, 0])
            out += th.ljust(256, b'\x00')
            at = (t * sides + h) * n * size
            for i in order:
                out += body[at + i * size:at + i * size + size]
    return bytes(out)


def cpc():
    # Amstrad's system format: sectors 41h to 49h, the first two tracks the
    # system's: the boot sector in 41h, the CCP and BDOS from 48h on.
    boot = assemble('cpc.asm')
    assert len(boot) <= 512
    ccp = system(0x9700)
    body = bytearray(b'\xe5' * (40 * 9 * 512))
    body[0:512] = boot.ljust(512, b'\x00')
    body[7 * 512:7 * 512 + len(ccp)] = ccp
    d = directory([(f, dri(f)) for f in FILES], 1024, 64, 1, False)
    body[18 * 512:18 * 512 + len(d)] = d
    return dsk(40, 1, range(0x41, 0x4A), 512, body)


def amstrad(source, checksum, ccp):
    # Three system tracks: the boot sector, 18 sectors of the console's bank
    # (its program, then the CCP and BDOS's copy), and 6 of BIOS; as pcw.asm
    # and plus3.asm have them.
    image = assemble(source)
    boot, bank, bios = bytearray(image[:512]), image[512:512 + 0xE00], image[512 + 0xE00:]
    assert not any(bios[6 * 512:]), 'the BIOS is too long for its sectors'
    assert len(bank) == 0xE00
    boot[15] = (checksum - sum(boot)) & 255          # each computer only starts a sector that adds up to its own number
    body = bytearray(b'\xe5' * (40 * 9 * 512))
    head = bytes(boot) + bank + ccp + bios[:6 * 512].ljust(6 * 512, b'\x00')
    assert len(head) == 25 * 512
    body[0:len(head)] = head
    d = directory([(f, dri(f)) for f in FILES], 1024, 64, 1, False)
    body[27 * 512:27 * 512 + len(d)] = d
    return dsk(40, 1, range(1, 10), 512, body)


def pcw():
    return amstrad('pcw.asm', 0xFF, system(0xDC00))


def plus3():
    # On 51 columns, the CCP's DIR has room for two names a line, not four
    ccp = system(0xDC00)
    at = ccp.index(b'\xe6\x03\xf5')
    assert ccp.find(b'\xe6\x03\xf5', at + 1) < 0
    return amstrad('plus3.asm', 3, ccp[:at + 1] + b'\x01' + ccp[at + 2:])


if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] not in ('bbcz80', 'cpc', 'pcw', 'plus3'):
        sys.exit(__doc__)
    open(sys.argv[2], 'wb').write(globals()[sys.argv[1]]())
