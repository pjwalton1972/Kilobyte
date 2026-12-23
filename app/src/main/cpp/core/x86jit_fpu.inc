// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Part of class JitCore (x86jit.cpp): the FPU's common instructions on
// registers holding plain doubles. Anything unusual (another kind of value, a
// result that isn't an ordinary number, an empty or full stack) gives the
// instruction to the interpreter.

    int fphys(int i) const { return (curTop + i) & 7; }
    int32_t fst(int p) const { return off(c.x87.st[p]); }
    int32_t ftag(int p) const { return off(c.x87.tag[p]); }
    void needPlain(int p) {              // register p is there, and a plain double
        if (fk[p] == FK_PLAIN) return;
        a.cbrb(AsmHost::NE, ftag(p), 0, bail()); 
    }
    void needEmpty(int p) { if (fk[p] != FK_EMPTY) a.tbrb(false, ftag(p), X87State::EMPTY, bail()); }
    void setPlain(int p, int x) { a.fst(fst(p), x); if (fk[p] != FK_PLAIN) { a.stb(ftag(p), 0); fk[p] = FK_PLAIN; } }
    void fpop() { int p = fphys(0); a.stb(ftag(p), X87State::EMPTY); fk[p] = FK_EMPTY; curTop = (curTop + 1) & 7; }

    // Eight guest bytes at T0 to x
    void gload8(int x) {
        Label& miss = label(); Label& back = label(); Label& bl = bail();
        a.probe(8, tlbOff(), 0, JitState::TLB_BITS, miss);
        a.fhload(8, x);
        a.bind(back);
        later.push_back([this, x, &miss, &back, &bl] {
            a.bind(miss); a.callAbs(stLoad8); a.cbri(AsmHost::NE, T2, 0, bl); a.fld(x, off(js.tmp)); a.jmp(back);
        });
    }
    // To l unless x is normal or zero.
    void normalOrZero(int x, Label& bl) {
        Label& odd = label(); Label& back = label();
        a.fnormal(x, odd); a.bind(back);
        later.push_back([this, x, &odd, &back, &bl] { a.bind(odd); a.fzero(x, back); a.jmp(bl); });
    }
    // A memory operand as a double in x (T0-T3 used, x3 too)
    void fmemLoad(const Insn& i, int x, bool isInt) {
        addr(i);
        if (i.sz == 8) { gload8(x); normalOrZero(x, bail()); return; }
        if (isInt) { gload(i.sz, T3); if (i.sz == 2) a.sxth(T3, T3); a.ficvt(x, T3); return; }
        gload(4, T3);
        Label& ok = label(); Label& bl = bail();
        // exponent 1 to 254, or a zero
        a.shri(T1, T3, 23); a.andi(T1, T1, 0xFF); a.subi(T1, T1, 1); a.cbri(AsmHost::ULT, T1, 0xFE, ok);
        a.shli(T1, T3, 1); a.cbri(AsmHost::NE, T1, 0, bl);
        a.bind(ok);
        a.fputs(x, T3); a.fcvtsd(x, x);
    }

    // x0 = x0 op x1 (x87 numbering: 0 add 1 mul 4 sub 5 subr 6 div 7 divr), the result in x2
    void farith(int op) {
        Label& bl = bail();
        switch (op) {
        case 0: a.farith(0, 2, 0, 1); break;
        case 1: a.farith(1, 2, 0, 1); break;
        case 4: a.farith(2, 2, 0, 1); break;
        case 5: a.farith(2, 2, 1, 0); break;
        case 6: a.farith(3, 2, 0, 1); break;
        default: a.farith(3, 2, 1, 0); break;
        }
        Label& odd = label(); Label& back = label();
        round24(odd);
        a.bind(back);
        later.push_back([this, op, &odd, &back, &bl] {
            // an exact zero is fine: from a sum, or from a zero operand
            a.bind(odd);
            Label& z = label();
            a.fzero(2, z); a.jmp(bl); a.bind(z);
            if (op == 0 || op == 4 || op == 5) { a.jmp(back); return; }
            if (op == 1 || op == 6) a.fzero(0, back);
            if (op == 1 || op == 7) a.fzero(1, back);
            a.jmp(bl);
        });
    }
    // The result in x2 rounded as the precision control says; to odd if it isn't
    // a normal number (for 24 bits, one inside a single's range: the FPU keeps
    // the wide exponent, which only the interpreter does).
    void round24(Label& odd) {
        if (fpFast != 2) { a.fnormal(2, odd); return; }
        a.fcvtds(3, 2); a.fgets(T0, 3);
        a.shri(T0, T0, 23); a.andi(T0, T0, 0xFF); a.subi(T0, T0, 1); a.cbri(AsmHost::UGE, T0, 0xFE, odd);
        a.fcvtsd(2, 3);
    }
    int fpFast = 0;

    // Compare x0 with x1: C0, C2, C3
    void fcompare() {
        a.fcmpset(0, 1, T0, T1, bail());
        a.shli(T0, T0, 24); a.shli(T1, T1, 30); a.or_(T0, T0, T1);               // sw is the top half of the word at cw
        a.ld32(T1, off(c.x87.cw)); a.andi(T1, T1, ~0x47000000u); a.or_(T1, T1, T0); a.st32(off(c.x87.cw), T1);
    }
    void statusWord(Reg d) { a.ld32(d, off(c.x87.cw)); a.shri(d, d, 16); a.andi(d, d, 0xC7FF); if (curTop) a.ori(d, d, uint32_t(curTop) << 11); }

    void genFpu(const Insn& i) {
        fpFast = int((gMode >> M_FAST) & 3);
        const int r = i.freg, rm = i.frm, top = fphys(0);
        if (i.fmem) {
            switch (i.fop) {
            case 0xD8: case 0xDC: case 0xDA: case 0xDE: {
                needPlain(top);
                fmemLoad(i, 1, i.fop == 0xDA || i.fop == 0xDE);
                a.fld(0, fst(top));
                if (r == 2 || r == 3) { fcompare(); fk[top] = FK_PLAIN; if (r == 3) fpop(); return; }
                farith(r); setPlain(top, 2); return;
            }
            }
            // loads
            if (i.src == O_MEM) {
                const int np = (curTop + 7) & 7;
                needEmpty(np);
                fmemLoad(i, 0, i.fop == 0xDB || i.fop == 0xDF);
                curTop = np; fk[np] = FK_NONE; setPlain(np, 0); return;
            }
            // FNSTCW, FNSTSW
            if (r == 7) { if (i.fop == 0xD9) { a.ld32(T3, off(c.x87.cw)); } else statusWord(T3); addr(i); gstore(2, T3); return; }
            needPlain(top);
            if (i.fop == 0xD9) {         // single
                a.fld(0, fst(top)); a.fcvtds(1, 0); a.fgets(T3, 1);
                Label& ok = label(); Label& bl = bail();
                a.shri(T1, T3, 23); a.andi(T1, T1, 0xFF); a.subi(T1, T1, 1); a.cbri(AsmHost::ULT, T1, 0xFE, ok);
                a.fzero(0, ok); a.jmp(bl);                                       // zero only from zero
                a.bind(ok);
                addr(i); gstore(4, T3);
            } else if (i.fop == 0xDD) {
                addr(i); probeW(8); a.fld(0, fst(top)); a.fhstore(8, 0);
            } else {                     // FIST
                a.fld(0, fst(top)); a.ftoi(T3, 0, fpFast == 3, bail());
                if (i.sz == 2) { a.sxth(T2, T3); a.cbr(AsmHost::NE, T2, T3, bail()); }
                addr(i); gstore(i.sz, T3);
            }
            fk[top] = FK_PLAIN;
            if (r == 3) fpop();
            return;
        }
        const int q = fphys(rm);
        switch (i.fop) {
        case 0xD8:
            needPlain(top); if (q != top) needPlain(q);
            a.fld(0, fst(top)); a.fld(1, fst(q));
            if (r == 2 || r == 3) { fcompare(); fk[top] = fk[q] = FK_PLAIN; if (r == 3) fpop(); return; }
            farith(r); fk[q] = FK_PLAIN; setPlain(top, 2); return;
        case 0xDC: case 0xDE:
            needPlain(top); if (q != top) needPlain(q);
            if (i.fop == 0xDE && r == 3) { a.fld(0, fst(top)); a.fld(1, fst(q)); fcompare(); fpop(); fpop(); return; }
            // ST(i) = ST(i) op ST(0): 4 is FSUBR here and 5 FSUB, as 6 and 7
            a.fld(0, fst(q)); a.fld(1, fst(top));
            farith(r < 4 ? r : r ^ 1); fk[top] = FK_PLAIN; setPlain(q, 2);
            if (i.fop == 0xDE) fpop();
            return;
        case 0xDA: { const int o = fphys(1); needPlain(top); needPlain(o); a.fld(0, fst(top)); a.fld(1, fst(o)); fcompare(); fpop(); fpop(); return; }
        case 0xDD:
            if (r <= 3) {                // FST, FSTP
                needPlain(top); a.fld(0, fst(top)); fk[top] = FK_PLAIN;
                if (q != top) setPlain(q, 0);
            } else {                     // FUCOM, FUCOMP
                needPlain(top); if (q != top) needPlain(q);
                a.fld(0, fst(top)); a.fld(1, fst(q)); fcompare(); fk[top] = fk[q] = FK_PLAIN;
            }
            if (r & 1) fpop();
            return;
        case 0xDF: statusWord(T0); a.ins16(G(0), T0); return;
        default: break;
        }
        // D9
        const int np = (curTop + 7) & 7;
        switch (r) {
        case 0: needPlain(q); needEmpty(np); a.fld(0, fst(q)); fk[q] = FK_PLAIN; curTop = np; fk[np] = FK_NONE; setPlain(np, 0); return;
        case 1:
            if (q == top) { needPlain(top); fk[top] = FK_PLAIN; return; }
            needPlain(top); needPlain(q); a.fld(0, fst(top)); a.fld(1, fst(q)); a.fst(fst(top), 1); a.fst(fst(q), 0); fk[top] = fk[q] = FK_PLAIN; return;
        case 4:
            needPlain(top);
            if (rm == 0) { a.ld32(T0, fst(top) + 4); a.xori(T0, T0, 0x80000000u); a.st32(fst(top) + 4, T0); }
            else if (rm == 1) { a.ld32(T0, fst(top) + 4); a.andi(T0, T0, 0x7FFFFFFFu); a.st32(fst(top) + 4, T0); }
            else { a.fld(0, fst(top)); a.farith(2, 1, 0, 0); fcompare(); }       // FTST: against x - x = 0
            fk[top] = FK_PLAIN; return;
        case 5:
            needEmpty(np); curTop = np; fk[np] = FK_NONE;
            if (rm == 0) { a.sti32(fst(np), 0); a.sti32(fst(np) + 4, 0x3FF00000u); } else { a.sti32(fst(np), 0); a.sti32(fst(np) + 4, 0); }
            a.stb(ftag(np), 0); fk[np] = FK_PLAIN; return;
        default: {                       // FSQRT
            Label& bl = bail();
            needPlain(top); a.fld(0, fst(top)); a.fsqrt(2, 0);
            Label& odd = label(); Label& back = label();
            round24(odd); a.bind(back);
            later.push_back([this, &odd, &back, &bl] { a.bind(odd); a.fzero(2, back); a.jmp(bl); });
            setPlain(top, 2); return;
        }
        }
    }

    // MMX: only in blocks entered with the MMX state on, when man[] holds MM0-MM7.
    int32_t mm(int r) const { return off(c.x87.man[r]); }
    void mmSet(int r) { if (fk[r] != FK_MMX) { a.stb(ftag(r), X87State::KIND_MMX); fk[r] = FK_MMX; } }
    void genMmx(const Insn& i) {
        const int d = i.freg, s = i.frm;
        switch (i.fop) {
        case 0x6E: if (i.fmem) { addr(i); gload(4, T3); a.st32(mm(d), T3); } else a.st32(mm(d), G(s)); a.sti32(mm(d) + 4, 0); mmSet(d); return;
        case 0x7E: if (i.fmem) { a.ld32(T3, mm(d)); addr(i); gstore(4, T3); } else a.ld32(G(s), mm(d)); return;
        case 0x6F: if (i.fmem) { addr(i); gload8(0); } else a.fld(0, mm(s)); a.fst(mm(d), 0); mmSet(d); return;
        case 0x7F: if (i.fmem) { addr(i); probeW(8); a.fld(0, mm(d)); a.fhstore(8, 0); } else { a.fld(0, mm(d)); a.fst(mm(s), 0); mmSet(s); } return;
        case 0x71: case 0x72: case 0x73: a.fld(0, mm(s)); a.mmxShift(i.fop, d, 0, int(i.imm)); a.fst(mm(s), 0); mmSet(s); return;
        default: break;
        }
        if (i.fmem) { addr(i); gload8(1); } else a.fld(1, mm(s));
        a.fld(0, mm(d)); a.mmxOp(i.fop, 2, 0, 1); a.fst(mm(d), 2); mmSet(d);
    }
