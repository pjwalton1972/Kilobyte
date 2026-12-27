#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Makes our own CP/M discs: Digital Research's CP/M 2.2 (dri/, see
COPYING.txt) with a BIOS of our own for each computer.

  mkdisc.py bbcz80 OUT.dsd        the BBC Micro's Z80 Second Processor
  mkdisc.py cpc OUT.dsk           the Amstrad CPC (464 with a disc drive, 664, 6128)
  mkdisc.py pcw OUT.dsk           the Amstrad PCW8256 and PCW8512
  mkdisc.py plus3 OUT.dsk         the Sinclair Spectrum +3
  mkdisc.py altair OUT.dsk        the MITS Altair 8800 and IMSAI 8080
  mkdisc.py kaypro OUT.imd        the Kaypro II
  mkdisc.py osborne1 OUT.imd      the Osborne 1
  mkdisc.py sorcerer OUT.dsk      the Exidy Sorcerer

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


def directory(files, block, entries, extents, wide, reserved=0):
    """The directory and the files' blocks, from the first after it."""
    d, data, n = bytearray(b'\xe5' * (entries * 32)), bytearray(), 0
    first = reserved or (entries * 32 + block - 1) // block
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


def narrow(ccp):
    """On about 50 columns the CCP's DIR has room for two names a line, not four."""
    at = ccp.index(b'\xe6\x03\xf5')
    assert ccp.find(b'\xe6\x03\xf5', at + 1) < 0
    return ccp[:at + 1] + b'\x01' + ccp[at + 2:]


def plus3():
    return amstrad('plus3.asm', 3, narrow(system(0xDC00)))


def altair():
    import re
    source = open(os.path.join(here, 'altair.asm')).read()
    assert not re.search(r'^[^;\n]*\b(jr|djnz|ldir|lddr|exx|bit|res|set|sbc hl|ix|iy|neg|im|srl|sla|rl|rr|cpir)\b', source, re.M), "a Z80's instruction in an 8080's BIOS"
    image = assemble('altair.asm')
    boot, bios = image[:128], image[128:]
    length = bios.index(b'press a key\0') + 12
    assert 128 + 0x1600 + length <= 0x2000
    system_ = boot + system(0xDC00) + bios[:length]
    # The PROM's order on the system tracks: the even sectors, then the odd ones
    logical = [b'\xe5' * 128] * (77 * 32)
    for i, at in enumerate(range(0, len(system_), 128)):
        t, s = divmod(i, 32)
        logical[t * 32 + (s * 2 if s < 16 else s * 2 - 31)] = system_[at:at + 128].ljust(128, b'\0')
    data = directory([(n, dri(n)) for n in FILES], 2048, 64, 1, False)
    skew = [1, 9, 17, 25, 3, 11, 19, 27, 5, 13, 21, 29, 7, 15, 23, 31, 2, 10, 18, 26, 4, 12, 20, 28, 6, 14, 22, 30, 8, 16, 24, 32]
    for i, at in enumerate(range(0, len(data), 128)):
        t, s = divmod(i, 32)
        logical[(t + 2) * 32 + skew[s] - 1] = data[at:at + 128].ljust(128, b'\0')
    disc = bytearray(77 * 32 * 137)
    for t in range(77):
        for s in range(32):
            body = logical[t * 32 + s]
            if t < 6:
                at = (t * 32 + s) * 137
                x = bytes([0x80 | t, 0, 0x20]) + body + bytes([255, sum(body) & 255])
            else:
                at = (t * 32 + s * 17 % 32) * 137
                x = bytes([0x80 | t, s, 1, 0, (sum(body) + 1) & 255, 0, 0]) + body + b'\xff'
            disc[at:at + len(x)] = x
    return bytes(disc)


def imd(tracks, mode, ids, size, data):
    """An ImageDisk file: single sided, TRACKS of the sectors IDS, from DATA."""
    out = bytearray(b'IMD 1.18: 01/01/2026 00:00:00\r\nKilobyte\x1a')
    code = {128: 0, 256: 1, 512: 2, 1024: 3}[size]
    for t in range(tracks):
        out += bytes([mode, t, 0, len(ids), code]) + bytes(ids)
        for i in range(len(ids)):
            at = (t * len(ids) + i) * size
            body = data[at:at + size].ljust(size, b'\xe5')
            out += bytes([2, body[0]]) if body == body[:1] * size else b'\x01' + body
    return bytes(out)


def kaypro():
    image = assemble('kaypro.asm')
    record, bios = image[:128], image[128:]
    bios = bios[:bios.index(b'press a key\0') + 12]
    whole = record + system(0xE200) + bios.ljust(0x400, b'\0')
    assert len(whole) == 53 * 128
    # The directory is blocks 0 and 1, the system's end blocks 2 and 3
    data = bytearray(directory([(n, dri(n)) for n in FILES], 1024, 64, 1, False, 4))
    data[2048:4096] = whole[5120:].ljust(2048, b'\xe5')
    return imd(40, 5, range(10), 512, whole[:5120] + data)


def osborne1():
    bios = assemble('osborne1.asm')
    bios = bios[:bios.index(b'press a key\0') + 12]
    assert len(bios) <= 0x800
    data = directory([(n, dri(n)) for n in FILES] + [('width.com', assemble('width.asm'))], 1024, 64, 1, False)
    return imd(40, 5, range(1, 6), 1024, (narrow(system(0xCC00)) + bios).ljust(3 * 5120, b'\xe5') + data)


def sorcerer():
    image = assemble('sorcerer.asm')
    boot, bios = image[:256], image[256:]
    bios = bios[:bios.index(b'press a key\0') + 12]
    whole = boot + system(0x9A00) + bios
    assert len(whole) <= 8192, len(whole)
    data = whole.ljust(8192, b'\0') + directory([(n, dri(n)) for n in FILES], 2048, 128, 1, False)
    disc = bytearray()
    for t in range(77):
        for s in range(16):
            at = (t * 16 + s * 13 % 16) * 256           # every fifth sector is the next (5 x 13 is 65)
            body = bytes([t, s]) + bytes(10) + data[at:at + 256].ljust(256, b'\xe5')
            total = 0
            for b in body:
                total = (total & 255) + (total >> 8) + b
            disc += b'\xff' + body + bytes([total & 255])
    return bytes(disc)


if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] not in ('bbcz80', 'cpc', 'pcw', 'plus3', 'altair', 'kaypro', 'osborne1', 'sorcerer'):
        sys.exit(__doc__)
    open(sys.argv[2], 'wb').write(globals()[sys.argv[1]]())
