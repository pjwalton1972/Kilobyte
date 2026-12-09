# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Tiny C64 BASIC tokenizer for test programs: c64basic.py out.prg "10 ..." "20 ..."
import struct, sys
TOK = {'PRINT':0x99,'POKE':0x97,'FOR':0x81,'NEXT':0x82,'GOTO':0x89,'TO':0xA4,'=':0xB2,'+':0xAA,'IF':0x8B,'THEN':0xA7,'PEEK':0xC2,'AND':0xAF}
def tokenize(text):
    out = bytearray(); i = 0; q = False
    while i < len(text):
        if text[i] == '"': q = not q; out.append(ord('"')); i += 1; continue
        if not q:
            for k in sorted(TOK, key=len, reverse=True):
                if text.startswith(k, i): out.append(TOK[k]); i += len(k); break
            else: out.append(ord(text[i])); i += 1
        else: out.append(ord(text[i])); i += 1
    return bytes(out)
import os
addr = int(os.environ.get("ADDR", "0801"), 16); prog = bytearray()
lines = []
for l in sys.argv[2:]:
    n, rest = l.split(' ', 1)
    lines.append((int(n), tokenize(rest)))
for n, body in lines:
    nxt = addr + len(prog) + 4 + len(body) + 1
    prog += struct.pack('<HH', nxt, n) + body + b'\0'
prog += b'\0\0'
open(sys.argv[1], 'wb').write(struct.pack('<H', addr) + prog)
