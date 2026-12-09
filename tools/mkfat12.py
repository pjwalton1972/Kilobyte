#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Make a 360K FAT12 floppy image: mkfat12.py out.img bootsector.bin [label] file... (FILE or NAME=path)."""
import sys, struct, os

def make(out, boot, files, label=b"NO NAME    "):
    secs, spc, res, nfat, rootn, spf, spt, heads = 720, 2, 1, 2, 112, 2, 9, 2
    img = bytearray(secs * 512)
    bs = bytearray(open(boot, 'rb').read())
    assert len(bs) == 512 and bs[510:] == b'\x55\xaa'
    bpb = struct.pack('<HBHBHHBHHHII', 512, spc, res, nfat, rootn, secs, 0xFD, spf, spt, heads, 0, 0)
    bs[3:11] = b'FreeDOS '
    bs[11:11 + len(bpb)] = bpb
    bs[36] = 0; bs[38] = 0x29; bs[39:43] = b'\x4b\x44\x55\x4f'
    bs[43:54] = label.ljust(11)[:11]; bs[54:62] = b'FAT12   '
    img[0:512] = bs
    fat = [0xFFD, 0xFFF] + [0] * (2 + (secs // spc))
    rootsec = res + nfat * spf
    datasec = rootsec + rootn * 32 // 512
    nclus = (secs - datasec) // spc
    nxt = 2
    entries = []
    for name, path in files:
        data = open(path, 'rb').read()
        base, _, ext = name.upper().partition('.')
        n = max(1, (len(data) + spc * 512 - 1) // (spc * 512)) if data else 0
        first = nxt if n else 0
        for i in range(n):
            c = nxt + i
            fat[c] = c + 1 if i < n - 1 else 0xFFF
            off = (datasec + (c - 2) * spc) * 512
            chunk = data[i * spc * 512:(i + 1) * spc * 512]
            img[off:off + len(chunk)] = chunk
        nxt += n
        assert nxt - 2 <= nclus, "disk full"
        attr = 0x06 if base in ('KERNEL',) else 0x20
        entries.append(struct.pack('<8s3sB10sHHHI', base.encode().ljust(8), ext.encode().ljust(3), attr, b'\0' * 10,
                                   0, (2026 - 1980) << 9 | 12 << 5 | 7, first, len(data)))
    vol = struct.pack('<8s3sB10sHHHI', label[:8].ljust(8), label[8:11].ljust(3), 0x08, b'\0' * 10, 0, (46 << 9) | (12 << 5) | 7, 0, 0)
    root = b''.join([vol] + entries)
    img[rootsec * 512:rootsec * 512 + len(root)] = root
    fb = bytearray(spf * 512)
    for i in range(0, len(fat) - 1, 2):
        a, b = fat[i], fat[i + 1]
        j = i * 3 // 2
        if j + 2 < len(fb): fb[j:j + 3] = bytes([a & 0xFF, (a >> 8) | ((b & 0xF) << 4), b >> 4])
    for k in range(nfat):
        img[(res + k * spf) * 512:(res + (k + 1) * spf) * 512] = fb
    open(out, 'wb').write(img)

if __name__ == '__main__':
    out, boot, label = sys.argv[1], sys.argv[2], sys.argv[3].encode()
    files = []
    for a in sys.argv[4:]:
        name, _, path = a.partition('=') if '=' in a else (os.path.basename(a), '', a)
        files.append((name, path))
    make(out, boot, files, label)
