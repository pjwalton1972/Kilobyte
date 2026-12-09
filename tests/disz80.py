# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# disz80.py ROM START END [BASE]: a small Z80 disassembler (the x/y/z/p/q decoding scheme).
import sys
rom = open(sys.argv[1], 'rb').read()
start = int(sys.argv[2], 16); end = int(sys.argv[3], 16)
base = int(sys.argv[4], 16) if len(sys.argv) > 4 else 0
R = ['B', 'C', 'D', 'E', 'H', 'L', '(HL)', 'A']
RP = ['BC', 'DE', 'HL', 'SP']; RP2 = ['BC', 'DE', 'HL', 'AF']
CC = ['NZ', 'Z', 'NC', 'C', 'PO', 'PE', 'P', 'M']
ALU = ['ADD A,', 'ADC A,', 'SUB ', 'SBC A,', 'AND ', 'XOR ', 'OR ', 'CP ']
ROT = ['RLC', 'RRC', 'RL', 'RR', 'SLA', 'SRA', 'SLL', 'SRL']
IM = ['0', '0/1', '1', '2', '0', '0/1', '1', '2']
BLI = {(4, 0): 'LDI', (4, 1): 'CPI', (4, 2): 'INI', (4, 3): 'OUTI', (5, 0): 'LDD', (5, 1): 'CPD', (5, 2): 'IND', (5, 3): 'OUTD',
       (6, 0): 'LDIR', (6, 1): 'CPIR', (6, 2): 'INIR', (6, 3): 'OTIR', (7, 0): 'LDDR', (7, 1): 'CPDR', (7, 2): 'INDR', (7, 3): 'OTDR'}
