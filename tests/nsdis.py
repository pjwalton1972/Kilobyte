# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# A small NS32016 disassembler for debugging: nsdis.py dump.bin base start [count]
import sys

COND = "EQ NE CS CC HI LS GT LE FS FC LO HS LT GE R N".split()
F1 = "BSR RET CXP RXP RETT RETI SAVE RESTORE ENTER EXIT NOP WAIT DIA FLAG SVC BPT".split()
F2 = "ADDQ CMPQ SPR S ACB MOVQ LPR ?".split()
F3 = {0: "CXPD", 2: "BICPSR", 4: "JUMP", 6: "BISPSR", 0xA: "ADJSP", 0xC: "JSR", 0xE: "CASE"}
F4 = {0: "ADD", 1: "CMP", 2: "BIC", 4: "ADDC", 5: "MOV", 6: "OR", 8: "SUB", 9: "ADDR", 0xA: "AND", 0xC: "SUBC", 0xD: "TBIT", 0xE: "XOR"}
F5 = {0: "MOVS", 1: "CMPS", 2: "SETCFG", 3: "SKPS"}
F6 = "ROT ASH CBIT CBITI ? LSH SBIT SBITI NEG NOT ? SUBP ABS COM IBIT ADDP".split()
F7 = "MOVM CMPM INSS EXTS MOVXBW MOVZBW MOVZ?D MOVX?D MUL MEI ? DEI QUO REM MOD DIV".split()
F8 = "EXT CVTP INS CHECK INDEX FFS MOVUS MOVSU".split()
F9 = "MOVif LFSR MOVLF MOVFL ROUND TRUNC SFSR FLOOR".split()
F11 = {0: "ADDf", 1: "MOVf", 2: "CMPf", 4: "SUBf", 5: "NEGf", 8: "DIVf", 0xC: "MULf", 0xD: "ABSf"}
SZ = {0: ("B", 1), 1: ("W", 2), 3: ("D", 4)}
REGS = {0: "UPSR", 8: "FP", 9: "SP", 10: "SB", 11: "USP", 12: "CFG", 13: "PSR", 14: "INTBASE", 15: "MOD"}

