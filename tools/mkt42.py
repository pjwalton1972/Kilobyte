#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Make a teletext broadcast (a T42 file) from pages, for the BBC's Teletext
Adapter in Kilobyte and RetroBeeb, or for the RetroBeeb Server to send.

  mkt42.py out.t42 [--cycle S] [--seconds N] page...

Each page is a .tti file (the format vbit2 and the teletext editors use:
PN,<page><subpage>  and  OL,<row>,<text>, with ESC+char for codes below 32)
or a plain text file, whose name says its page number (e.g. 100.txt): up to
24 lines of 40 characters, ~X for teletext code X (~A red text ... ~W white
graphics, see the table below).

The pages go round as a carousel, 16 packets to a TV field, once every S
seconds (8 by default), for at least N seconds (the file repeats when it
ends; one cycle by default).
"""
import os
import re
import sys

HAM = [0x15, 0x02, 0x49, 0x5E, 0x64, 0x73, 0x38, 0x2F, 0xD0, 0xC7, 0x8C, 0x9B, 0xA1, 0xB6, 0xFD, 0xEA]

# Plain text: ~ then a letter for a control code.
CODES = {'A': 1, 'B': 2, 'C': 3, 'D': 4, 'E': 5, 'F': 6, 'G': 7,           # alphanumeric red..white
         'H': 8, 'I': 9, 'L': 12, 'M': 13,                                  # flash, steady, normal, double height
         'Q': 17, 'R': 18, 'S': 19, 'T': 20, 'U': 21, 'V': 22, 'W': 23,     # graphics red..white
         'X': 24, 'Y': 25, 'Z': 26, '[': 28, ']': 29, '^': 30, '_': 31,     # conceal, contiguous, separated, black bg, new bg, hold, release
         '~': ord('~')}


def parity(c):
    c &= 0x7F
    return c | (0 if bin(c).count('1') & 1 else 0x80)


def mrag(mag, row):
    return [HAM[(mag & 7) | ((row & 1) << 3)], HAM[(row >> 1) & 15]]


def header(mag, page, sub, title):
    p = mrag(mag, 0)
    p += [HAM[page & 15], HAM[page >> 4], HAM[sub & 15], HAM[(sub >> 4) & 7], HAM[(sub >> 8) & 15], HAM[(sub >> 12) & 3],
          HAM[0], HAM[1]]                     # C7-C14: C11, magazines in serial (as Ceefax; ATS shows only magazine 1 without it), English
    text = title.ljust(32)[:32]
    return p + [parity(ord(c)) for c in text]


def row(mag, n, data):
    data = (list(data) + [32] * 40)[:40]
    return mrag(mag, n) + [parity(c) for c in data]


def read_tti(path):
    pages, cur = [], None
    with open(path, 'rb') as f:
        for raw in f.read().split(b'\n'):
            raw = raw.rstrip(b'\r')
            if raw.startswith(b'PN,'):
                n = raw[3:].decode('latin1').strip()
                cur = {'num': int(n[:3], 16), 'sub': int(n[3:5] or '0', 16), 'rows': {}}
                pages.append(cur)
            elif raw.startswith(b'OL,') and cur is not None:
                m = re.match(rb'OL,(\d+),(.*)', raw)
                if not m:
                    continue
                r, t, out, i = int(m.group(1)), m.group(2), [], 0
                while i < len(t):
                    c = t[i]
                    if c == 0x1B and i + 1 < len(t):
                        out.append(t[i + 1] - 0x40)
                        i += 2
                        continue
                    out.append(c & 0x7F if c < 0x80 else c - 0x80)
                    i += 1
                if 1 <= r <= 24:
                    cur['rows'][r] = out
    return pages


def read_text(path):
    num = int(re.match(r'(\d{3})', os.path.basename(path)).group(1), 16)
    rows = {}
    for n, line in enumerate(open(path, encoding='latin1').read().splitlines()[:24], 1):
        out, i = [], 0
        while i < len(line):
            if line[i] == '~' and i + 1 < len(line):
                out.append(CODES.get(line[i + 1].upper(), 32))
                i += 2
            else:
                out.append(ord(line[i]) & 0x7F)
                i += 1
        rows[n] = out
    return [{'num': num, 'sub': 0, 'rows': rows}]


def main():
    args = sys.argv[1:]
    seconds, cycle = 0, 8
    if '--cycle' in args:
        i = args.index('--cycle')
        cycle = float(args[i + 1])
        del args[i:i + 2]
    if '--seconds' in args:
        i = args.index('--seconds')
        seconds = float(args[i + 1])
        del args[i:i + 2]
    if len(args) < 2:
        sys.exit(__doc__)
    out, pages = args[0], []
    for p in args[1:]:
        pages += read_tti(p) if p.lower().endswith('.tti') else read_text(p)
    # Each page as a block of fields: its header ends its field (a decoder
    # files the rows that follow under the new page from the next field on,
    # the page erase interval), then its rows, then page FF in the same
    # magazine to end it. Lines with nothing on them are 42 zero bytes.
    blocks = []
    for pg in pages:
        mag = (pg['num'] >> 8) & 7
        seq = [header(mag, 0xFF, 0x3F7F, ' KILOBYTE')] + [None] * 15
        seq += [header(mag, pg['num'] & 0xFF, pg['sub'], ' KILOBYTE %03X ' % pg['num'])]
        seq += [None] * 15
        seq += [row(mag, r, pg['rows'][r]) for r in sorted(pg['rows'])]
        seq.append(header(mag, 0xFF, 0x3F7F, ' KILOBYTE'))
        seq += [None] * (-len(seq) % 16)
        blocks.append(seq)
    # Spread the pages over the cycle: a page that comes round too often
    # keeps refreshing the page number a viewer is typing.
    need = sum(len(b) for b in blocks) // 16
    per = max(1, int(cycle * 50) // len(blocks))
    seq = []
    for b in blocks:
        seq += b
        seq += [None] * 16 * max(0, per - len(b) // 16)
    fields = max(int(seconds * 50), len(seq) // 16)
    fields += -fields % (len(seq) // 16)            # whole cycles
    data = bytearray()
    for i in range(fields * 16):
        p = seq[i % len(seq)]
        data += bytes(p) if p else bytes(42)
    print('%d pages, %d fields with packets, %.1f s a cycle, %d fields' % (len(pages), need, len(seq) / 800, fields))
    open(out, 'wb').write(data)


if __name__ == '__main__':
    main()
