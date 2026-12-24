// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Part of class JitCore (x86jit.cpp): code generation.

    static constexpr Reg T0 = AsmHost::T0, T1 = AsmHost::T1, T2 = AsmHost::T2, T3 = AsmHost::T3, CCD = AsmHost::CCD, CCS = AsmHost::CCS;
    static Reg G(int i) { return AsmHost::guest(i); }

    // ---- the block being made
    uint32_t gMode = 0, gStart = 0, gOff = 0;
    int curCC = -1;                      // lazy flag state known here, or -1
    bool ccDirty = false;                // ...and not yet noted in js.ccOp
    const Insn* cur = nullptr;
    std::deque<Label> labels;
    std::vector<std::function<void()>> later;      // code out of the main line
    Label* bailLabel = nullptr;
    std::vector<uint32_t> newLinks;
    Label* leaveLabel = nullptr;
    struct { bool on = false, test = false, imm = false; Reg a = 0, b = 0; uint32_t v = 0; int sz = 4; } fuse;

    Label& label() { labels.emplace_back(); return labels.back(); }
    static uint32_t maskOf(int sz) { return sz == 1 ? 0xFF : sz == 2 ? 0xFFFF : 0xFFFFFFFFu; }
    static uint32_t signOf(int sz) { return sz == 1 ? 0x80 : sz == 2 ? 0x8000 : 0x80000000u; }
    static int logOf(int sz) { return sz >> 1; }                  // 1, 2, 4 -> 0, 1, 2
    int segCls(int s) const { return int((gMode >> (M_SEGS + 2 * s)) & 3); }

    // The FPU stack top is known all through a block: it is part of its mode.
    int curTop = 0, memTop = 0, modeTop = 0;       // now, in the FPU's state, in js.mode
    enum : uint8_t { FK_NONE, FK_PLAIN, FK_EMPTY, FK_MMX };
    uint8_t fk[8] = {};                            // what is known about each physical register
    void syncTop() { if (memTop != curTop) { a.sti32(off(c.x87.top), uint32_t(curTop)); memTop = curTop; } }
    void leaveTop() {
        syncTop();
        if (modeTop != curTop) { a.ld32(T0, off(js.mode)); a.andi(T0, T0, ~(7u << M_TOP)); a.ori(T0, T0, uint32_t(curTop) << M_TOP); a.st32(off(js.mode), T0); modeTop = curTop; }
    }

    void syncCC() { if (ccDirty) { a.sti32(off(js.ccOp), uint32_t(curCC)); ccDirty = false; } }
    void setCC(int op, int sz) { curCC = (op << 2) | logOf(sz); ccDirty = true; }

    // Give up on this instruction: the interpreter does it from the start.
    Label& bail() {
        if (!bailLabel) {
            bailLabel = &label();
            Label* l = bailLabel; uint32_t eip = cur->eip; int cc = curCC; bool d = ccDirty; int tp = memTop != curTop ? curTop : -1;
            later.push_back([this, l, eip, cc, d, tp] {
                a.bind(*l);
                if (tp >= 0) a.sti32(off(c.x87.top), uint32_t(tp));
                if (d) a.sti32(off(js.ccOp), uint32_t(cc));
                a.sti32(off(c.eip), eip); a.movi(T0, X_INTERPRET); a.jmpAbs(stExit);
            });
        }
        return *bailLabel;
    }

    // ---- operands
    Reg getZ(Reg tmp, int sz, int i) {   // zero-extended value of a register operand
        if (sz == 4) return G(i);
        if (sz == 2) { a.uxth(tmp, G(i)); return tmp; }
        if (i < 4) a.uxtb(tmp, G(i)); else a.ubfx8(tmp, G(i - 4));
        return tmp;
    }
    void setReg(int sz, int i, Reg s) {
        if (sz == 4) a.mov(G(i), s);
        else if (sz == 2) a.ins16(G(i), s);
        else if (i < 4) a.ins8(G(i), s);
        else a.ins8h(G(i - 4), s);
    }
    void ea(const Insn& i, Reg d) {      // (T1 is used if the displacement is one that gets patched)
        if (i.softDisp) {
            a.leaBI(T0, i.base >= 0 ? G(i.base) : -1, i.index >= 0 ? G(i.index) : -1, i.scale, 0);
            a.ld32abs(T1, i.softDisp); a.add(d, T0, T1); return;
        }
        Reg ba = i.base >= 0 ? G(i.base) : -1, x = i.index >= 0 ? G(i.index) : -1;
        if (i.as16) { if (ba < 0 && x < 0) a.movi(d, i.disp & 0xFFFF); else { a.leaBI(d, ba, x, 0, i.disp); a.uxth(d, d); } }
        else a.leaBI(d, ba, x, i.scale, i.disp);
    }
    void segAdd(int s) {                 // offset in T0 -> linear address in T0
        if (segCls(s) == SEG_FLAT) return;
#ifdef JIT_THREADED
        a.segment(off(js.segLim[s]), off(c.seg[s].base), bail()); return;
#endif
        a.ld32(T1, off(js.segLim[s]));
        a.cbr(AsmHost::UGT, T0, T1, bail());
        a.addm(T0, off(c.seg[s].base));
    }
    void addr(const Insn& i) { ea(i, T0); segAdd(i.seg); }

    int32_t tlbOff() const { return off(js.tlb[(gMode & M_USER) ? 1 : 0][0]); }
    void gload(int sz, Reg d) {          // from T0 (kept) to d; T1, T2 used, T3 lost in the slow case
        Label& miss = label(); Label& back = label(); Label& bl = bail();
        a.probe(sz, tlbOff(), 0, JitState::TLB_BITS, miss);
        a.hload(sz, d);
        a.bind(back);
        later.push_back([this, sz, d, &miss, &back, &bl] {
#ifdef JIT_THREADED
            a.bind(miss); a.slow(false, 0, sz, &slowLoad, bl, back, d); return;
#endif
            a.bind(miss); a.callAbs(stLoad[sz]); a.cbri(AsmHost::NE, T2, 0, bl); a.mov(d, T1); a.jmp(back);
        });
    }
    void gstore(int sz, Reg s) {         // s (T3 or a guest register) to T0
        Label& miss = label(); Label& back = label(); Label& bl = bail();
        a.probe(sz, tlbOff(), 4, JitState::TLB_BITS, miss);
        a.hstore(sz, s);
        a.bind(back);
        later.push_back([this, sz, s, &miss, &back, &bl] {
#ifdef JIT_THREADED
            a.bind(miss); a.slow(true, 0, sz, &slowStore, bl, back, s); return;
#endif
            a.bind(miss); a.mov(T3, s); a.callAbs(stStore[sz]); a.cbri(AsmHost::NE, T2, 0, bl); a.jmp(back);
        });
    }
    void probeW(int sz) {                // T0 -> T1 ready for hload and hstore
        Label& miss = label(); Label& back = label(); Label& bl = bail();
        a.probe(sz, tlbOff(), 4, JitState::TLB_BITS, miss);
        a.bind(back);
        later.push_back([this, sz, &miss, &back, &bl] {
            a.bind(miss); a.movi(T1, uint32_t(sz)); a.callAbs(stProbeW); a.cbz64(T1, bl); a.jmp(back);
        });
    }

    // ---- flags
    struct CC { Cond c; Reg a; bool imm; Reg b; uint32_t v; };
    void known() {                       // make sure the lazy state is one we know
        if (curCC >= 0) return;
        a.callAbs(stMat); curCC = CC_FLAGS; ccDirty = false;
    }
    void toFlags() {                     // all flags into EFLAGS
        if (curCC == CC_FLAGS) return;
        syncCC(); a.callAbs(stMat); curCC = CC_FLAGS; ccDirty = false;
    }
    // Code for a condition: registers to compare. Uses T0 and T1.
    CC cond(int cc) {
        known();
        CC r = condTrue(cc >> 1);
        if (cc & 1) r.c = AsmHost::invert(r.c);
        return r;
    }
    CC condTrue(int k) {
        const CC nz{ AsmHost::NE, T0, true, 0, 0 };
        if (curCC == CC_FLAGS) {
            static const uint32_t M[6] = { F_O, F_C, F_Z, F_C | F_Z, F_S, F_P };
            a.ld32(T0, off(c.eflags));
            if (k < 6) { a.andi(T0, T0, M[k]); return nz; }
            a.shri(T1, T0, 4); a.xor_(T1, T1, T0); a.andi(T1, T1, F_S);
            if (k == 6) { a.mov(T0, T1); return nz; }
            a.andi(T0, T0, F_Z); a.or_(T0, T0, T1); return nz;
        }
        int op = curCC >> 2, sz = 1 << (curCC & 3), sh = 32 - 8 * sz;
        uint32_t sb = signOf(sz), mk = maskOf(sz);
        if (k == 2) return CC{ AsmHost::EQ, CCD, true, 0, 0 };
        if (k == 4 || (op == CC_LOGIC && k == 6)) {
            if (sz == 4) return CC{ AsmHost::SLT, CCD, true, 0, 0 };
            a.andi(T0, CCD, sb); return nz;
        }
        if (k == 5) {
            a.shri(T0, CCD, 4); a.xor_(T0, T0, CCD); a.andi(T1, T0, 15);
            a.movi(T0, 0x6996); a.shrv(T0, T0); a.andi(T0, T0, 1);
            return CC{ AsmHost::EQ, T0, true, 0, 0 };
        }
        switch (op) {
        case CC_LOGIC:
            if (k == 3) return CC{ AsmHost::EQ, CCD, true, 0, 0 };
            if (k == 7) { if (sz == 4) return CC{ AsmHost::SLE, CCD, true, 0, 0 }; a.shli(T0, CCD, sh); return CC{ AsmHost::SLE, T0, true, 0, 0 }; }
            a.movi(T0, 0); return nz;
        case CC_SUB:
            a.add(T0, CCD, CCS); if (sz < 4) a.andi(T0, T0, mk);
            if (k == 1) return CC{ AsmHost::ULT, T0, false, CCS, 0 };
            if (k == 3) return CC{ AsmHost::ULE, T0, false, CCS, 0 };
            if (k == 0) { a.xor_(T1, T0, CCS); a.xor_(T0, T0, CCD); a.and_(T0, T0, T1); a.andi(T0, T0, sb); return nz; }
            if (sz < 4) { a.shli(T0, T0, sh); a.shli(T1, CCS, sh); return CC{ k == 6 ? AsmHost::SLT : AsmHost::SLE, T0, false, T1, 0 }; }
            return CC{ k == 6 ? AsmHost::SLT : AsmHost::SLE, T0, false, CCS, 0 };
        case CC_ADD:
            if (k == 1) return CC{ AsmHost::ULT, CCD, false, CCS, 0 };
            if (k == 3) { a.cset(AsmHost::ULT, T0, CCD, CCS); a.cseti(AsmHost::EQ, T1, CCD, 0); a.or_(T0, T0, T1); return nz; }
            // T0 = overflow, in the sign position
            a.sub(T0, CCD, CCS); a.xor_(T1, T0, CCS); a.not_(T1); a.xor_(T0, T0, CCD); a.and_(T0, T0, T1);
            if (k == 0) { a.andi(T0, T0, sb); return nz; }
            a.xor_(T0, T0, CCD); a.andi(T0, T0, sb);
            if (k == 6) return nz;
            a.cseti(AsmHost::EQ, T1, CCD, 0); a.or_(T0, T0, T1); return nz;
        default: break;
        }
        // INC, DEC, CO: the carry is bit 0 of ccS
        if (k == 1) { a.andi(T0, CCS, 1); return nz; }
        if (k == 3) { a.cseti(AsmHost::EQ, T0, CCD, 0); a.andi(T1, CCS, 1); a.or_(T0, T0, T1); return nz; }
        if (op == CC_CO) { a.shri(T0, CCS, 1); a.andi(T0, T0, 1); }
        else a.cseti(AsmHost::EQ, T0, CCD, op == CC_INC ? sb : sb - 1);
        if (k == 0) return nz;
        a.shri(T1, CCD, 8 * sz - 1); a.xor_(T0, T0, T1); a.andi(T0, T0, 1);
        if (k == 6) return nz;
        a.cseti(AsmHost::EQ, T1, CCD, 0); a.or_(T0, T0, T1); return nz;
    }
    void br(const CC& r, Label& l) { if (r.imm) a.cbri(r.c, r.a, r.v, l); else a.cbr(r.c, r.a, r.b, l); }
    void set(const CC& r, Reg d) { if (r.imm) a.cseti(r.c, d, r.a, r.v); else a.cset(r.c, d, r.a, r.b); }

    // A condition straight from the compare just before it.
    bool canFuse(int cc, bool test, bool immZero) const { int k = cc >> 1; return k == 2 || k == 6 || k == 7 || k == 1 || k == 3 || (k == 4 && (test || immZero)); }
    CC fused(int cc) {
        int k = cc >> 1, sh = 32 - 8 * fuse.sz;
        CC r{ AsmHost::EQ, fuse.a, fuse.imm, fuse.b, fuse.v };
        if (fuse.test) {
            // a (already the AND) against zero
            r.imm = true; r.v = 0;
            if (k == 1) { a.movi(T0, 0); r = CC{ AsmHost::NE, T0, true, 0, 0 }; }
            else if (k == 2 || k == 3) r.c = AsmHost::EQ;
            else { if (sh) { a.shli(T0, fuse.a, sh); r.a = T0; } r.c = k == 7 ? AsmHost::SLE : AsmHost::SLT; }
        } else {
            r.c = k == 1 ? AsmHost::ULT : k == 2 ? AsmHost::EQ : k == 3 ? AsmHost::ULE : k == 7 ? AsmHost::SLE : AsmHost::SLT;
            if (sh && (k == 6 || k == 7 || k == 4)) {
                a.shli(T0, fuse.a, sh); r.a = T0;
                if (fuse.imm) r.v = fuse.v << sh; else { a.shli(T1, fuse.b, sh); r.b = T1; }
            }
        }
        fuse.on = false;
        if (cc & 1) r.c = AsmHost::invert(r.c);
        return r;
    }
    CC condAny(int cc) { return fuse.on ? fused(cc) : cond(cc); }

    // ---- leaving
    bool inPage(uint32_t eip) const { return gOff + (eip - gStart) < 0x1000 && ((gMode & M_CS32) || eip <= 0xFFFF); }
    void exitTo(uint32_t eip) {          // the lazy flags must be in step (syncCC)
        if (inPage(eip)) { linkSite(a.jmpPatchable(a.p), eip); return; }
        a.movi(T0, eip); a.jmpAbs(stLookup);
    }
    void linkSite(uint8_t* site, uint32_t eip) {
            uint32_t id = uint32_t(links.size());
            links.push_back(Link{ site, nullptr, nullptr, nullptr, eip });
            newLinks.push_back(id);
            later.push_back([this, id, eip] {
                links[id].stub = a.p; AsmHost::patchJump(links[id].site, a.p);
                a.sti32(off(c.eip), eip); a.sti32(off(js.tmp), id); a.movi(T0, X_LINK); a.jmpAbs(stExit);
            });
    }
    void fall(const Insn& i) {
        syncCC(); syncTop();
        if (i.kind == K_ENDFALL) { a.sti32(off(c.eip), i.eip); a.movi(T0, X_INTERPRET); a.jmpAbs(stExit); return; }
        a.sti32(off(c.eip), i.eip);
        const int nt = (curTop + (i.fp ? i.fdelta : 0)) & 7;
        if (i.keep) a.sti32(off(js.tmp2), i.imm);
        a.movi(T0, i.next); a.movi(T1, uint32_t(i.modeChange ? 1 : 0) | (i.fp || i.keep ? 2u : 0) | (i.keep ? 4u : 0) | (uint32_t(nt) << 4));
        a.callAbs(stFall);
        if (!leaveLabel) { leaveLabel = &label(); Label* l = leaveLabel; later.push_back([this, l] { a.bind(*l); a.movi(T0, X_DISPATCH); a.jmpAbs(stExit); }); }
        a.cbri(AsmHost::NE, T0, 0, *leaveLabel);
        if (i.keep) return;
        if (i.fp) { curTop = memTop = nt; memset(fk, FK_NONE, sizeof fk); }
        else { curCC = CC_FLAGS; ccDirty = false; }
    }

    // ---- the stack
    void spAt(int delta) {               // T0 = linear address of SP + delta
        if (gMode & M_SS32) a.addi(T0, G(4), uint32_t(delta)); else { a.addi(T0, G(4), uint32_t(delta)); a.uxth(T0, T0); }
        segAdd(CpuX86::SS);
    }
    void spAdd(int delta) {
        if (gMode & M_SS32) a.addi(G(4), G(4), uint32_t(delta)); else { a.addi(T0, G(4), uint32_t(delta)); a.ins16(G(4), T0); }
    }
