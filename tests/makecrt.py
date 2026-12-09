# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Builds small test cartridges: python3 makecrt.py outdir
import sys, struct, os
from asm6502 import assemble
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
def crt(name, ctype, exrom, game, chips):
    h = b'C64 CARTRIDGE   ' + struct.pack('>IHHBB', 0x40, 0x0100, ctype, exrom, game) + b'\0' * 6
    h += name.encode().ljust(32, b'\0')
    for bank, addr, data in chips:
        h += b'CHIP' + struct.pack('>IHHHH', 16 + len(data), 0, bank, addr, len(data)) + data
    open(os.path.join(out, name + '.crt'), 'wb').write(h)
def rom8k(code_org, code, extra=None):
    r = bytearray([0xFF]) * 0x2000
    c = assemble(code_org, code)
    r[code_org - 0x8000: code_org - 0x8000 + len(c)] = c
    for a, v in (extra or {}).items(): r[a - 0x8000] = v
    return r
HDR = {0x8000: 0x09, 0x8001: 0x80, 0x8002: 0x09, 0x8003: 0x80, 0x8004: 0xC3, 0x8005: 0xC2, 0x8006: 0xCD, 0x8007: 0x38, 0x8008: 0x30}
def withhdr(r):
    for a, v in HDR.items(): r[a - 0x8000] = v
    return bytes(r)
# 1. normal 8K: border green (5)
crt('normal8k', 0, 0, 1, [(0, 0x8000, withhdr(rom8k(0x8009, "SEI\nLDA #$05\nSTA $D020\nloop: JMP loop")))])
# 2. Ocean: switch to bank 1 and show its marker byte as the border colour (7 = yellow)
code = "SEI\nLDA #$01\nSTA $DE00\nLDA $8100\nSTA $D020\nloop: JMP loop"
b0 = rom8k(0x8009, code, {0x8100: 2}); b1 = rom8k(0x8009, code, {0x8100: 7})
crt('ocean', 5, 0, 1, [(0, 0x8000, withhdr(b0)), (1, 0x8000, withhdr(b1))])
# 3. C64GS: bank chosen by the address written (DE01 -> bank 1): border 7
code = "SEI\nSTA $DE01\nLDA $8100\nSTA $D020\nloop: JMP loop"
b0 = rom8k(0x8009, code, {0x8100: 2}); b1 = rom8k(0x8009, code, {0x8100: 7})
crt('c64gs', 15, 0, 1, [(0, 0x8000, withhdr(b0)), (1, 0x8000, withhdr(b1))])
# 4. Ultimax: code at $E000, reset vector in ROMH: border 6 (blue)
r = bytearray([0xFF]) * 0x2000
c = assemble(0xE000, "SEI\nLDA #$06\nSTA $D020\nloop: JMP loop"); r[0:len(c)] = c
r[0x1FFC] = 0x00; r[0x1FFD] = 0xE0
crt('ultimax', 0, 1, 0, [(0, 0xE000, bytes(r))])
# 5. 16K: code at $8000 reads the marker at $A000 (ROMH): border 4 (purple)
lo = rom8k(0x8009, "SEI\nLDA $A000\nSTA $D020\nloop: JMP loop")
hi = bytearray([0xFF]) * 0x2000; hi[0] = 4
crt('normal16k', 0, 0, 0, [(0, 0x8000, withhdr(lo) + bytes(hi))])
