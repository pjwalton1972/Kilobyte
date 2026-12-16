#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Checks on the built APKs that run the same on Linux and macOS runners.

  apkchecks.py manifest-has PERMISSION file.apk   (exit 1 if it isn't asked for)
  apkchecks.py manifest-lacks PERMISSION file.apk (exit 1 if it is)
  apkchecks.py aligned file.apk                   (every native library's LOAD segments on 16 KB)
"""
import struct
import sys
import zipfile


def manifest_has(perm, apk):
    data = zipfile.ZipFile(apk).read('AndroidManifest.xml')     # binary XML: strings in UTF-16LE
    return perm.encode('utf-16-le') in data


def aligned(apk):
    ok = True
    z = zipfile.ZipFile(apk)
    for n in z.namelist():
        if not (n.startswith('lib/') and n.endswith('.so')):
            continue
        d = z.read(n)
        if d[:4] != b'\x7fELF':
            continue
        is64, le = d[4] == 2, d[5] == 1
        e = '<' if le else '>'
        if is64:
            phoff, = struct.unpack_from(e + 'Q', d, 0x20)
            phentsize, phnum = struct.unpack_from(e + 'HH', d, 0x36)
        else:
            phoff, = struct.unpack_from(e + 'I', d, 0x1C)
            phentsize, phnum = struct.unpack_from(e + 'HH', d, 0x2A)
        for i in range(phnum):
            o = phoff + i * phentsize
            ptype, = struct.unpack_from(e + 'I', d, o)
            if ptype != 1:                                    # PT_LOAD
                continue
            align, = struct.unpack_from(e + ('Q' if is64 else 'I'), d, o + (0x30 if is64 else 0x1C))
            if align < 16384:
                print('%s: LOAD aligned to %d, not 16 KB' % (n, align))
                ok = False
    if ok:
        print('Native libraries are 16 KB aligned')
    return ok


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == 'manifest-has':
        sys.exit(0 if manifest_has(a[1], a[2]) else 1)
    if len(a) == 3 and a[0] == 'manifest-lacks':
        sys.exit(1 if manifest_has(a[1], a[2]) else 0)
    if len(a) == 2 and a[0] == 'aligned':
        sys.exit(0 if aligned(a[1]) else 1)
    sys.exit(__doc__)