#ifdef JIT_THREADED
    bool flatStack(int sz) const { return sz == 4 && (gMode & M_SS32) && segCls(CpuX86::SS) == SEG_FLAT; }
    void push4(Reg s, bool imm, uint32_t n) {
        Label& miss = label(); Label& back = label(); Label& bl = bail();
        a.push32(s, imm, n, tlbOff(), JitState::TLB_BITS, miss);
        a.bind(back);
        later.push_back([this, &miss, &back, &bl] {
            Label done;
            a.bind(miss); a.slow(true, 0, 4, &slowStore, bl, done, T3); a.bind(done); a.addi(G(4), G(4), 0xFFFFFFFCu); a.jmp(back);
        });
    }
    void pop4(Reg d, uint32_t add) {
        Label& miss = label(); Label& back = label(); Label& bl = bail();
        a.pop32(d, add, tlbOff(), JitState::TLB_BITS, miss);
        a.bind(back);
        later.push_back([this, &miss, &back, &bl, d, add] {
            Label done;
            a.bind(miss); a.slow(false, 0, 4, &slowLoad, bl, done, T3); a.bind(done); a.addi(G(4), G(4), add); a.mov(d, T3); a.jmp(back);
        });
    }
#endif
    void pushR(int sz, Reg s) {
#ifdef JIT_THREADED
        if (flatStack(sz)) { push4(s, false, 0); return; }
#endif
         spAt(-sz); gstore(sz, s); spAdd(-sz); }

    // ---- instructions
    void genALU(const Insn& i) {
        const int sz = i.sz; const uint32_t m = maskOf(sz);
        const bool mem = i.dst == O_MEM, write = i.op != 7, carry = i.op == 2 || i.op == 3;
        const bool want = i.live != 0;
        if (carry) { CC r = cond(2); set(r, T0); a.st32(off(js.tmp), T0); }
        uint32_t imm = i.imm & m;
        const bool soft = i.softImm != nullptr;
        // xor r,r and sub r,r
        if ((i.op == 6 || i.op == 5) && i.dst == O_REG && i.src == O_REG && i.dreg == i.sreg && sz == 4) {
            a.movi(G(i.dreg), 0);
            if (want) { a.movi(CCD, 0); setCC(CC_LOGIC, 4); }
            return;
        }
        // Operands: x (destination) and b
        Reg x, b = 0; bool bi = false;
        if (mem) {
            addr(i);
            if (write) { probeW(sz); a.hload(sz, T3); } else gload(sz, T3);
            x = T3;
            if (soft) { a.ld32abs(T2, i.softImm); b = T2; } else if (i.src == O_IMM) bi = true; else b = getZ(T2, sz, i.sreg);
        } else {
            if (i.src == O_MEM) { addr(i); gload(sz, T2); b = T2; }
            else if (soft) { a.ld32abs(T2, i.softImm); b = T2; }
            else if (i.src == O_IMM) bi = true;
            else b = getZ(T2, sz, i.sreg);
            x = getZ(T3, sz, i.dreg);
        }
        if (i.op == 7 && fuseNext) {     // cmp for the branch that follows
            fuse = { true, false, bi, x, b, imm, sz }; return;
        }
#ifdef JIT_THREADED
        // The whole of a 32-bit operation and its flags in one step
        if (sz == 4 && want && !carry && (i.op == 7 || !mem)) {
            static const int K[8] = { AsmHost::O_ADD, AsmHost::O_OR, 0, 0, AsmHost::O_AND, AsmHost::O_SUB, AsmHost::O_XOR, AsmHost::O_SUB };
            const int kind = ((i.op == 0 ? CC_ADD : i.op == 5 || i.op == 7 ? CC_SUB : CC_LOGIC) << 2) | 2;
            a.aluf(K[i.op], i.op == 7 ? -1 : G(i.dreg), x, bi ? 0 : b, bi, imm, off(js.ccOp), uint32_t(kind));
            curCC = kind; ccDirty = false; return;
        }
#endif
        if (i.op == 7) {
            if (!want) return;
            if (bi) { a.subi(T0, x, imm); a.movi(CCS, imm); } else { a.sub(T0, x, b); a.mov(CCS, b); }
            if (sz < 4) a.andi(CCD, T0, m); else a.mov(CCD, T0);
            setCC(CC_SUB, sz); return;
        }
        // Without flags a 32-bit register is worked on directly.
        const bool direct = !mem && sz == 4;
        if (want && !carry && (i.op == 0 || i.op == 5) && direct) {     // the source first: it may be the destination
            if (bi) a.movi(CCS, imm); else a.mov(CCS, b);
            if (!bi) b = CCS;
        }
        Reg d = direct ? G(i.dreg) : T3;
        switch (i.op) {
        case 0: if (bi) a.addi(d, x, imm); else a.add(d, x, b); break;
        case 5: if (bi) a.subi(d, x, imm); else a.sub(d, x, b); break;
        case 1: if (bi) a.ori(d, x, imm); else a.or_(d, x, b); break;
        case 4: if (bi) a.andi(d, x, imm); else a.and_(d, x, b); break;
        case 6: if (bi) a.xori(d, x, imm); else a.xor_(d, x, b); break;
        default: {                       // ADC, SBB
            if (direct && !bi && b == d) { a.mov(T2, b); b = T2; }
            if (i.op == 2) { if (bi) a.addi(d, x, imm); else a.add(d, x, b); a.addm(d, off(js.tmp)); }
            else {
                // x - b - c = x + ~(b + c) + 1; b's register may be a guest's, so work in T2
                if (bi) a.movi(T2, imm); else a.mov(T2, b);
                a.addm(T2, off(js.tmp)); a.sub(d, x, T2);
                if (want && (i.live & (F_C | F_O | F_A))) { a.ld32(CCS, off(js.tmp)); a.sub(T2, T2, CCS); b = T2; }
            }
            break;
        }
        }
        if (mem) a.hstore(sz, T3);
        else if (!direct) setReg(sz, i.dreg, T3);
        if (!want) return;
        if (carry) {
            if (bi && i.op == 2) { a.movi(T2, imm); b = T2; } else if (bi) b = T2;
            if (sz < 4) a.andi(CCD, d, m); else a.mov(CCD, d);
            if (i.live & (F_C | F_O | F_A)) {
                // x again: T0 = result -/+ b -/+ c
                a.ld32(T1, off(js.tmp));
                if (i.op == 2) { a.sub(T0, CCD, b); a.sub(T0, T0, T1); } else { a.add(T0, CCD, b); a.add(T0, T0, T1); }
                if (sz < 4) a.andi(T0, T0, m);
                a.mov(T3, b);
                // carry: ADC (x&b) | ((x|b) & ~r); SBB (~x&b) | ((~x|b) & r)
                Reg xx = T0;
                a.xor_(CCS, T0, T3); a.xor_(CCS, CCS, CCD);                 // bit 4: AF
                a.andi(CCS, CCS, 0x10); a.shri(CCS, CCS, 2);
                // overflow
                a.xor_(T1, xx, CCD); a.xor_(T2, i.op == 2 ? T3 : xx, i.op == 2 ? CCD : T3); a.and_(T1, T1, T2);
                a.shri(T1, T1, 8 * sz - 1); a.andi(T1, T1, 1); a.shli(T1, T1, 1); a.or_(CCS, CCS, T1);
                if (i.op == 2) { a.and_(T1, xx, T3); a.or_(T2, xx, T3); a.mov(T3, CCD); a.not_(T3); a.and_(T2, T2, T3); }
                else { a.not_(T0); a.and_(T1, T0, T3); a.or_(T2, T0, T3); a.and_(T2, T2, CCD); }
                a.or_(T1, T1, T2); a.shri(T1, T1, 8 * sz - 1); a.andi(T1, T1, 1); a.or_(CCS, CCS, T1);
            }
            setCC(CC_CO, sz); return;
        }
        if (i.op == 0 || i.op == 5) {
            if (!direct) { if (bi) a.movi(CCS, imm); else a.mov(CCS, b); }
            if (sz < 4) a.andi(CCD, d, m); else a.mov(CCD, d);
            setCC(i.op ? CC_SUB : CC_ADD, sz); return;
        }
        if (sz < 4) a.andi(CCD, d, m); else a.mov(CCD, d);
        setCC(CC_LOGIC, sz);
    }
    bool fuseNext = false;

    void genIncDec(const Insn& i) {
        const int sz = i.sz; const bool dec = i.kind == K_DEC, keepC = (i.live & F_C) != 0;
        const uint32_t dl = dec ? 0xFFFFFFFFu : 1;
        if (keepC) known();
        Reg d;
        if (i.dst == O_MEM) { addr(i); probeW(sz); a.hload(sz, T3); a.addi(T3, T3, dl); a.hstore(sz, T3); d = T3; }
        else if (sz == 4) { a.addi(G(i.dreg), G(i.dreg), dl); d = G(i.dreg); }
        else { getZ(T3, sz, i.dreg); a.addi(T3, T3, dl); setReg(sz, i.dreg, T3); d = T3; }
        if (!i.live) return;
        if (keepC) {
            int op = curCC >> 2;
            if (curCC == CC_FLAGS || (op != CC_INC && op != CC_DEC)) { set(cond(2), T0); a.mov(CCS, T0); }
        }
        if (sz < 4) a.andi(CCD, d, maskOf(sz)); else a.mov(CCD, d);
        setCC(dec ? CC_DEC : CC_INC, sz);
    }

    void genShift(const Insn& i) {
        const int sz = i.sz, bits = 8 * sz; const uint32_t m = maskOf(sz);
        const bool mem = i.dst == O_MEM, byCL = i.src == O_REG;
        if (!i.live && !mem && !byCL && sz == 4 && i.op != 2 && i.op != 3) {
            const Reg g = G(i.dreg); const int k = int(i.imm);
            if (i.op == 5) a.shri(g, g, k); else if (i.op == 7) a.sari(g, g, k); else if (i.op == 0) a.rori(g, g, (32 - k) & 31); else if (i.op == 1) a.rori(g, g, k & 31); else a.shli(g, g, k);
            return;
        }
        if (byCL && i.live) toFlags();
        if (i.op == 2 || i.op == 3) {    // RCL, RCR by one
            CC r = cond(2); set(r, T0); a.st32(off(js.tmp), T0);
            if (i.live & ~(F_C | F_O)) toFlags();
        } else if (i.op < 2 && (i.live & ~(F_C | F_O)) && (i.live & (F_C | F_O)) ) toFlags();
        if (mem) { addr(i); if (byCL) gload(sz, T3); else { probeW(sz); a.hload(sz, T3); } }
        else a.mov(T3, getZ(T3, sz, i.dreg));
        const int n = int(i.imm);
        if (byCL && i.live) {            // the flags may stay as they were
            if (mem) a.st32(off(js.tmp), T0);
            a.mov(T0, T3); a.movi(T1, uint32_t(i.op) | (uint32_t(sz) << 4)); a.callAbs(stShift); a.mov(T3, T0);
            if (mem) { a.ld32(T0, off(js.tmp)); gstore(sz, T3); } else setReg(sz, i.dreg, T3);
            return;
        }
        if (byCL) {
            if (mem) a.st32(off(js.tmpLin), T0);
            a.mov(T1, G(1));
            switch (i.op) {
            case 0: a.neg(T1); a.rorv(T3, T3); break;                       // 32-bit only
            case 1: a.rorv(T3, T3); break;
            case 5: a.shrv(T3, T3); break;
            case 7: if (sz == 1) a.sxtb(T3, T3); else if (sz == 2) a.sxth(T3, T3); a.sarv(T3, T3); break;
            default: a.shlv(T3, T3); break;
            }
            if (mem) { a.ld32(T0, off(js.tmpLin)); gstore(sz, T3); } else setReg(sz, i.dreg, T3);
            return;
        }
        const bool co = (i.live & (F_C | F_O)) != 0;
        // T3 = value; the carry goes to T2 (T0 and T1 hold the address)
        switch (i.op) {
        case 0: case 1: {
            int k = n % bits; if (i.op == 0) k = (bits - k) % bits;           // rotate right by k
            if (sz == 4) a.rori(T3, T3, k);
            else if (k) { a.shli(T2, T3, bits - k); a.shri(T3, T3, k); a.or_(T3, T3, T2); a.andi(T3, T3, m); }
            if (co) { if (i.op == 0) a.andi(T2, T3, 1); else { a.shri(T2, T3, bits - 1); } }
            break;
        }
        case 2:
            a.shri(T2, T3, bits - 1); a.leaBI(T3, T3, T3, 0, 0); a.addm(T3, off(js.tmp)); if (sz < 4) a.andi(T3, T3, m);
            break;
        case 3:
            a.andi(T2, T3, 1); a.st32(off(js.tmp2), T2); a.shri(T3, T3, 1); a.ld32(T2, off(js.tmp)); a.shli(T2, T2, bits - 1); a.or_(T3, T3, T2); a.ld32(T2, off(js.tmp2));
            break;
        case 5: if (co) { a.shri(T2, T3, n - 1); a.andi(T2, T2, 1); } a.shri(T3, T3, n); break;
        case 7:
            if (sz == 1) a.sxtb(T3, T3); else if (sz == 2) a.sxth(T3, T3);
            if (co) { a.shri(T2, T3, n - 1); a.andi(T2, T2, 1); }
            a.sari(T3, T3, n); if (sz < 4) a.andi(T3, T3, m); break;
        default: if (co) { a.shri(T2, T3, bits - n); a.andi(T2, T2, 1); } a.shli(T3, T3, n); if (sz < 4) a.andi(T3, T3, m); break;
        }
        if (mem) a.hstore(sz, T3); else setReg(sz, i.dreg, T3);
        if (!i.live) return;
        const bool rot = i.op < 4;
        if (co) {
            // OF: sign ^ carry for left moves; top two bits differ for right ones; 0 for SAR
            if (i.live & F_O) {
                if (i.op == 7) a.movi(T0, 0);
                else if (i.op == 0 || i.op == 2 || i.op == 4) { a.shri(T0, T3, bits - 1); a.xor_(T0, T0, T2); }
                else { a.shli(T0, T3, 1); a.xor_(T0, T0, T3); a.shri(T0, T0, bits - 1); a.andi(T0, T0, 1); }
            } else a.movi(T0, 0);
            if (rot && curCC == CC_FLAGS && (i.live & ~(F_C | F_O))) {
                a.shli(T0, T0, 11); a.or_(T0, T0, T2);
                a.ld32(T1, off(c.eflags)); a.andi(T1, T1, ~(F_C | F_O)); a.or_(T1, T1, T0); a.st32(off(c.eflags), T1);
                return;
            }
            a.leaBI(CCS, T2, T0, 1, 0);
        }
        if (rot) { if (co) setCC(CC_CO, 4); return; }      // (the other flags are dead, or untouched)
        a.mov(CCD, T3);
        setCC(CC_CO, sz);
    }

    void genShxd(const Insn& i) {
        const bool right = i.op != 0, mem = i.dst == O_MEM;
        if (i.src == O_REG) {            // by CL, register only, flags dead
            a.mov(T1, G(1));
            if (!right) { a.shlv(T3, G(i.dreg)); a.shri(T2, G(i.sreg), 1); } else { a.shrv(T3, G(i.dreg)); a.shli(T2, G(i.sreg), 1); }
            a.andi(T1, T1, 31); a.xori(T1, T1, 31);
            if (!right) a.shrv(T2, T2); else a.shlv(T2, T2);
            a.or_(T3, T3, T2); a.mov(G(i.dreg), T3);
            return;
        }
        const int n = int(i.imm);
        if (mem) { addr(i); probeW(4); a.hload(4, T3); } else a.mov(T3, G(i.dreg));
        if (i.live) a.st32(off(js.tmp), T3);
        if (!right) { a.shli(T3, T3, n); a.shri(T2, G(i.sreg), 32 - n); } else { a.shri(T3, T3, n); a.shli(T2, G(i.sreg), 32 - n); }
        a.or_(T3, T3, T2);
        if (mem) a.hstore(4, T3); else a.mov(G(i.dreg), T3);
        if (!i.live) return;
        a.ld32(T0, off(js.tmp)); a.xor_(T1, T0, T3); a.shri(T1, T1, 31);
        a.shri(T0, T0, right ? n - 1 : 32 - n); a.andi(T0, T0, 1);
        a.leaBI(CCS, T0, T1, 1, 0); a.mov(CCD, T3); setCC(CC_CO, 4);
    }

    void genBT(const Insn& i) {
        const int sz = i.sz, bits = 8 * sz; const bool mem = i.dst == O_MEM, imm = i.src == O_IMM;
        const bool others = (i.live & F_C) && (i.live & ~F_C);
        if (others) toFlags();
        if (mem) { addr(i); if (i.op) { probeW(sz); a.hload(sz, T3); } else gload(sz, T3); }
        else a.mov(T3, getZ(T3, sz, i.dreg));
        const uint32_t bit = 1u << (i.imm & uint32_t(bits - 1));
        if (imm) a.shri(T2, T3, int(i.imm & uint32_t(bits - 1)));
        else { a.andi(T1, G(i.sreg), uint32_t(bits - 1)); a.shrv(T2, T3); }
        if (i.live & F_C) a.andi(T2, T2, 1);
        if (i.op) {
            if (imm) { if (i.op == 1) a.ori(T3, T3, bit); else if (i.op == 2) a.andi(T3, T3, ~bit); else a.xori(T3, T3, bit); }
            else {
                a.movi(T0, 1); a.shlv(T0, T0);
                if (i.op == 1) a.or_(T3, T3, T0); else if (i.op == 2) { a.not_(T0); a.and_(T3, T3, T0); } else a.xor_(T3, T3, T0);
            }
            if (mem) a.hstore(sz, T3); else setReg(sz, i.dreg, T3);
        }
        if (!(i.live & F_C)) return;
        if (others) { a.ld32(T1, off(c.eflags)); a.andi(T1, T1, ~F_C); a.or_(T1, T1, T2); a.st32(off(c.eflags), T1); }
        else { a.mov(CCS, T2); setCC(CC_CO, 4); }
    }

    void strMove(int reg, bool as16) {   // T1 = step; reg += T1
        if (as16) { a.add(T0, G(reg), T1); a.ins16(G(reg), T0); } else a.add(G(reg), G(reg), T1);
    }
    void genStr(const Insn& i) {
        const int sz = i.sz; const bool movs = i.op < 0xA6, stos = i.op == 0xAA || i.op == 0xAB;
        if (!stos) { a.mov(T0, G(6)); if (i.as16) a.uxth(T0, T0); segAdd(i.seg); gload(sz, T3); }
        if (movs || stos) { a.mov(T0, G(7)); if (i.as16) a.uxth(T0, T0); segAdd(CpuX86::ES); gstore(sz, stos ? G(0) : T3); }
        else setReg(sz, 0, T3);
        a.ld32(T0, off(c.eflags)); a.shri(T0, T0, 10); a.andi(T0, T0, 1); a.shli(T0, T0, logOf(sz) + 1);
        a.movi(T1, uint32_t(sz)); a.sub(T1, T1, T0);
        if (!stos) strMove(6, i.as16);
        if (movs || stos) strMove(7, i.as16);
    }

    // SAHF: AH to the flags; OF stays.
    void genSahf(const Insn& i) {
        if (!i.live) return;
        if (i.live & F_O) toFlags();
        a.ubfx8(T0, G(0)); a.andi(T0, T0, 0xD5);
        a.ld32(T1, off(c.eflags)); a.andi(T1, T1, ~0xD5u); a.or_(T1, T1, T0); a.st32(off(c.eflags), T1);
        curCC = CC_FLAGS; ccDirty = true;
    }

