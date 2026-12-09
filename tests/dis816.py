# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# dis816.py ROMFILE ADDR(hex, 24-bit, banks FC-FF) COUNT [m16] [x16]: 65816 disassembler for the IIGS ROM.
# Tracks REP/SEP to follow the M and X widths.
import sys
MN = ("BRK ORA COP ORA TSB ORA ASL ORA PHP ORA ASL PHD TSB ORA ASL ORA "
      "BPL ORA ORA ORA TRB ORA ASL ORA CLC ORA INC TCS TRB ORA ASL ORA "
      "JSR AND JSL AND BIT AND ROL AND PLP AND ROL PLD BIT AND ROL AND "
      "BMI AND AND AND BIT AND ROL AND SEC AND DEC TSC BIT AND ROL AND "
      "RTI EOR WDM EOR MVP EOR LSR EOR PHA EOR LSR PHK JMP EOR LSR EOR "
      "BVC EOR EOR EOR MVN EOR LSR EOR CLI EOR PHY TCD JML EOR LSR EOR "
      "RTS ADC PER ADC STZ ADC ROR ADC PLA ADC ROR RTL JMP ADC ROR ADC "
      "BVS ADC ADC ADC STZ ADC ROR ADC SEI ADC PLY TDC JMP ADC ROR ADC "
      "BRA STA BRL STA STY STA STX STA DEY BIT TXA PHB STY STA STX STA "
      "BCC STA STA STA STY STA STX STA TYA STA TXS TXY STZ STA STZ STA "
      "LDY LDA LDX LDA LDY LDA LDX LDA TAY LDA TAX PLB LDY LDA LDX LDA "
      "BCS LDA LDA LDA LDY LDA LDX LDA CLV LDA TSX TYX LDY LDA LDX LDA "
      "CPY CMP REP CMP CPY CMP DEC CMP INY CMP DEX WAI CPY CMP DEC CMP "
      "BNE CMP CMP CMP PEI CMP DEC CMP CLD CMP PHX STP JML CMP DEC CMP "
      "CPX SBC SEP SBC CPX SBC INC SBC INX SBC NOP XBA CPX SBC INC SBC "
      "BEQ SBC SBC SBC PEA SBC INC SBC SED SBC PLX XCE JSR SBC INC SBC").split()
# addressing modes per column pattern
def mode(op):
    special = {0x00:'imm8',0x02:'imm8',0x20:'abs',0x22:'long',0x40:'imp',0x42:'imm8',0x44:'mv',0x54:'mv',0x60:'imp',0x62:'rel16',
               0x80:'rel',0x82:'rel16',0xC2:'imm8',0xE2:'imm8',0xF4:'abs',0xD4:'dpind',0x4C:'abs',0x5C:'long',0x6C:'absind',
               0x7C:'absxind',0xDC:'abslind',0xFC:'absxind',0x6B:'imp',0x0B:'imp',0x2B:'imp',0x4B:'imp',0x8B:'imp',0xAB:'imp',
               0x14:'dp',0x1C:'abs',0x04:'dp',0x0C:'abs',0x64:'dp',0x74:'dpx',0x9C:'abs',0x9E:'absx',0x89:'immM',
               0x34:'dpx',0x3C:'absx',0x24:'dp',0x2C:'abs',0x96:'dpy',0xB6:'dpy',0xBE:'absy',0xA0:'immX',0xA2:'immX',0xC0:'immX',0xE0:'immX'}
    if op in special: return special[op]
    lo = op & 0x1F
    if op & 0x0F == 0x00 and (op >> 4) & 1: return 'rel'
    t = {0x01:'dpxind',0x03:'sr',0x05:'dp',0x07:'dpl',0x09:'immM',0x0D:'abs',0x0F:'long',0x11:'dpindy',0x12:'dpind',0x13:'sriy',
         0x15:'dpx',0x17:'dplindy',0x19:'absy',0x1D:'absx',0x1F:'longx',0x06:'dp',0x0E:'abs',0x16:'dpx',0x1E:'absx',
         0x04:'dp',0x0C:'abs',0x14:'dpx',0x1C:'absx'}
    return t.get(lo, 'imp')
rom = open(sys.argv[1], 'rb').read()
a = int(sys.argv[2], 16); n = int(sys.argv[3])
m16 = 'm16' in sys.argv[4:]; x16 = 'x16' in sys.argv[4:]
def rb(x): return rom[(x - 0xFC0000) & 0x3FFFF]
for _ in range(n):
    op = rb(a); md = mode(op); mn = MN[op]
    size = {'imp':1,'imm8':2,'immM':3 if m16 else 2,'immX':3 if x16 else 2,'dp':2,'dpx':2,'dpy':2,'dpind':2,'dpxind':2,'dpindy':2,
            'dpl':2,'dplindy':2,'sr':2,'sriy':2,'rel':2,'abs':3,'absx':3,'absy':3,'absind':3,'absxind':3,'abslind':3,'rel16':3,
            'mv':3,'long':4,'longx':4}[md]
    if mn in ('ASL','ROL','LSR','ROR','INC','DEC') and md == 'immM': md = 'imp'; size = 1
    b = [rb(a + i) for i in range(size)]
    v8 = b[1] if size > 1 else 0; v16 = (b[1] | b[2] << 8) if size > 2 else 0; v24 = v16 | (b[3] << 16 if size > 3 else 0)
    pc = a & 0xFFFF
    fmt = {'imp':'','imm8':'#$%02X'%v8,'immM':('#$%04X'%v16) if size==3 else '#$%02X'%v8,'immX':('#$%04X'%v16) if size==3 else '#$%02X'%v8,
           'dp':'$%02X'%v8,'dpx':'$%02X,X'%v8,'dpy':'$%02X,Y'%v8,'dpind':'($%02X)'%v8,'dpxind':'($%02X,X)'%v8,'dpindy':'($%02X),Y'%v8,
           'dpl':'[$%02X]'%v8,'dplindy':'[$%02X],Y'%v8,'sr':'$%02X,S'%v8,'sriy':'($%02X,S),Y'%v8,
           'rel':'$%04X'%((pc + 2 + (v8 - 256 if v8 > 127 else v8)) & 0xFFFF),'rel16':'$%04X'%((pc + 3 + (v16 - 65536 if v16 > 32767 else v16)) & 0xFFFF),
           'abs':'$%04X'%v16,'absx':'$%04X,X'%v16,'absy':'$%04X,Y'%v16,'absind':'($%04X)'%v16,'absxind':'($%04X,X)'%v16,'abslind':'[$%04X]'%v16,
           'mv':'$%02X,$%02X'%(b[1],b[2]) if size>2 else '','long':'$%06X'%v24,'longx':'$%06X,X'%v24}[md]
    if op == 0xC2:
        if v8 & 0x20: m16 = True
        if v8 & 0x10: x16 = True
    if op == 0xE2:
        if v8 & 0x20: m16 = False
        if v8 & 0x10: x16 = False
    print("%02X:%04X  %-12s %s %s" % (a >> 16, pc, ' '.join('%02X' % x for x in b), mn, fmt))
    a += size
