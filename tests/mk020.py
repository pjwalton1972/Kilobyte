# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Boot block that runs 68020 instructions and stores the registers after each at $70000.
import struct, sys, capstone
code = bytearray()
def w(*ws):
    for x in ws: code.extend(struct.pack('>H', x & 0xFFFF))
def l(x): code.extend(struct.pack('>I', x & 0xFFFFFFFF))
def movel_imm(x, dn): w(0x203C | dn << 9); l(x)          # move.l #x,dn
def store(dn): w(0x20C0 | dn)                              # move.l dn,(a0)+
def ccr(): w(0x42C1); w(0x30C1)                           # move ccr,d1 ; move.w d1,(a0)+
w(0x33FC, 0x7FFF); l(0xDFF09A)
w(0x41F9); l(0x70000)                                      # lea $70000,a0
w(0x47F9); l(0x71000)                                      # lea $71000,a3 (data table)
# data table at $71000: longs 0..15 = i*0x11111111 ^ 0x5A, and a pointer at +8
for i in range(16):
    w(0x23FC); l(0x71000 + 4 * ((i * 5 + 3) % 16)); l(0x71000 + 4 * i)   # move.l #ptr,abs.l (pointers into the table)
# 1 mulu.l 32
movel_imm(0x12345678, 0); movel_imm(0x9ABC, 1); w(0x4C01, 0x0000); store(0); ccr()
# 2 mulu.l 64 -> d2:d0
movel_imm(0x89ABCDEF, 0); movel_imm(0xFEDCBA98, 1); w(0x4C01, 0x0402); store(0); store(2)
# 3 muls.l 64
movel_imm(0x89ABCDEF, 0); movel_imm(0x00012345, 1); w(0x4C01, 0x0C02); store(0); store(2)
# 4 muls.l 32 overflow -> V
movel_imm(0x40000000, 0); movel_imm(4, 1); w(0x4C01, 0x0800); store(0); ccr()
# 5 divu.l #7,d0
movel_imm(1000000, 0); w(0x4C7C, 0x0000); l(7); store(0)
# 6 divsl.l #-3,d3:d2  (32-bit dividend in d2, remainder to d3)
movel_imm(-1000003 & 0xFFFFFFFF, 2); w(0x4C7C, 0x2803); l(-3 & 0xFFFFFFFF); store(2); store(3)
# 7 divu.l 64/32: d5:d4 / d1 -> quotient d4, remainder d5
movel_imm(0x00000003, 5); movel_imm(0x00000010, 4); movel_imm(0x10000, 1); w(0x4C41, 0x4405); store(4); store(5)
# 8 bfextu d4{4:12},d5
movel_imm(0x12345678, 4); w(0xE9C4, 0x510C); store(5); ccr()
# 9 bfexts d4{20:8},d5
movel_imm(0x123456F8, 4); w(0xEBC4, 0x5508); store(5)
# 10 bfins d6,(a3){12:16} then read back (a3)
movel_imm(0xABCD, 6); w(0xEFD3, 0x6310); w(0x2213); store(1)        # move.l (a3),d1
# 11 bfffo d4{0:32},d7
movel_imm(0x00012345, 4); w(0xEDC4, 0x7000); store(7)
# 12 bfchg d4{28:8} (wraps around)
movel_imm(0x0F0000F0, 4); w(0xEAC4, 0x0708); store(4)
# 13 extb.l
movel_imm(0x12345680, 0); w(0x49C0); store(0)
# 14 lea (a3,d1.l*4),a4 ; move.l a4,(a0)+
movel_imm(3, 1); w(0x49F3, 0x1C00); w(0x20CC)
# 15 move.l ([8,a3],d1.l*4,4),d2   (post-indexed)
movel_imm(0, 1); w(0x2433, 0x1D26, 8, 4); store(2)
# 16 move.l ([4,a3,d1.l*4],8),d2   (pre-indexed: iis=2 word od)
movel_imm(1, 1); w(0x2433, 0x1D22, 4, 8); store(2)
# 17 cas.l d0,d1,(a3): (a3) = d0 ? -> write d1
w(0x2013)                                                    # move.l (a3),d0
movel_imm(0x55AA55AA, 1); w(0x0ED3, 0x0040); ccr(); w(0x2413); store(2)   # move.l (a3),d2
# 18 cas.l miss
movel_imm(0x11111111, 0); w(0x0ED3, 0x0040); ccr(); store(0)
# 19 pack d0,d1,#$0000 ; unpk d1,d2,#$3030
movel_imm(0x00000304, 0); w(0x8340, 0x0000); store(1)
movel_imm(0x00000057, 1); w(0x8581, 0x3030); store(2)
# 20 cmp2.l bounds at $71080: (100,200) and (-5,5)
w(0x23FC); l(100); l(0x71080); w(0x23FC); l(200); l(0x71084)
w(0x23FC); l(-5 & 0xFFFFFFFF); l(0x71088); w(0x23FC); l(5); l(0x7108C)
w(0x4DF9); l(0x71080)                                        # lea $71080,a6
movel_imm(250, 5); w(0x04D6, 0x5000); ccr()                  # cmp2.l (a6),d5 -> C
movel_imm(150, 5); w(0x04D6, 0x5000); ccr()                  # -> in
movel_imm(200, 5); w(0x04D6, 0x5000); ccr()                  # -> in, Z
w(0x4DF9); l(0x71088)
movel_imm(-3 & 0xFFFFFFFF, 5); w(0x04D6, 0x5000); ccr()      # signed bounds -> in
movel_imm(7, 5); w(0x04D6, 0x5000); ccr()                    # -> out
# 22 bra.l forward
w(0x60FF); l(6); w(0x4E71, 0x4E71, 0x4E71); movel_imm(0xB0B0B0B0, 3); store(3)
# 23 lsl and scaled pc-relative: lea (pc,d1.w*8),a4 relative check: store a4 - pc
w(0x7000 | 7 << 9 | 0x5A)                                    # moveq #$5A,d7
w(0x4E71)
# 24 mulu.w still works
movel_imm(0xFFFF, 0); w(0xC0FC, 0xFFFF); store(0)
# 25 tst.l a3 / tst.w #imm (020)
w(0x4A8B); ccr(); w(0x4A7C, 0x8000); ccr()
# done marker
movel_imm(0xDEADBEEF, 0); store(0)
w(0x60FE)
while len(code) % 2: code.append(0)
bb = bytearray(1024)
bb[0:4] = b'DOS\x00'; bb[8:12] = struct.pack('>I', 880)
assert 12 + len(code) <= 1024, len(code)
bb[12:12 + len(code)] = code
s = 0
for i in range(256):
    s += struct.unpack('>I', bb[4*i:4*i+4])[0]
    if s > 0xFFFFFFFF: s = (s & 0xFFFFFFFF) + 1
bb[4:8] = struct.pack('>I', (~s) & 0xFFFFFFFF)
open(sys.argv[1], 'wb').write(bb + bytes(901120 - 1024))
if '-d' in sys.argv:
    md = capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_M68K_020 + capstone.CS_MODE_BIG_ENDIAN)
    for ins in md.disasm(bytes(code), 12): print("%04X %-8s %s" % (ins.address, ins.mnemonic, ins.op_str))