#include "x86jit_fpu.inc"

    // Leave for the dispatcher after this instruction if T2 is set.
    void leaveIf(const Insn& i) {
        Label& l = label(); const uint32_t next = i.next; const int cc = curCC, tp = memTop != curTop ? curTop : -1; const bool d = ccDirty;
        a.cbri(AsmHost::NE, T2, 0, l);
        later.push_back([this, &l, next, cc, d, tp] {
            a.bind(l);
            if (tp >= 0) a.sti32(off(c.x87.top), uint32_t(tp));
            if (d) a.sti32(off(js.ccOp), uint32_t(cc));
            a.sti32(off(c.eip), next); a.movi(T0, X_DISPATCH); a.jmpAbs(stExit);
        });
    }
    // Load segment register s with T0.
    void segLoad(int s) { a.movi(T1, uint32_t(s)); a.callAbs(stSeg); a.cbri(AsmHost::EQ, T2, 1, bail()); }

    void genInsn(const Insn& i) {
        if (i.ends && i.kind != K_ENDFALL) leaveTop();
        const int sz = i.sz; const uint32_t m = maskOf(sz);
        switch (i.kind) {
        case K_FALL: case K_ENDFALL: fall(i); break;
        case K_NOP: break;
        case K_ALU: genALU(i); break;
        case K_TEST: {
            if (!i.live && !fuseNext) { if (i.dst == O_MEM) { addr(i); gload(sz, T3); } break; }
            Reg x, d = fuseNext ? T3 : CCD;
            if (i.dst == O_MEM) { addr(i); gload(sz, T3); x = T3; } else x = sz == 4 || i.dreg < 4 || sz == 2 ? G(i.dreg) : getZ(T3, sz, i.dreg);
            if (i.src == O_IMM) a.andi(d, x, i.imm & m);
            else if (i.dst == O_REG && i.sreg == i.dreg) { if (sz == 4) { if (fuseNext) d = x; else a.mov(d, x); } else a.andi(d, x, m); }
            else { Reg b = getZ(T2, sz, i.sreg); a.and_(d, x, b); }
            if (fuseNext) { fuse = { true, true, true, d, 0, 0, sz }; break; }
            setCC(CC_LOGIC, sz); break;
        }
        case K_MOV:
            if (i.dst == O_REG) {
                if (i.src == O_REG) { if (sz == 4) a.mov(G(i.dreg), G(i.sreg)); else if (i.sreg != i.dreg) setReg(sz, i.dreg, getZ(T3, sz, i.sreg)); }
                else if (i.src == O_IMM) { if (i.softImm) { a.ld32abs(T3, i.softImm); a.mov(G(i.dreg), T3); } else if (sz == 4) a.movi(G(i.dreg), i.imm); else { a.movi(T3, i.imm); setReg(sz, i.dreg, T3); } }
                else { addr(i); if (sz == 4) gload(4, G(i.dreg)); else { gload(sz, T3); setReg(sz, i.dreg, T3); } }
            } else {
                addr(i);
                if (i.src == O_IMM) { a.movi(T3, i.imm); gstore(sz, T3); }
                else if (sz == 1 && i.sreg >= 4) { a.ubfx8(T3, G(i.sreg - 4)); gstore(1, T3); }
                else gstore(sz, G(i.sreg));
            }
            break;
        case K_LEA: if (sz == 4 && !i.as16) ea(i, G(i.dreg)); else { ea(i, T0); setReg(sz, i.dreg, T0); } break;
        case K_MOVZX: case K_MOVSX: {
            Reg s;
            if (i.src == O_MEM) { addr(i); gload(i.srcSz, T3); s = T3; } else s = getZ(T3, i.srcSz, i.sreg);
            if (i.kind == K_MOVSX) { if (i.srcSz == 1) a.sxtb(T3, s); else a.sxth(T3, s); s = T3; }
            setReg(sz, i.dreg, s); break;
        }
        case K_XCHG:
            if (i.dst == O_MEM) { addr(i); probeW(sz); a.hload(sz, T3); Reg s = getZ(T2, sz, i.sreg); a.hstore(sz, s); setReg(sz, i.sreg, T3); }
            else if (i.sreg != i.dreg) { a.mov(T3, getZ(T3, sz, i.dreg)); Reg s = getZ(T2, sz, i.sreg); setReg(sz, i.dreg, s); setReg(sz, i.sreg, T3); }
            break;
        case K_INC: case K_DEC: genIncDec(i); break;
        case K_NOT:
            if (i.dst == O_MEM) { addr(i); probeW(sz); a.hload(sz, T3); a.not_(T3); a.hstore(sz, T3); }
            else if (sz == 4) a.not_(G(i.dreg));
            else { getZ(T3, sz, i.dreg); a.not_(T3); setReg(sz, i.dreg, T3); }
            break;
        case K_NEG: {
            Reg o;
            if (i.dst == O_MEM) { addr(i); probeW(sz); a.hload(sz, T3); a.mov(T2, T3); a.neg(T3); a.hstore(sz, T3); }
            else { a.mov(T3, getZ(T3, sz, i.dreg)); a.mov(T2, T3); a.neg(T3); setReg(sz, i.dreg, T3); }
            o = T2;
            if (i.live) { a.mov(CCS, o); if (sz < 4) a.andi(CCD, T3, m); else a.mov(CCD, T3); setCC(CC_SUB, sz); }
            break;
        }
        case K_SHIFT: genShift(i); break;
        case K_SHXD: genShxd(i); break;
        case K_IMUL: {
            Reg s;
            if (i.src == O_MEM) { addr(i); gload(sz, T3); s = T3; } else s = G(i.sreg);
            if (i.op) { a.movi(T2, i.imm); a.mul(T3, s, T2); } else a.mul(T3, G(i.dreg), s);
            setReg(sz, i.dreg, T3);
            if (i.live) { if (sz < 4) a.andi(CCD, T3, m); else a.mov(CCD, T3); setCC(CC_CO, sz); }
            break;
        }
        case K_MUL: {
            const bool sg = i.op != 0;
            Reg s;
            if (i.dst == O_MEM) { addr(i); gload(sz, T3); s = T3; } else s = getZ(T3, sz, i.dreg);
            if (sz == 4) {
                a.mov(T0, G(0)); a.mulWide(s, sg); a.mov(G(0), T0); a.mov(G(2), T2);
                if (i.live) { a.mov(CCD, T0); setCC(CC_CO, 4); }
            } else {
                if (sg) { if (sz == 1) { a.sxtb(T3, s); a.sxtb(T0, G(0)); } else { a.sxth(T3, s); a.sxth(T0, G(0)); } }
                else if (sz == 1) a.uxtb(T0, G(0)); else a.uxth(T0, G(0));
                a.mul(T0, T0, T3);
                a.ins16(G(0), T0);
                if (i.live) { a.andi(CCD, T0, m); setCC(CC_CO, sz); }
                if (sz == 2) { a.shri(T0, T0, 16); a.ins16(G(2), T0); }
            }
            break;
        }
        case K_DIV: {
            if (i.dst == O_MEM) { addr(i); gload(sz, T3); a.mov(T0, T3); } else a.mov(T0, getZ(T0, sz, i.dreg));
            a.movi(T1, uint32_t(sz | (i.op ? 8 : 0)));
            a.callAbs(stDiv);
            a.cbri(AsmHost::NE, T0, 0, bail());
            break;
        }
        case K_PUSH:
            if (i.src == O_REG) pushR(sz, G(i.sreg));
#ifdef JIT_THREADED
            else if (i.src == O_IMM && flatStack(sz)) push4(0, true, i.imm);
#endif
            else { if (i.src == O_IMM) a.movi(T3, i.imm); else { addr(i); gload(sz, T3); } pushR(sz, T3); }
            break;
        case K_PUSHSEG: a.ld32(T3, off(c.seg[i.op].sel)); a.uxth(T3, T3); pushR(sz, T3); break;
        case K_MOVSEG:
            a.ld32(T3, off(c.seg[i.op].sel)); a.uxth(T3, T3);
            if (i.dst == O_REG) setReg(sz, i.dreg, T3); else { addr(i); gstore(2, T3); }
            break;
        case K_POP:
#ifdef JIT_THREADED
            if (flatStack(sz)) { pop4(G(i.dreg), 4); break; }
#endif
            spAt(0); gload(sz, T3); spAdd(sz); setReg(sz, i.dreg, T3); break;
        case K_LEAVE:
            if (gMode & M_SS32) a.mov(T0, G(5)); else a.uxth(T0, G(5));
            segAdd(CpuX86::SS); gload(sz, T3);
            if (gMode & M_SS32) a.addi(G(4), G(5), uint32_t(sz)); else { a.addi(T0, G(5), uint32_t(sz)); a.ins16(G(4), T0); }
            setReg(sz, 5, T3); break;
        case K_CALL:
#ifdef JIT_THREADED
            if (flatStack(sz)) { push4(0, true, i.next); syncCC(); exitTo(jumpTarget(i)); break; }
#endif
            a.movi(T3, i.next); pushR(sz, T3); syncCC(); exitTo(jumpTarget(i)); break;
        case K_JMP: syncCC(); exitTo(jumpTarget(i)); break;
        case K_RET:
#ifdef JIT_THREADED
            if (flatStack(sz)) { syncCC(); pop4(T0, 4 + i.imm); a.jmpAbs(stLookup); break; }
#endif
            spAt(0); gload(sz, T3); spAdd(sz + int(i.imm)); syncCC(); a.mov(T0, T3); a.jmpAbs(stLookup); break;
        case K_JMPI: case K_CALLI: {
            Reg s;
            if (i.src == O_MEM) { addr(i); gload(sz, T3); s = T3; } else s = getZ(T3, sz, i.sreg);
            if (i.kind == K_CALLI) { a.st32(off(js.tmp2), s); a.movi(T3, i.next); pushR(sz, T3); syncCC(); a.ld32(T0, off(js.tmp2)); }
            else { syncCC(); a.mov(T0, s); }
            a.jmpAbs(stLookup); break;
        }
        case K_JCC: {
            CC r = condAny(i.op);
            if (ccDirty && r.a != T0 && (r.imm || r.b != T0) && true) syncCC();        // (sti32 leaves T registers alone)
            else syncCC();
            Label& t = label();
#ifdef JIT_THREADED
            {   // both ways straight on to their blocks, when they're in this page
                const uint32_t to[2] = { jumpTarget(i), i.next };
                if (inPage(to[0]) && inPage(to[1])) {
                    br(r, t);
                    uint8_t* site[2]; a.bothPatchable(site[0], site[1]);
                    t.refs.clear();
                    for (int k = 0; k < 2; k++) linkSite(site[k], to[k]);
                    break;
                }
            }
#endif
            br(r, t); exitTo(i.next);
            a.bind(t); exitTo(jumpTarget(i)); break;
        }
        case K_SETCC:
            set(condAny(i.op), T3);
            if (i.dst == O_REG) setReg(1, i.dreg, T3); else { addr(i); gstore(1, T3); }
            break;
        case K_LOOP: {
            Label& no = label(); Label& yes = label();
            if (i.op < 2) set(cond(4), T3);
            if (i.op == 3) { if (i.as16) a.uxth(T0, G(1)); else a.mov(T0, G(1)); syncCC(); a.cbri(AsmHost::EQ, T0, 0, yes); }
            else {
                a.subi(T0, G(1), 1);
                if (i.as16) { a.ins16(G(1), T0); a.uxth(T0, T0); } else a.mov(G(1), T0);
                syncCC();
                a.cbri(AsmHost::EQ, T0, 0, no);
                if (i.op < 2) a.cbri(i.op == 1 ? AsmHost::NE : AsmHost::EQ, T3, 0, yes); else a.jmp(yes);
            }
            a.bind(no); exitTo(i.next);
            a.bind(yes); exitTo(jumpTarget(i)); break;
        }
        case K_CWDE: if (sz == 4) a.sxth(G(0), G(0)); else { a.sxtb(T0, G(0)); a.ins16(G(0), T0); } break;
        case K_CDQ: if (sz == 4) a.sari(G(2), G(0), 31); else { a.sxth(T0, G(0)); a.sari(T0, T0, 16); a.ins16(G(2), T0); } break;
        case K_BT: genBT(i); break;
        case K_BSWAP: a.bswap(G(i.dreg)); break;
        case K_BSF: case K_BSR: {
            Label& z = label();
            if (i.src == O_MEM) { addr(i); gload(4, T3); } else a.mov(T3, G(i.sreg));
            a.cbri(AsmHost::EQ, T3, 0, z);
            if (i.kind == K_BSF) a.ctz(G(i.dreg), T3); else a.bsr(G(i.dreg), T3);
            a.bind(z);
            if (i.live) { a.mov(CCD, T3); setCC(CC_LOGIC, 4); }
            break;
        }
        case K_STR: genStr(i); break;
        case K_SAHF: genSahf(i); break;
        case K_LOADSEG:
            if (i.src == O_MEM) { addr(i); gload(2, T0); } else a.uxth(T0, G(i.sreg));
            segLoad(i.op); leaveIf(i); break;
        case K_POPSEG: spAt(0); gload(2, T0); segLoad(i.op); a.st32(off(js.tmp), T2); spAdd(sz); a.ld32(T2, off(js.tmp)); leaveIf(i); break;
        case K_LXS:
            addr(i); gload(sz, T3); a.st32(off(js.tmp), T3);
            if (i.as16) { ea(i, T0); a.addi(T0, T0, uint32_t(sz)); a.uxth(T0, T0); segAdd(i.seg); } else a.addi(T0, T0, uint32_t(sz));
            gload(2, T0); segLoad(i.op); a.ld32(T3, off(js.tmp)); setReg(sz, i.dreg, T3); leaveIf(i); break;
        case K_IN: a.uxth(T0, G(2)); a.movi(T1, uint32_t(sz)); a.callAbs(stIn); a.cbri(AsmHost::EQ, T2, 1, bail()); setReg(sz, 0, T1); leaveIf(i); break;
        case K_OUT: a.uxth(T0, G(2)); a.mov(T1, G(0)); a.movi(T2, uint32_t(sz)); a.callAbs(stOut); a.cbri(AsmHost::EQ, T2, 1, bail()); leaveIf(i); break;
        case K_PUSHA: for (int k = 0; k < 8; k++) { spAt(-sz * (k + 1)); gstore(sz, G(k)); } spAdd(-8 * sz); break;
        case K_POPA: for (int k = 7; k >= 0; k--) if (k != 4) { spAt((7 - k) * sz); gload(sz, T3); setReg(sz, k, T3); } spAdd(8 * sz); break;
        case K_PUSHF: toFlags(); a.ld32(T3, off(c.eflags)); a.andi(T3, T3, 0x003C7FD5u); a.ori(T3, T3, 2); pushR(sz, T3); break;
        case K_CLI: a.andi32m(off(c.eflags), ~uint32_t(CpuX86::IF)); break;
        case K_RDTSC: a.callAbs(stTsc); a.cbri(AsmHost::NE, T0, 0, bail()); break;
        case K_BTMEM: {
            const bool others = (i.live & F_C) && (i.live & ~F_C);
            if (others) toFlags();
            a.mov(T1, G(i.sreg)); a.movi(T0, 1); a.shlv(T0, T0); a.st32(off(js.tmp), T0);
            ea(i, T0); a.sari(T1, G(i.sreg), 5); a.leaBI(T0, T0, T1, 2, 0); segAdd(i.seg);
            if (i.op) {
                probeW(4); a.hload(4, T3); a.ld32(T2, off(js.tmp));
                if (i.op == 1) a.or_(T2, T2, T3); else if (i.op == 2) { a.not_(T2); a.and_(T2, T2, T3); } else a.xor_(T2, T2, T3);
                a.hstore(4, T2);
            } else gload(4, T3);
            if (!(i.live & F_C)) break;
            a.ld32(T0, off(js.tmp)); a.and_(T0, T0, T3); a.cseti(AsmHost::NE, T2, T0, 0);
            if (others) { a.ld32(T1, off(c.eflags)); a.andi(T1, T1, ~F_C); a.or_(T1, T1, T2); a.st32(off(c.eflags), T1); }
            else { a.mov(CCS, T2); setCC(CC_CO, 4); }
            break;
        }
        case K_XADD:
            if (i.dst == O_MEM) { addr(i); probeW(4); a.hload(4, T3); a.add(T2, T3, G(i.sreg)); a.hstore(4, T2); }
            else { a.mov(T3, G(i.dreg)); a.add(T2, T3, G(i.sreg)); }
            a.mov(T0, G(i.sreg)); a.mov(G(i.sreg), T3);
            if (i.dst == O_REG) a.mov(G(i.dreg), T2);
            if (i.live) { a.mov(CCS, T0); a.mov(CCD, T2); setCC(CC_ADD, 4); }
            break;
        case K_CMPXCHG: {
            Label& no = label(); Label& done = label();
            if (i.dst == O_MEM) { addr(i); probeW(4); a.hload(4, T3); } else a.mov(T3, G(i.dreg));
            a.sub(T2, G(0), T3);
            a.cbr(AsmHost::NE, G(0), T3, no);
            if (i.dst == O_MEM) a.hstore(4, G(i.sreg)); else a.mov(G(i.dreg), G(i.sreg));
            a.jmp(done); a.bind(no); a.mov(G(0), T3); a.bind(done);
            if (i.live) { a.mov(CCS, T3); a.mov(CCD, T2); setCC(CC_SUB, 4); }
            break;
        }
        case K_FPU: genFpu(i); break;
        case K_MMX: genMmx(i); break;
        case K_CF:
            if (!(i.live & F_C)) break;
            if (i.live & ~F_C) {
                toFlags();
                if (i.op == 0) a.andi32m(off(c.eflags), ~F_C); else if (i.op == 1) a.ori32m(off(c.eflags), F_C);
                else { a.ld32(T0, off(c.eflags)); a.xori(T0, T0, F_C); a.st32(off(c.eflags), T0); }
            } else {
                if (i.op == 2) { set(cond(3), T0); a.mov(CCS, T0); } else a.movi(CCS, i.op);
                setCC(CC_CO, 4);
            }
            break;
        case K_DF: if (i.op) a.ori32m(off(c.eflags), CpuX86::DF); else a.andi32m(off(c.eflags), ~uint32_t(CpuX86::DF)); break;
        }
    }

    // ---- a whole block
    std::vector<Insn> ins;
    std::vector<Block::Range> looked;
    Block* translate(uint32_t lin, uint32_t phys, uint32_t mode) {
        (void)lin;
        if (size_t(buf + bufSize - a.p) < (128u << 10)) { dropAll(); mode = js.mode = calcMode(); }
        const uint32_t pg = phys >> 12, po = phys & 0xFFF, eip0 = c.eip;
        const uint8_t* page = c.rdMap[pg];
        gMode = mode; gStart = eip0; gOff = po;
        ins.clear();
        std::vector<Block::Range> soft;
        looked.clear();
        uint64_t chunks = 0;
        uint32_t e = eip0;
        while (int(ins.size()) < X86Jit::blockMax) {
            uint32_t o = po + (e - eip0);
            if (o >= 0x1000) break;
            Insn i;
            if (!decode(i, e, page + o, int(0x1000 - o), mode)) break;
            chunks |= (1ull << (o >> 6)) | (1ull << ((o + (i.next - e) - 1) >> 6));
            // Operands the program keeps patching are read as the code runs.
            const PageInfo* pi = pg < pages.size() ? pages[pg] : nullptr;
            if (pi && !pi->patched.empty()) {
                auto often = [&](uint32_t at) { uint8_t n = 0; for (uint32_t k = at; k < at + 4 && k < 0x1000; k++) n = std::max(n, pi->patched[k]); return n >= 2; };
                if (i.dispAt && !i.as16 && often(o + i.dispAt) && i.kind != K_FALL && i.kind != K_ENDFALL) { i.softDisp = page + o + i.dispAt; soft.push_back({ uint16_t(o + i.dispAt), 4 }); }
                if (i.immAt && i.sz == 4 && i.src == O_IMM && ((i.kind == K_ALU) || (i.kind == K_MOV && i.dst == O_REG)) && often(o + i.immAt)) { i.softImm = page + o + i.immAt; soft.push_back({ uint16_t(o + i.immAt), 4 }); }
            }
            ins.push_back(i);
            e = i.next;
            if (i.ends) break;
        }
        if (ins.empty()) return nullptr;
        // Flags needed at the end, then backwards.
        const Insn& last = ins.back();
        uint32_t live;
        auto wanted = [&](uint32_t to) { return flagsWanted(to, eip0, po, page, mode, chunks, 0); };
        switch (last.ends ? last.kind : K_NOP) {
        case K_JMP: case K_CALL: live = wanted(jumpTarget(last)); break;
        case K_JCC: case K_LOOP: live = wanted(jumpTarget(last)) | wanted(last.next); break;
        case K_NOP: live = wanted(last.next); break;
        default: live = F_ALL; break;
        }
        for (size_t k = ins.size(); k-- > 0;) {
            Insn& i = ins[k];
            i.live = live;
            bool toFall = false;
            if ((i.kind == K_SHIFT || i.kind == K_SHXD) && i.src == O_REG) toFall = i.kind == K_SHIFT ? !live && i.op < 2 && i.sz != 4 : live || i.dst == O_MEM;
            if ((i.kind == K_IMUL || i.kind == K_MUL) && (live & (F_C | F_O))) toFall = true;
            if (toFall) { i.kind = K_FALL; i.use = F_ALL; i.def = 0; i.cost = 0; i.modeChange = false; }
            live = (live & ~i.def) | i.use;
        }
        // Clocks, with a simple idea of the Pentium's two pipes.
        uint32_t cost = 0; bool open = false; int prevDst = -1;
        for (const Insn& i : ins) {
            bool simple = i.cost == 1 && i.kind != K_FALL;
            bool dep = prevDst >= 0 && (i.base == prevDst || i.index == prevDst || (i.src == O_REG && (i.sz == 1 ? i.sreg & 3 : i.sreg) == prevDst) || (i.dst == O_REG && (i.sz == 1 ? i.dreg & 3 : i.dreg) == prevDst));
            if (simple && open && !dep) { open = false; prevDst = -1; continue; }
            cost += i.cost; open = simple;
            prevDst = i.dst == O_REG ? (i.sz == 1 ? i.dreg & 3 : i.dreg) : -1;
        }
        if (!cost) cost = 1;

        writable(true);
        labels.clear(); later.clear(); newLinks.clear(); leaveLabel = nullptr; fuse.on = false;
        curCC = -1; ccDirty = false;
        curTop = memTop = modeTop = int((mode >> M_TOP) & 7); memset(fk, FK_NONE, sizeof fk);
        Block* b = new Block;
        b->phys = phys; b->eip = eip0; b->mode = mode & ((1u << M_GEN) - 1); b->code = a.p; b->chunks = chunks;
        b->made.push_back({ uint16_t(po), uint16_t(ins.back().next - eip0) });
        for (auto& r : looked) if (r.at < po || r.at + r.len > po + (ins.back().next - eip0)) b->made.push_back(r);
        b->soft = std::move(soft);
        b->cost = int32_t(cost);
        Label& dead = label();
        a.charge(off(js.cycles), cost, dead);
        if (mode & M_CSLIM) {
            Label& lim = label();
            a.cbrm(AsmHost::ULT, off(c.seg[CpuX86::CS].hi), ins.back().next - 1, lim);
            later.push_back([this, &lim, eip0] { a.bind(lim); a.sti32(off(c.eip), eip0); a.movi(T0, X_INTERPRET); a.jmpAbs(stExit); });
        }
        for (size_t k = 0; k < ins.size(); k++) {
            const Insn& i = ins[k];
            cur = &i; bailLabel = nullptr;
            fuseNext = false;
            if (k + 1 < ins.size() && ((i.kind == K_ALU && i.op == 7) || i.kind == K_TEST)) {
                const Insn& n = ins[k + 1];
                if ((n.kind == K_JCC || (n.kind == K_SETCC && n.dst == O_REG)) && !n.live && canFuse(n.op, i.kind == K_TEST, i.src == O_IMM && !(i.imm & maskOf(i.sz)))) fuseNext = true;
            }
            genInsn(i);
        }
        if (!ins.back().ends) { leaveTop(); syncCC(); exitTo(ins.back().next); }
        for (size_t k = 0; k < later.size(); k++) { auto fn = later[k]; fn(); }
        b->deadStub = a.p;
        a.bind(dead);
        a.sti32(off(c.eip), eip0); a.movi(T0, X_DISPATCH); a.jmpAbs(stExit);
        for (uint32_t id : newLinks) links[id].from = b;
        a.p = align(a.p);
        AsmHost::flushCache(b->code, a.p);
        writable(false);

        nBlocks++; nInsns += ins.size();
        all.push_back(b);
        table[hashOf(phys)].push_back(b);
        if (pages.size() < c.mapPages) pages.resize(c.mapPages, nullptr);
        if (!pages[pg]) pages[pg] = new PageInfo;
        PageInfo& pi = *pages[pg];
        if (!pi.chunks) c.dropWriteEntries();              // writes to this page go the slow way from now on
        pi.chunks |= chunks; pi.blocks.push_back(b); pi.add(*b);
        return b;
    }
