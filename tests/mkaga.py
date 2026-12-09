# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Builds an ADF whose boot block draws a 256-colour AGA screen (8 planes, FMODE 3)
# straight on the hardware. Hand-encoded 68000 code, checked with capstone.
import struct, sys
code = bytearray()
labels = {}; fix = []
def w(*ws):
    for x in ws: code.extend(struct.pack('>H', x & 0xFFFF))
def l(x): code.extend(struct.pack('>I', x & 0xFFFFFFFF))
def label(n): labels[n] = len(code)
def bne(n): w(0x6600); fix.append((len(code) - 1, n, len(code)))   # Bcc.B, patched later
def bra(n): w(0x6000); fix.append((len(code) - 1, n, len(code)))
# move.w #imm,abs.l = 33FC imm addr
def movew_imm_abs(imm, addr): w(0x33FC, imm); l(addr)
movew_imm_abs(0x7FFF, 0xDFF09A)
movew_imm_abs(0x7FFF, 0xDFF096)
w(0x41F9); l(0x40000)              # lea $40000,a0
w(0x7E00)                           # moveq #0,d7
label('plane')
w(0x7C00)                           # moveq #0,d6
label('row')
w(0x2006)                           # move.l d6,d0
w(0x80FC, 25)                       # divu #25,d0
w(0xC0FC, 40)                       # mulu #40,d0
w(0x7800)                           # moveq #0,d4
label('col')
w(0x3200)                           # move.w d0,d1
w(0xD244)                           # add.w d4,d1
w(0x0F01)                           # btst d7,d1
w(0x56C2)                           # sne d2
w(0x10C2)                           # move.b d2,(a0)+
w(0x5244)                           # addq.w #1,d4
w(0xB87C, 40)                       # cmp.w #40,d4
bne('col')
w(0x5246)                           # addq.w #1,d6
w(0xBC7C, 200)                      # cmp.w #200,d6
bne('row')
w(0x5247)                           # addq.w #1,d7
w(0xBE7C, 8)                        # cmp.w #8,d7
bne('plane')
# copper list at $60000
w(0x43F9); l(0x60000)               # lea $60000,a1
w(0x45FA); hdrfix = len(code); w(0)  # lea header(pc),a2
w(0x7000 | 0)                       # moveq #n-1,d0 (patched)
moveq_at = len(code) - 2
label('copy')
w(0x22DA)                           # move.l (a2)+,(a1)+
w(0x51C8); dbf_at = len(code); w(0)  # dbf d0,copy
code[dbf_at:dbf_at+2] = struct.pack('>h', labels['copy'] - dbf_at)
w(0x7E00)                           # moveq #0,d7
label('pal')
w(0x3207)                           # move.w d7,d1
w(0x0241, 31)                       # andi.w #31,d1
bne('nobank')
w(0x32FC, 0x0106)                   # move.w #$0106,(a1)+
w(0x3207)                           # move.w d7,d1
w(0xE149)                           # lsl.w #8,d1
w(0x0041, 0x0C00)                   # ori.w #$0C00,d1
w(0x32C1)                           # move.w d1,(a1)+
label('nobank')
w(0x3207)                           # move.w d7,d1
w(0x0241, 31)                       # andi.w #31,d1
w(0xD241)                           # add.w d1,d1
w(0x0641, 0x0180)                   # addi.w #$0180,d1
w(0x32C1)                           # move.w d1,(a1)+
w(0x3407)                           # move.w d7,d2
w(0xE84A)                           # lsr.w #4,d2
w(0x3602)                           # move.w d2,d3
w(0xE14B)                           # lsl.w #8,d3
w(0x3207)                           # move.w d7,d1
w(0x0241, 15)                       # andi.w #15,d1
w(0xE949)                           # lsl.w #4,d1
w(0x8641)                           # or.w d1,d3
w(0x720F)                           # moveq #15,d1
w(0x9242)                           # sub.w d2,d1
w(0x8641)                           # or.w d1,d3
w(0x32C3)                           # move.w d3,(a1)+
w(0x5247)                           # addq.w #1,d7
w(0xBE7C, 256)                      # cmp.w #256,d7
bne('pal')
w(0x22FC); l(0xFFFFFFFE)            # move.l #$FFFFFFFE,(a1)+
w(0x23FC); l(0x60000); l(0xDFF080)  # move.l #$60000,$dff080
w(0x33C0); l(0xDFF088)              # move.w d0,$dff088
movew_imm_abs(0x8380, 0xDFF096)     # DMA: master, bitplanes, copper
label('loop')
bra('loop')
while len(code) % 4: w(0x4E71)
hdr = len(code)
fm = int(sys.argv[2], 0) if len(sys.argv) > 2 else 3
ddfstop = {0: 0xD0, 1: 0xC8, 2: 0xC8, 3: 0xB8}[fm]
moves = [(0x1FC, fm), (0x100, 0x0211), (0x102, 0), (0x104, 0x0224), (0x106, 0x0C00), (0x10C, 0x0011),
         (0x108, 0), (0x10A, 0), (0x08E, 0x2C81), (0x090, 0xF4C1), (0x092, 0x38), (0x094, ddfstop)]
for p in range(8):
    a = 0x40000 + p * 8000
    moves += [(0xE0 + 4 * p, a >> 16), (0xE2 + 4 * p, a & 0xFFFF)]
for r, v in moves: w(r, v)
n = len(moves)
code[moveq_at:moveq_at+2] = struct.pack('>H', 0x7000 | (n - 1))
code[hdrfix:hdrfix+2] = struct.pack('>h', hdr - hdrfix)
for at, name, after in fix:
    d = labels[name] - after
    assert -128 <= d < 0 or 0 < d < 128, (name, d)
    code[at] = d & 0xFF
bb = bytearray(1024)
bb[0:4] = b'DOS\x00'; bb[8:12] = struct.pack('>I', 880)
bb[12:12 + len(code)] = code
s = 0
for i in range(256):
    s += struct.unpack('>I', bb[4*i:4*i+4])[0]
    if s > 0xFFFFFFFF: s = (s & 0xFFFFFFFF) + 1
bb[4:8] = struct.pack('>I', (~s) & 0xFFFFFFFF)
adf = bb + bytes(901120 - 1024)
open(sys.argv[1], 'wb').write(adf)
if '-d' in sys.argv:
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_M68K_000 + capstone.CS_MODE_BIG_ENDIAN)
    for ins in md.disasm(bytes(code[:hdr]), 12): print("%04X %-8s %s" % (ins.address, ins.mnemonic, ins.op_str))