class D:
    def __init__(s, mem, base, pc): s.m, s.b, s.pc, s.start = mem, base, pc, pc
    def u8(s):
        v = s.m[s.pc - s.b]; s.pc += 1; return v
    def disp(s):
        b = s.u8()
        if not b & 0x80: return b - 128 if b & 0x40 else b
        if not b & 0x40:
            v = (b & 0x3F) << 8 | s.u8(); return v - 0x4000 if v & 0x2000 else v
        v = (b & 0x3F) << 24 | s.u8() << 16 | s.u8() << 8 | s.u8()
        return v - 0x40000000 if v & 0x20000000 else v
    def imm(s, n):
        v = 0
        for _ in range(n): v = v << 8 | s.u8()
        return v
    def gen(s, g, idx, n, f=False):
        if g < 8: return ("F%d" if f else "R%d") % g
        if g < 16: return "%d(R%d)" % (s.disp(), g - 8)
        if g in (16, 17, 18):
            d1 = s.disp(); d2 = s.disp(); return "%d(%d(%s))" % (d2, d1, ["FP", "SP", "SB"][g - 16])
        if g == 20: return "$%X" % s.imm(n)
        if g == 21: return "@%X" % (s.disp() & 0xFFFFFF)
        if g == 22:
            d1 = s.disp(); d2 = s.disp(); return "EXT(%d)+%d" % (d1, d2)
        if g == 23: return "TOS"
        if g in (24, 25, 26): return "%d(%s)" % (s.disp(), ["FP", "SP", "SB"][g - 24])
        if g == 27: return "*%+d [%X]" % ((lambda d: (d, s.start + d))(s.disp()))
        if g >= 28:
            b = s.gen(idx >> 3, 0, n); return "%s[R%d:%s]" % (b, idx & 7, "BWDQ"[g - 28])
        return "?"
    def two(s, g1, g2, n1, n2, f1=False, f2=False):
        i1 = s.u8() if g1 >= 28 else 0
        i2 = s.u8() if g2 >= 28 else 0
        return s.gen(g1, i1, n1, f1) + ", " + s.gen(g2, i2, n2, f2)
    def one(s, g, n, f=False):
        i = s.u8() if g >= 28 else 0
        return s.gen(g, i, n, f)
    def ins(s):
        b0 = s.u8()
        lo = b0 & 15
        if lo == 0xA:
            d = s.disp(); return "B%s %X" % (COND[b0 >> 4], s.start + d)
        if lo == 2:
            o = b0 >> 4; n = F1[o]
            if o in (0,): d = s.disp(); return "BSR %X" % (s.start + d)
            if o in (1, 2, 3, 4): return "%s %d" % (n, s.disp())
            if o in (6, 7, 9): return "%s [%s]" % (n, format(s.u8(), "08b"))
            if o == 8: m = s.u8(); return "ENTER [%s], %d" % (format(m, "08b"), s.disp())
            return n
        if lo in (0xC, 0xD, 0xF):
            w = b0 | s.u8() << 8; sz, n = SZ.get(w & 3, ("?", 4)); g = w >> 11
            if (b0 & 0x70) != 0x70:
                o = (w >> 4) & 7; q = (w >> 7) & 15; qs = q - 16 if q & 8 else q
                if o == 2: return "SPR%s %s, %s" % (sz, REGS.get(q, q), s.one(g, n))
                if o == 6: return "LPR%s %s, %s" % (sz, REGS.get(q, q), s.one(g, n))
                if o == 3: return "S%s%s %s" % (COND[q], sz, s.one(g, n))
                if o == 4: a = s.one(g, n); return "ACB%s %d, %s, %X" % (sz, qs, a, s.start + s.disp())
                return "%s%s %d, %s" % (F2[o], sz, qs, s.one(g, n))
            o = (w >> 7) & 15
            return "%s%s %s" % (F3.get(o, "?"), sz, s.one(g, n))
        if b0 & 3 != 2:
            w = b0 | s.u8() << 8; sz, n = SZ[w & 3]; o = (w >> 2) & 15
            return "%s%s %s" % (F4.get(o, "?"), sz, s.two(w >> 11, (w >> 6) & 31, n, n))
        if b0 in (0x0E, 0x4E, 0xCE, 0x2E, 0x6E, 0xAE, 0xEE, 0x3E, 0xBE):
            w = b0 | s.u8() << 8 | s.u8() << 16
            sz, n = SZ.get((w >> 8) & 3, ("?", 4)); g1 = (w >> 19) & 31; g2 = (w >> 14) & 31; o = (w >> 10) & 15
            if b0 == 0x0E:
                if o == 2: return "SETCFG %X" % ((w >> 15) & 15)
                return "%s%s%s%s%s" % (F5.get(o, "?"), "T" if w >> 15 & 1 else sz, " B" if w >> 16 & 1 else "", ["", " W", "", " U"][(w >> 17) & 3], "")
            if b0 == 0x4E:
                return "%s%s %s" % (F6[o], sz, s.two(g1, g2, 1 if o in (0, 1, 5) else n, n))
            if b0 == 0xCE:
                a = s.two(g1, g2, n, n)
                if o in (0, 1): return "%s%s %s, %d" % (F7[o], sz, a, s.disp())
                if o in (2, 3): c = s.u8(); return "%s%s %s, %d, %d" % (F7[o], sz, a, c >> 5, (c & 31) + 1)
                return "%s%s %s" % (F7[o].replace("?", sz), sz, a)
            if b0 in (0x2E, 0x6E, 0xAE, 0xEE):
                if w & 0x400: o = 6 if (w & 0x3CC0) == 0x0C80 else 7 if (w & 0x3CC0) == 0x1C80 else (5 if w & 0x40 else 4)
                else: o = (w >> 6) & 3
                r = (w >> 11) & 7
                a = s.two(g1, g2, n, n)
                if o in (0, 2): return "%s%s R%d, %s, %d" % (F8[o], sz, r, a, s.disp())
                return "%s%s R%d, %s" % (F8[o], sz, r, a)
            if b0 == 0x3E:
                o = (w >> 11) & 7; fl = "F" if w & 0x400 else "L"
                return "%s %s" % (F9[o].replace("f", fl), s.two(g1, g2, 4, 4))
            if b0 == 0xBE:
                fl = "F" if w & 0x100 else "L"; fn = 4 if fl == "F" else 8
                return "%s %s" % (F11.get(o, "?").replace("f", fl), s.two(g1, g2, fn, fn, True, True))
        return "??? %02X" % b0

if __name__ == "__main__":
    mem = open(sys.argv[1], "rb").read(); base = int(sys.argv[2], 16); pc = int(sys.argv[3], 16)
    count = int(sys.argv[4]) if len(sys.argv) > 4 else 30
    for _ in range(count):
        d = D(mem, base, pc)
        try: t = d.ins()
        except IndexError: break
        print("%06X  %-24s %s" % (pc, " ".join("%02X" % mem[a - base] for a in range(pc, d.pc))[:24], t))
        pc = d.pc