def b(a): return rom[a - base] if 0 <= a - base < len(rom) else 0
def w(a): return b(a) | b(a + 1) << 8
def dis(a):
    pc = a; ix = None
    op = b(pc); pc += 1
    if op in (0xDD, 0xFD):
        ix = 'IX' if op == 0xDD else 'IY'; op = b(pc); pc += 1
    def reg(i, disp=None):
        if ix and i == 6: return '(%s%+d)' % (ix, disp)
        if ix and i in (4, 5) and disp is None: return ix + ('H' if i == 4 else 'L')
        return R[i]
    def rp(i): return ix if (ix and i == 2) else RP[i]
    if op == 0xCB:
        d = None
        if ix: d = b(pc) - 256 if b(pc) > 127 else b(pc); pc += 1
        op2 = b(pc); pc += 1
        x, y, z = op2 >> 6, (op2 >> 3) & 7, op2 & 7
        r = '(%s%+d)' % (ix, d) if ix else R[z]
        t = [ROT[y] + ' ' + r, 'BIT %d,%s' % (y, r), 'RES %d,%s' % (y, r), 'SET %d,%s' % (y, r)][x]
        return pc, t
    if op == 0xED:
        op2 = b(pc); pc += 1
        x, y, z = op2 >> 6, (op2 >> 3) & 7, op2 & 7; p, q = y >> 1, y & 1
        if x == 1:
            if z == 0: return pc, ('IN %s,(C)' % R[y]) if y != 6 else 'IN (C)'
            if z == 1: return pc, ('OUT (C),%s' % R[y]) if y != 6 else 'OUT (C),0'
            if z == 2: return pc, ('SBC HL,' if q == 0 else 'ADC HL,') + RP[p]
            if z == 3:
                n = w(pc); pc += 2
                return pc, ('LD (%04X),%s' % (n, RP[p])) if q == 0 else ('LD %s,(%04X)' % (RP[p], n))
            if z == 4: return pc, 'NEG'
            if z == 5: return pc, 'RETN' if y != 1 else 'RETI'
            if z == 6: return pc, 'IM ' + IM[y]
            return pc, ['LD I,A', 'LD R,A', 'LD A,I', 'LD A,R', 'RRD', 'RLD', 'NOP', 'NOP'][y]
        if x == 2 and z <= 3 and y >= 4: return pc, BLI[(y, z)]
        return pc, 'ED %02X?' % op2
    x, y, z = op >> 6, (op >> 3) & 7, op & 7; p, q = y >> 1, y & 1
    d = None
    def disp():
        nonlocal pc, d
        d = b(pc) - 256 if b(pc) > 127 else b(pc); pc += 1
    if x == 0:
        if z == 0:
            if y == 0: return pc, 'NOP'
            if y == 1: return pc, "EX AF,AF'"
            e = b(pc) - 256 if b(pc) > 127 else b(pc); pc += 1
            if y == 2: return pc, 'DJNZ %04X' % ((pc + e) & 0xFFFF)
            if y == 3: return pc, 'JR %04X' % ((pc + e) & 0xFFFF)
            return pc, 'JR %s,%04X' % (CC[y - 4], (pc + e) & 0xFFFF)
        if z == 1:
            if q == 0: n = w(pc); pc += 2; return pc, 'LD %s,%04X' % (rp(p), n)
            return pc, 'ADD %s,%s' % (ix or 'HL', rp(p))
        if z == 2:
            t = ['LD (BC),A', 'LD A,(BC)', 'LD (DE),A', 'LD A,(DE)']
            if p < 2: return pc, t[p * 2 + q]
            n = w(pc); pc += 2
            if p == 2: return pc, ('LD (%04X),%s' % (n, ix or 'HL')) if q == 0 else ('LD %s,(%04X)' % (ix or 'HL', n))
            return pc, ('LD (%04X),A' % n) if q == 0 else ('LD A,(%04X)' % n)
        if z == 3: return pc, ('INC ' if q == 0 else 'DEC ') + rp(p)
        if z in (4, 5, 6):
            if ix and y == 6: disp()
            r = reg(y, d)
            if z == 4: return pc, 'INC ' + r
            if z == 5: return pc, 'DEC ' + r
            n = b(pc); pc += 1; return pc, 'LD %s,%02X' % (r, n)
        return pc, ['RLCA', 'RRCA', 'RLA', 'RRA', 'DAA', 'CPL', 'SCF', 'CCF'][y]
    if x == 1:
        if op == 0x76: return pc, 'HALT'
        if ix and (y == 6 or z == 6):
            disp()
            return pc, 'LD %s,%s' % (reg(y, d) if y == 6 else R[y], reg(z, d) if z == 6 else R[z])
        return pc, 'LD %s,%s' % (reg(y), reg(z))
    if x == 2:
        if ix and z == 6: disp()
        return pc, ALU[y] + reg(z, d)
    if z == 0: return pc, 'RET ' + CC[y]
    if z == 1:
        if q == 0: return pc, 'POP ' + (ix if (ix and p == 2) else RP2[p])
        return pc, ['RET', 'EXX', 'JP (%s)' % (ix or 'HL'), 'LD SP,%s' % (ix or 'HL')][p]
    if z == 2: n = w(pc); pc += 2; return pc, 'JP %s,%04X' % (CC[y], n)
    if z == 3:
        if y == 0: n = w(pc); pc += 2; return pc, 'JP %04X' % n
        if y == 2: n = b(pc); pc += 1; return pc, 'OUT (%02X),A' % n
        if y == 3: n = b(pc); pc += 1; return pc, 'IN A,(%02X)' % n
        return pc, ['', '', '', '', 'EX (SP),%s' % (ix or 'HL'), 'EX DE,HL', 'DI', 'EI'][y]
    if z == 4: n = w(pc); pc += 2; return pc, 'CALL %s,%04X' % (CC[y], n)
    if z == 5:
        if q == 0: return pc, 'PUSH ' + (ix if (ix and p == 2) else RP2[p])
        n = w(pc); pc += 2; return pc, 'CALL %04X' % n
    if z == 6: n = b(pc); pc += 1; return pc, ALU[y] + '%02X' % n
    return pc, 'RST %02X' % (y * 8)
a = start
while a < end:
    na, t = dis(a)
    print('%04X  %-12s %s' % (a, ' '.join('%02X' % b(k) for k in range(a, na)), t))
    a = na
