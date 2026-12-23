// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 80386/80486: segment loading, protected-mode control transfers,
// interrupts and exceptions, IRET, task switching and the system
// instructions (LGDT, LLDT, LAR...).
#include "i386.h"

static inline uint32_t descBase(uint32_t lo, uint32_t hi) { return (lo >> 16) | ((hi & 0xFF) << 16) | (hi & 0xFF000000u); }
static inline uint32_t descLimit(uint32_t lo, uint32_t hi) {
    uint32_t l = (lo & 0xFFFF) | (hi & 0xF0000);
    return (hi & 0x800000) ? (l << 12) | 0xFFF : l;
}
static inline int descDpl(uint32_t hi) { return int((hi >> 13) & 3); }
static inline bool descPresent(uint32_t hi) { return (hi & 0x8000) != 0; }
static inline bool descS(uint32_t hi) { return (hi & 0x1000) != 0; }
static inline bool descCode(uint32_t hi) { return (hi & 0x800) != 0; }
static inline int descType(uint32_t hi) { return int((hi >> 8) & 0xF); }

uint32_t CpuX86::descAddr(uint16_t sel) {
    const Table& t = (sel & 4) ? ldtr : gdtr;
    return t.base + (sel & 0xFFF8);
}

bool CpuX86::readDesc(uint16_t sel, uint32_t& lo, uint32_t& hi) {
    const Table& t = (sel & 4) ? ldtr : gdtr;
    if ((sel & 4) && (ldtr.sel & 0xFFFC) == 0) return false;
    if ((uint32_t(sel & 0xFFF8) + 7) > t.limit) return false;
    uint32_t a = t.base + (sel & 0xFFF8);
    lo = srd32(a); hi = srd32(a + 4);
    return true;
}

void CpuX86::setAccessed(uint16_t sel, uint32_t hi) {
    if (hi & 0x100) return;
    uint32_t a = descAddr(sel) + 5;
    swr8(a, uint8_t((hi >> 8) | 1));
}

void CpuX86::segFromDesc(Seg& g, uint16_t sel, uint32_t lo, uint32_t hi) {
    g.sel = sel;
    g.base = descBase(lo, hi);
    g.limit = descLimit(lo, hi);
    g.acc = uint8_t(hi >> 8) | 1;
    g.big = (hi & 0x400000) != 0;
    g.g = (hi & 0x800000) != 0;
    g.valid = true;
    if (descCode(hi)) { g.rd = (hi & 0x200) != 0; g.wr = false; g.lo = 0; g.hi = g.limit; }
    else {
        g.rd = true; g.wr = (hi & 0x200) != 0;
        if (hi & 0x400) { g.lo = g.limit + 1; g.hi = g.big ? 0xFFFFFFFFu : 0xFFFF; }
        else { g.lo = 0; g.hi = g.limit; }
    }
}

void CpuX86::setSegCache(int s, uint16_t sel, uint32_t base, uint32_t limit, uint8_t acc, bool big, bool gran) {
    Seg& g = seg[s];
    if (!(acc & 0x80) && (sel & 0xFFFC) == 0 && !(eflags & VM) && pmode()) {
        g.sel = sel; g.base = base; g.limit = limit; g.lo = 1; g.hi = 0; g.acc = acc; g.rd = g.wr = false; g.valid = false; return;
    }
    uint32_t hi = (uint32_t(acc) << 8) | (big ? 0x400000u : 0) | (base & 0xFF000000u) | ((base >> 16) & 0xFF);
    uint32_t lo = (base << 16);
    segFromDesc(g, sel, lo, hi);
    g.limit = limit; g.g = gran;
    if (acc & 0x08) { g.lo = 0; g.hi = limit; }
    else if (acc & 0x04) { g.lo = limit + 1; g.hi = big ? 0xFFFFFFFFu : 0xFFFF; }
    else { g.lo = 0; g.hi = limit; }
    g.acc = acc;
    if (s == CS) fetchCodePageTag = 1;
}

static void v86Seg(CpuX86::Seg& g, uint16_t sel, bool code) {
    g.sel = sel; g.base = uint32_t(sel) << 4; g.limit = 0xFFFF; g.lo = 0; g.hi = 0xFFFF;
    g.acc = code ? 0xFB : 0xF3; g.big = false; g.g = false; g.rd = g.wr = true; g.valid = true;
}

static void nullSeg(CpuX86::Seg& g, uint16_t sel) {
    g.sel = sel; g.base = 0; g.limit = 0; g.lo = 1; g.hi = 0; g.acc = 0; g.rd = g.wr = false; g.valid = false;
}

void CpuX86::loadSeg(int s, uint16_t sel) {
    Seg& g = seg[s];
    if (!pmode()) {
        g.sel = sel; g.base = uint32_t(sel) << 4; g.rd = g.wr = true; g.valid = true;
        if (s == CS) fetchCodePageTag = 1;
        return;
    }
    if (v86()) { v86Seg(g, sel, s == CS); if (s == CS) fetchCodePageTag = 1; return; }
    uint32_t lo, hi;
    int rpl = sel & 3;
    if (s == SS) {
        if ((sel & 0xFFFC) == 0) fault(13, 0);
        if (!readDesc(sel, lo, hi)) fault(13, sel & 0xFFFC);
        if (rpl != cpl || descDpl(hi) != cpl || !descS(hi) || descCode(hi) || !(hi & 0x200)) fault(13, sel & 0xFFFC);
        if (!descPresent(hi)) fault(12, sel & 0xFFFC);
    } else {
        if ((sel & 0xFFFC) == 0) { nullSeg(g, sel); return; }
        if (!readDesc(sel, lo, hi)) fault(13, sel & 0xFFFC);
        if (!descS(hi) || (descCode(hi) && !(hi & 0x200))) fault(13, sel & 0xFFFC);
        bool conforming = descCode(hi) && (hi & 0x400);
        if (!conforming && (descDpl(hi) < cpl || descDpl(hi) < rpl)) fault(13, sel & 0xFFFC);
        if (!descPresent(hi)) fault(11, sel & 0xFFFC);
    }
    setAccessed(sel, hi);
    segFromDesc(g, sel, lo, hi);
}

void CpuX86::clearDataSegsForCpl() {
    static const int segs[4] = { ES, DS, FS, GS };
    for (int s : segs) {
        Seg& g = seg[s];
        if (!g.valid) continue;
        bool code = (g.acc & 0x08) != 0, conforming = code && (g.acc & 0x04);
        int dpl = (g.acc >> 5) & 3;
        if ((!code || !conforming) && dpl < cpl) nullSeg(g, 0);
    }
}

void CpuX86::loadCr0(uint32_t v) {
    uint32_t mask = model >= M486
        ? (CR0_PE | CR0_MP | CR0_EM | CR0_TS | CR0_NE | CR0_WP | CR0_AM | CR0_NW | CR0_CD | CR0_PG)
        : (CR0_PE | CR0_MP | CR0_EM | CR0_TS | CR0_ET | CR0_PG);
    if ((v & CR0_PG) && !(v & CR0_PE)) fault(13, 0);
    if (model >= M586 && (v & CR0_NW) && !(v & CR0_CD)) fault(13, 0);
    uint32_t old = cr0;
    cr0 = (v & mask) | (model >= M486 ? CR0_ET : (cr0 & ~mask & CR0_ET));
    if (model < M486) cr0 |= 0x7FFFFFE0u & 0;   // reserved bits read as written on the 386EX
    if ((old ^ cr0) & (CR0_PG | CR0_WP | CR0_PE)) flushTlb();
    if (!(cr0 & CR0_PE) && (old & CR0_PE)) {
        for (auto& g : seg) { g.rd = g.wr = true; g.valid = true; }
        setCpl(0);
    }
}

void CpuX86::tssStack(int dpl, uint16_t& ss, uint32_t& esp) {
    bool t32 = (tr.acc & 0x08) != 0;
    if (t32) {
        uint32_t off = 4 + dpl * 8;
        if (off + 7 > tr.limit) fault(10, tr.sel & 0xFFFC);
        esp = srd32(tr.base + off);
        ss = srd16(tr.base + off + 4);
    } else {
        uint32_t off = 2 + dpl * 4;
        if (off + 3 > tr.limit) fault(10, tr.sel & 0xFFFC);
        esp = srd16(tr.base + off);
        ss = srd16(tr.base + off + 2);
    }
}

bool CpuX86::ioAllowed(uint16_t port, int size) {
    int t = tr.acc & 0x0F;
    if (t != 0x9 && t != 0xB) return false;
    if (tr.limit < 0x67) return false;
    uint32_t base = srd16(tr.base + 0x66);
    uint32_t off = base + (port >> 3);
    if (off + 1 > tr.limit) return false;
    uint32_t bits = srd16(tr.base + off);
    uint32_t mask = ((1u << size) - 1) << (port & 7);
    return (bits & mask) == 0;
}

// ---------------------------------------------------------------- far JMP / CALL

void CpuX86::farJump(uint16_t sel, uint32_t off, bool call, int sz) {
    if (!os32 && sz == 2) off &= 0xFFFF;
    if (!pmode() || v86()) {
        if (off > (v86() ? 0xFFFFu : seg[CS].hi)) fault(13, 0);
        if (call) {
            uint32_t s0 = sp(), m = spMask();
            wrSz(SS, (s0 - sz) & m, sz, seg[CS].sel);
            wrSz(SS, (s0 - 2 * sz) & m, sz, eip);
            setSp(s0 - 2 * sz);
        }
        loadSeg(CS, sel);
        eip = off;
        return;
    }
    if ((sel & 0xFFFC) == 0) fault(13, 0);
    uint32_t lo, hi;
    if (!readDesc(sel, lo, hi)) fault(13, sel & 0xFFFC);
    int rpl = sel & 3, dpl = descDpl(hi);
    if (descS(hi)) {
        if (!descCode(hi)) fault(13, sel & 0xFFFC);
        if (hi & 0x400) { if (dpl > cpl) fault(13, sel & 0xFFFC); }
        else if (rpl > cpl || dpl != cpl) fault(13, sel & 0xFFFC);
        if (!descPresent(hi)) fault(11, sel & 0xFFFC);
        if (off > descLimit(lo, hi)) fault(13, 0);
        if (call) {
            uint32_t s0 = sp(), m = spMask();
            wrSz(SS, (s0 - sz) & m, sz, seg[CS].sel);
            wrSz(SS, (s0 - 2 * sz) & m, sz, eip);
            setSp(s0 - 2 * sz);
        }
        setAccessed(sel, hi);
        segFromDesc(seg[CS], uint16_t((sel & 0xFFFC) | cpl), lo, hi);
        fetchCodePageTag = 1;
        eip = off;
        return;
    }
    int type = descType(hi);
    switch (type) {
    case 1: case 9: case 5: {
        if (dpl < cpl || dpl < rpl) fault(13, sel & 0xFFFC);
        if (!descPresent(hi)) fault(11, sel & 0xFFFC);
        if (type == 5) {
            uint16_t tsel = uint16_t(lo >> 16);
            if (tsel & 4) fault(13, tsel & 0xFFFC);
            uint32_t tlo, thi;
            if (!readDesc(tsel, tlo, thi)) fault(13, tsel & 0xFFFC);
            int tt = descType(thi);
            if (descS(thi) || (tt != 1 && tt != 9)) fault(13, tsel & 0xFFFC);
            if (!descPresent(thi)) fault(11, tsel & 0xFFFC);
            taskSwitch(tsel, tlo, thi, call ? TS_CALL : TS_JMP);
        } else taskSwitch(sel, lo, hi, call ? TS_CALL : TS_JMP);
        return;
    }
    case 4: case 12: {
        if (dpl < cpl || dpl < rpl) fault(13, sel & 0xFFFC);
        if (!descPresent(hi)) fault(11, sel & 0xFFFC);
        uint16_t csel = uint16_t(lo >> 16);
        int gsz = type == 12 ? 4 : 2;
        uint32_t goff = (lo & 0xFFFF) | (gsz == 4 ? (hi & 0xFFFF0000u) : 0);
        int params = int(hi & 0x1F);
        if ((csel & 0xFFFC) == 0) fault(13, 0);
        uint32_t clo, chi;
        if (!readDesc(csel, clo, chi)) fault(13, csel & 0xFFFC);
        int cdpl = descDpl(chi);
        if (!descS(chi) || !descCode(chi) || cdpl > cpl) fault(13, csel & 0xFFFC);
        if (!descPresent(chi)) fault(11, csel & 0xFFFC);
        bool conforming = (chi & 0x400) != 0;
        if (!call) {
            if (!conforming && cdpl != cpl) fault(13, csel & 0xFFFC);
            if (goff > descLimit(clo, chi)) fault(13, 0);
            setAccessed(csel, chi);
            segFromDesc(seg[CS], uint16_t((csel & 0xFFFC) | cpl), clo, chi);
            fetchCodePageTag = 1;
            eip = goff;
            return;
        }
        if (!conforming && cdpl < cpl) {
            // Call to an inner privilege level: switch stacks.
            uint16_t nss; uint32_t nesp;
            tssStack(cdpl, nss, nesp);
            if ((nss & 0xFFFC) == 0) fault(10, 0);
            uint32_t slo, shi;
            if (!readDesc(nss, slo, shi)) fault(10, nss & 0xFFFC);
            if ((nss & 3) != cdpl || descDpl(shi) != cdpl || !descS(shi) || descCode(shi) || !(shi & 0x200)) fault(10, nss & 0xFFFC);
            if (!descPresent(shi)) fault(12, nss & 0xFFFC);
            if (goff > descLimit(clo, chi)) fault(13, 0);
            uint32_t par[32];
            uint32_t s0 = sp();
            for (int i = 0; i < params; i++) par[i] = rdSz(SS, (s0 + i * gsz) & spMask(), gsz);
            Seg oldSs = seg[SS], oldCs = seg[CS];
            uint32_t oldEsp = r[ESP]; int oldCpl = cpl;
            try {
                setCpl(cdpl);
                segFromDesc(seg[SS], nss, slo, shi);
                if (!seg[SS].big) nesp &= 0xFFFF;
                r[ESP] = nesp;
                push(oldSs.sel, gsz);
                push(oldEsp, gsz);
                for (int i = params - 1; i >= 0; i--) push(par[i], gsz);
                push(oldCs.sel, gsz);
                push(eip, gsz);
            } catch (...) {
                seg[SS] = oldSs; r[ESP] = oldEsp; setCpl(oldCpl);
                throw;
            }
            setAccessed(nss, shi);
            setAccessed(csel, chi);
            segFromDesc(seg[CS], uint16_t((csel & 0xFFFC) | cdpl), clo, chi);
            fetchCodePageTag = 1;
            eip = goff;
            return;
        }
        if (goff > descLimit(clo, chi)) fault(13, 0);
        uint32_t s0 = sp(), m = spMask();
        wrSz(SS, (s0 - gsz) & m, gsz, seg[CS].sel);
        wrSz(SS, (s0 - 2 * gsz) & m, gsz, eip);
        setSp(s0 - 2 * gsz);
        setAccessed(csel, chi);
        segFromDesc(seg[CS], uint16_t((csel & 0xFFFC) | cpl), clo, chi);
        fetchCodePageTag = 1;
        eip = goff;
        return;
    }
    default: fault(13, sel & 0xFFFC);
    }
}

// ---------------------------------------------------------------- far RET

void CpuX86::farReturn(int sz, uint32_t extra) {
    if (!pmode() || v86()) {
        uint32_t off = peek(sz, 0);
        uint16_t sel = uint16_t(peek(sz, sz));
        if (off > (v86() ? 0xFFFFu : seg[CS].hi)) fault(13, 0);
        setSp(sp() + 2 * sz + extra);
        loadSeg(CS, sel);
        eip = off;
        return;
    }
    uint32_t off = peek(sz, 0);
    uint16_t sel = uint16_t(peek(sz, sz));
    if ((sel & 0xFFFC) == 0) fault(13, 0);
    uint32_t lo, hi;
    if (!readDesc(sel, lo, hi)) fault(13, sel & 0xFFFC);
    int rpl = sel & 3, dpl = descDpl(hi);
    if (!descS(hi) || !descCode(hi) || rpl < cpl) fault(13, sel & 0xFFFC);
    if ((hi & 0x400) ? dpl > rpl : dpl != rpl) fault(13, sel & 0xFFFC);
    if (!descPresent(hi)) fault(11, sel & 0xFFFC);
    if (rpl == cpl) {
        if (off > descLimit(lo, hi)) fault(13, 0);
        setSp(sp() + 2 * sz + extra);
        setAccessed(sel, hi);
        segFromDesc(seg[CS], sel, lo, hi);
        fetchCodePageTag = 1;
        eip = off;
        return;
    }
    uint32_t nesp = peek(sz, 2 * sz + extra);
    uint16_t nss = uint16_t(peek(sz, 3 * sz + extra));
    if ((nss & 0xFFFC) == 0) fault(13, 0);
    uint32_t slo, shi;
    if (!readDesc(nss, slo, shi)) fault(13, nss & 0xFFFC);
    if ((nss & 3) != rpl || descDpl(shi) != rpl || !descS(shi) || descCode(shi) || !(shi & 0x200)) fault(13, nss & 0xFFFC);
    if (!descPresent(shi)) fault(12, nss & 0xFFFC);
    if (off > descLimit(lo, hi)) fault(13, 0);
    setAccessed(sel, hi);
    setAccessed(nss, shi);
    setCpl(rpl);
    segFromDesc(seg[CS], sel, lo, hi);
    fetchCodePageTag = 1;
    segFromDesc(seg[SS], nss, slo, shi);
    if (sz == 2) nesp &= 0xFFFF;
    setSp(nesp + extra);
    if (seg[SS].big) r[ESP] = nesp + extra;
    eip = off;
    clearDataSegsForCpl();
}

// ---------------------------------------------------------------- IRET

void CpuX86::iret(int sz) {
    if (model >= M586) nmiBlocked = false;
    if (!pmode()) {
        uint32_t off = peek(sz, 0);
        uint16_t sel = uint16_t(peek(sz, sz));
        uint32_t fl = peek(sz, 2 * sz);
        if (off > seg[CS].hi) fault(13, 0);
        setSp(sp() + 3 * sz);
        loadSeg(CS, sel);
        eip = off;
        uint32_t m = CF | PF | AF | ZF | SF | TF | IF | DF | OF | IOPL | NT | (eflagsMask & (AC | ID | RF));
        if (sz == 2) m &= 0xFFFF;
        eflags = (eflags & ~m) | (fl & m) | 2;
        return;
    }
    if (v86()) {
        bool virt = iopl() < 3;
        if (virt && (!vme() || sz != 2)) fault(13, 0);
        uint32_t off = peek(sz, 0);
        uint16_t sel = uint16_t(peek(sz, sz));
        uint32_t fl = peek(sz, 2 * sz);
        if (off > 0xFFFF) fault(13, 0);
        if (virt && ((fl & TF) || ((fl & IF) && (eflags & VIP)))) fault(13, 0);
        setSp(sp() + 3 * sz);
        loadSeg(CS, sel);
        eip = off;
        uint32_t m = CF | PF | AF | ZF | SF | TF | IF | DF | OF | NT | (eflagsMask & (AC | ID | RF));
        if (sz == 2) m &= 0xFFFF;
        if (virt) { m &= ~uint32_t(IF); setF(VIF, (fl & IF) != 0); }
        eflags = (eflags & ~m) | (fl & m) | 2;
        return;
    }
    if (eflags & NT) {
        uint16_t back = srd16(tr.base);
        if (back & 4) fault(10, back & 0xFFFC);
        uint32_t lo, hi;
        if (!readDesc(back, lo, hi)) fault(10, back & 0xFFFC);
        int t = descType(hi);
        if (descS(hi) || (t != 3 && t != 0xB)) fault(10, back & 0xFFFC);
        if (!descPresent(hi)) fault(11, back & 0xFFFC);
        taskSwitch(back, lo, hi, TS_IRET);
        return;
    }
    uint32_t off = peek(sz, 0);
    uint16_t sel = uint16_t(peek(sz, sz));
    uint32_t fl = peek(sz, 2 * sz);
    if (sz == 4 && (fl & VM) && cpl == 0) {
        // Return to virtual-8086 mode.
        uint32_t nesp = peek(4, 12);
        uint16_t nss = uint16_t(peek(4, 16));
        uint16_t nes = uint16_t(peek(4, 20)), nds = uint16_t(peek(4, 24));
        uint16_t nfs = uint16_t(peek(4, 28)), ngs = uint16_t(peek(4, 32));
        eflags = (fl & (eflagsMask | 0x2)) | 2;
        v86Seg(seg[CS], sel, true);
        fetchCodePageTag = 1;
        v86Seg(seg[SS], nss, false);
        v86Seg(seg[ES], nes, false); v86Seg(seg[DS], nds, false);
        v86Seg(seg[FS], nfs, false); v86Seg(seg[GS], ngs, false);
        r[ESP] = nesp;
        eip = off & 0xFFFF;
        setCpl(3);
        return;
    }
    if ((sel & 0xFFFC) == 0) fault(13, 0);
    uint32_t lo, hi;
    if (!readDesc(sel, lo, hi)) fault(13, sel & 0xFFFC);
    int rpl = sel & 3, dpl = descDpl(hi);
    if (!descS(hi) || !descCode(hi) || rpl < cpl) fault(13, sel & 0xFFFC);
    if ((hi & 0x400) ? dpl > rpl : dpl != rpl) fault(13, sel & 0xFFFC);
    if (!descPresent(hi)) fault(11, sel & 0xFFFC);
    if (off > descLimit(lo, hi)) fault(13, 0);
    // Which flags this privilege level may change.
    uint32_t m = CF | PF | AF | ZF | SF | TF | DF | OF | NT | (eflagsMask & (AC | ID | RF));
    if (cpl == 0) m |= IOPL | IF | (eflagsMask & (VIF | VIP));
    else if (cpl <= iopl()) m |= IF;
    if (sz == 2) m &= 0xFFFF;
    if (rpl == cpl) {
        setSp(sp() + 3 * sz);
        setAccessed(sel, hi);
        segFromDesc(seg[CS], sel, lo, hi);
        fetchCodePageTag = 1;
        eip = off;
        eflags = (eflags & ~m) | (fl & m) | 2;
        return;
    }
    uint32_t nesp = peek(sz, 3 * sz);
    uint16_t nss = uint16_t(peek(sz, 4 * sz));
    if ((nss & 0xFFFC) == 0) fault(13, 0);
    uint32_t slo, shi;
    if (!readDesc(nss, slo, shi)) fault(13, nss & 0xFFFC);
    if ((nss & 3) != rpl || descDpl(shi) != rpl || !descS(shi) || descCode(shi) || !(shi & 0x200)) fault(13, nss & 0xFFFC);
    if (!descPresent(shi)) fault(12, nss & 0xFFFC);
    setAccessed(sel, hi);
    setAccessed(nss, shi);
    eflags = (eflags & ~m) | (fl & m) | 2;
    setCpl(rpl);
    segFromDesc(seg[CS], sel, lo, hi);
    fetchCodePageTag = 1;
    segFromDesc(seg[SS], nss, slo, shi);
    if (seg[SS].big) r[ESP] = nesp; else r[ESP] = (r[ESP] & 0xFFFF0000u) | (nesp & 0xFFFF);
    eip = off;
    clearDataSegsForCpl();
}

// ---------------------------------------------------------------- interrupts

void CpuX86::deliver(int vec, int kind, bool hasErr, uint32_t err, uint32_t retEip) {
    halted = false;
    lastVector = vec;
    if (!pmode()) {
        if (uint32_t(vec) * 4 + 3 > idtr.limit) fault(13, uint32_t(vec) * 8 + 2);
        uint32_t a = idtr.base + vec * 4;
        uint16_t nip = lrd16(a), ncs = lrd16(a + 2);
        uint32_t s0 = sp(), m = spMask();
        wr16(SS, (s0 - 2) & m, uint16_t(readFlags()));
        wr16(SS, (s0 - 4) & m, seg[CS].sel);
        wr16(SS, (s0 - 6) & m, uint16_t(retEip));
        setSp(s0 - 6);
        eflags &= ~(IF | TF | AC | RF);
        loadSeg(CS, ncs);
        eip = nip;
        return;
    }
    int ext = (kind == INT_EXT || kind == INT_EXC) ? 1 : 0;
    if (kind == INT_EXC && excDepth >= 0 && excDepth != vec) ext = 1;
    if (kind == INT_EXC) ext = 0;
    if (kind == INT_EXT) ext = 1;
    uint32_t gerr = uint32_t(vec) * 8 + 2 + ext;
    if (uint32_t(vec) * 8 + 7 > idtr.limit) fault(13, gerr);
    uint32_t glo = srd32(idtr.base + vec * 8), ghi = srd32(idtr.base + vec * 8 + 4);
    int type = int((ghi >> 8) & 0x1F);
    if (type != 5 && type != 6 && type != 7 && type != 0xE && type != 0xF) fault(13, gerr);
    if (kind == INT_SOFT && descDpl(ghi) < cpl) fault(13, gerr);
    if (!descPresent(ghi)) fault(11, gerr);
    if (type == 5) {
        uint16_t tsel = uint16_t(glo >> 16);
        if (tsel & 4) fault(10, tsel & 0xFFFC);
        uint32_t tlo, thi;
        if (!readDesc(tsel, tlo, thi)) fault(10, tsel & 0xFFFC);
        int tt = descType(thi);
        if (descS(thi) || (tt != 1 && tt != 9)) fault(10, tsel & 0xFFFC);
        if (!descPresent(thi)) fault(11, tsel & 0xFFFC);
        eip = retEip;
        taskSwitch(tsel, tlo, thi, TS_INT, hasErr, err);
        return;
    }
    int gsz = (type & 8) ? 4 : 2;
    uint16_t csel = uint16_t(glo >> 16);
    uint32_t goff = (glo & 0xFFFF) | (gsz == 4 ? (ghi & 0xFFFF0000u) : 0);
    if ((csel & 0xFFFC) == 0) fault(13, ext);
    uint32_t clo, chi;
    if (!readDesc(csel, clo, chi)) fault(13, (csel & 0xFFFC) + ext);
    int cdpl = descDpl(chi);
    if (!descS(chi) || !descCode(chi) || cdpl > cpl) fault(13, (csel & 0xFFFC) + ext);
    if (!descPresent(chi)) fault(11, (csel & 0xFFFC) + ext);
    bool conforming = (chi & 0x400) != 0;
    uint32_t oldFlags = readFlags() | faultRf;
    if (kind == INT_EXT || kind == INT_EXC || kind == INT_SOFT || kind == INT_ICEBP) {}
    Seg oldSs = seg[SS], oldCs = seg[CS];
    uint32_t oldEsp = r[ESP]; int oldCpl = cpl;
    if (!conforming && cdpl < cpl) {
        uint16_t nss; uint32_t nesp;
        tssStack(cdpl, nss, nesp);
        if ((nss & 0xFFFC) == 0) fault(10, ext);
        uint32_t slo, shi;
        if (!readDesc(nss, slo, shi)) fault(10, (nss & 0xFFFC) + ext);
        if ((nss & 3) != cdpl || descDpl(shi) != cdpl || !descS(shi) || descCode(shi) || !(shi & 0x200)) fault(10, (nss & 0xFFFC) + ext);
        if (!descPresent(shi)) fault(12, (nss & 0xFFFC) + ext);
        bool fromV86 = v86();
        if (fromV86 && cdpl != 0) fault(13, (csel & 0xFFFC) + ext);
        if (goff > descLimit(clo, chi)) fault(13, ext);
        try {
            setCpl(cdpl);
            segFromDesc(seg[SS], nss, slo, shi);
            if (!seg[SS].big) nesp &= 0xFFFF;
            r[ESP] = nesp;
            if (fromV86) {
                push(seg[GS].sel, gsz); push(seg[FS].sel, gsz);
                push(seg[DS].sel, gsz); push(seg[ES].sel, gsz);
            }
            push(oldSs.sel, gsz);
            push(oldEsp, gsz);
            push(oldFlags, gsz);
            push(oldCs.sel, gsz);
            push(retEip, gsz);
            if (hasErr) push(err, gsz);
        } catch (...) {
            seg[SS] = oldSs; r[ESP] = oldEsp; setCpl(oldCpl);
            throw;
        }
        setAccessed(nss, shi);
        if (fromV86) {
            nullSeg(seg[GS], 0); nullSeg(seg[FS], 0); nullSeg(seg[DS], 0); nullSeg(seg[ES], 0);
        }
    } else {
        if (v86()) fault(13, (csel & 0xFFFC) + ext);
        if (!conforming && cdpl != cpl) fault(13, (csel & 0xFFFC) + ext);
        if (goff > descLimit(clo, chi)) fault(13, ext);
        uint32_t s0 = sp(), m = spMask();
        int n = hasErr ? 4 : 3;
        wrSz(SS, (s0 - gsz) & m, gsz, oldFlags);
        wrSz(SS, (s0 - 2 * gsz) & m, gsz, oldCs.sel);
        wrSz(SS, (s0 - 3 * gsz) & m, gsz, retEip);
        if (hasErr) wrSz(SS, (s0 - 4 * gsz) & m, gsz, err);
        setSp(s0 - n * gsz);
    }
    setAccessed(csel, chi);
    segFromDesc(seg[CS], uint16_t((csel & 0xFFFC) | cpl), clo, chi);
    fetchCodePageTag = 1;
    eip = goff;
    eflags &= ~(TF | NT | VM | RF);
    if (!(type & 1)) eflags &= ~IF;
}

// ---------------------------------------------------------------- task switch

void CpuX86::taskSwitch(uint16_t sel, uint32_t lo, uint32_t hi, int reason, bool hasErr, uint32_t err) {
    int ntype = descType(hi);
    bool n32 = (ntype & 8) != 0;
    uint32_t nbase = descBase(lo, hi), nlimit = descLimit(lo, hi);
    if (nlimit < (n32 ? 0x67u : 0x2Bu)) fault(10, sel & 0xFFFC);
    bool busy = (ntype & 2) != 0;
    if (reason == TS_IRET ? !busy : busy) fault(reason == TS_IRET ? 10 : 13, sel & 0xFFFC);

    // Read the whole new state first.
    uint32_t ncr3 = 0, neip, nfl, nr[8]; uint16_t nseg[6], nldt;
    if (n32) {
        ncr3 = srd32(nbase + 0x1C); neip = srd32(nbase + 0x20); nfl = srd32(nbase + 0x24);
        for (int i = 0; i < 8; i++) nr[i] = srd32(nbase + 0x28 + i * 4);
        for (int i = 0; i < 6; i++) nseg[i] = srd16(nbase + 0x48 + i * 4);
        nldt = srd16(nbase + 0x60);
    } else {
        neip = srd16(nbase + 0x0E); nfl = srd16(nbase + 0x10) | (eflags & 0xFFFF0000u & 0);
        for (int i = 0; i < 8; i++) nr[i] = 0xFFFF0000u | srd16(nbase + 0x12 + i * 2);
        for (int i = 0; i < 4; i++) nseg[i] = srd16(nbase + 0x22 + i * 2);
        nseg[FS] = nseg[GS] = 0;
        nldt = srd16(nbase + 0x2A);
    }

    // Save the current state into the old TSS.
    bool o32 = (tr.acc & 0x08) != 0;
    uint32_t ofl = readFlags();
    if (reason == TS_IRET) ofl &= ~NT;
    if (reason == TS_INT) ofl |= faultRf;
    if (o32) {
        swr32(tr.base + 0x20, eip); swr32(tr.base + 0x24, ofl);
        for (int i = 0; i < 8; i++) swr32(tr.base + 0x28 + i * 4, r[i]);
        for (int i = 0; i < 6; i++) swr16(tr.base + 0x48 + i * 4, seg[i].sel);
    } else {
        swr16(tr.base + 0x0E, uint16_t(eip)); swr16(tr.base + 0x10, uint16_t(ofl));
        for (int i = 0; i < 8; i++) swr16(tr.base + 0x12 + i * 2, uint16_t(r[i]));
        for (int i = 0; i < 4; i++) swr16(tr.base + 0x22 + i * 2, seg[i].sel);
    }
    if (reason == TS_JMP || reason == TS_IRET) {
        uint32_t a = descAddr(tr.sel) + 5;
        swr8(a, uint8_t(srd8(a) & ~0x02));
    }
    if (reason == TS_CALL || reason == TS_INT) {
        swr16(nbase, tr.sel);
        nfl |= NT;
    }
    if (reason != TS_IRET) {
        uint32_t a = descAddr(sel) + 5;
        swr8(a, uint8_t(srd8(a) | 0x02));
    }
    tr.sel = sel; tr.base = nbase; tr.limit = nlimit; tr.acc = uint8_t((hi >> 8) | 0x02);
    if (reason == TS_IRET) tr.acc = uint8_t(hi >> 8);

    // Load the new state. From here faults happen in the context of the new task.
    if (n32 && (cr0 & CR0_PG)) { cr3 = ncr3 & 0xFFFFF018u; flushTlb(); }
    else if (n32) cr3 = ncr3 & 0xFFFFF018u;
    cr0 |= CR0_TS;
    eip = neip;
    eflags = (nfl & (eflagsMask | 0x2)) | 2;
    for (int i = 0; i < 8; i++) r[i] = n32 ? nr[i] : ((r[i] & 0xFFFF0000u) | (nr[i] & 0xFFFF));
    for (int i = 0; i < 6; i++) seg[i].sel = nseg[i];
    // LDT
    ldtr.sel = nldt;
    if ((nldt & 0xFFFC) == 0) { ldtr.base = 0; ldtr.limit = 0; }
    else {
        uint32_t llo, lhi;
        if (nldt & 4) fault(10, nldt & 0xFFFC);
        if ((uint32_t(nldt & 0xFFF8) + 7) > gdtr.limit) fault(10, nldt & 0xFFFC);
        llo = srd32(gdtr.base + (nldt & 0xFFF8)); lhi = srd32(gdtr.base + (nldt & 0xFFF8) + 4);
        if (descS(lhi) || descType(lhi) != 2) fault(10, nldt & 0xFFFC);
        if (!descPresent(lhi)) fault(10, nldt & 0xFFFC);
        ldtr.base = descBase(llo, lhi); ldtr.limit = descLimit(llo, lhi); ldtr.acc = uint8_t(lhi >> 8);
    }
    if (eflags & VM) {
        for (int i = 0; i < 6; i++) v86Seg(seg[i], nseg[i], i == CS);
        setCpl(3);
    } else {
        setCpl(nseg[CS] & 3);
        // Segment registers, with task-switch (#TS) faults.
        uint16_t ssel = nseg[SS];
        uint32_t slo, shi;
        if ((ssel & 0xFFFC) == 0 || !readDesc(ssel, slo, shi)) fault(10, ssel & 0xFFFC);
        if ((ssel & 3) != cpl || descDpl(shi) != cpl || !descS(shi) || descCode(shi) || !(shi & 0x200)) fault(10, ssel & 0xFFFC);
        if (!descPresent(shi)) fault(12, ssel & 0xFFFC);
        segFromDesc(seg[SS], ssel, slo, shi);
        uint16_t csel = nseg[CS];
        uint32_t clo, chi;
        if ((csel & 0xFFFC) == 0 || !readDesc(csel, clo, chi)) fault(10, csel & 0xFFFC);
        if (!descS(chi) || !descCode(chi)) fault(10, csel & 0xFFFC);
        if ((chi & 0x400) ? descDpl(chi) > cpl : descDpl(chi) != cpl) fault(10, csel & 0xFFFC);
        if (!descPresent(chi)) fault(11, csel & 0xFFFC);
        segFromDesc(seg[CS], csel, clo, chi);
        static const int ds[4] = { ES, DS, FS, GS };
        for (int s : ds) {
            uint16_t q = nseg[s];
            if ((q & 0xFFFC) == 0) { nullSeg(seg[s], q); continue; }
            uint32_t qlo, qhi;
            if (!readDesc(q, qlo, qhi)) fault(10, q & 0xFFFC);
            if (!descS(qhi) || (descCode(qhi) && !(qhi & 0x200))) fault(10, q & 0xFFFC);
            bool conf = descCode(qhi) && (qhi & 0x400);
            if (!conf && (descDpl(qhi) < cpl || descDpl(qhi) < (q & 3))) fault(10, q & 0xFFFC);
            if (!descPresent(qhi)) fault(11, q & 0xFFFC);
            segFromDesc(seg[s], q, qlo, qhi);
        }
    }
    fetchCodePageTag = 1;
    if (eip > seg[CS].hi) fault(13, 0);
    if (hasErr) push(err, n32 ? 4 : 2);
    if (model >= M586) {
        dr[7] &= ~0x155u; updateDebug();         // the local breakpoint enables
        if (n32 && (srd16(nbase + 0x64) & 1)) dbgPend |= 0x8000;   // the T bit: DR6.BT
    }
}

// ---------------------------------------------------------------- system instructions

void CpuX86::group6() {
    modrm();
    if (!pmode() || v86()) faultNoErr(6);
    switch (reg) {
    case 0:  // SLDT
        if (mod == 3) setReg(osz(), rm, ldtr.sel); else wr16(eaSeg, eaOff, ldtr.sel);
        return;
    case 1:  // STR
        if (mod == 3) setReg(osz(), rm, tr.sel); else wr16(eaSeg, eaOff, tr.sel);
        return;
    case 2: {  // LLDT
        checkPriv();
        uint16_t sel = uint16_t(getRM(2));
        if ((sel & 0xFFFC) == 0) { ldtr.sel = sel; ldtr.base = 0; ldtr.limit = 0; return; }
        if (sel & 4) fault(13, sel & 0xFFFC);
        uint32_t lo, hi;
        if (!readDesc(sel, lo, hi)) fault(13, sel & 0xFFFC);
        if (descS(hi) || descType(hi) != 2) fault(13, sel & 0xFFFC);
        if (!descPresent(hi)) fault(11, sel & 0xFFFC);
        ldtr.sel = sel; ldtr.base = descBase(lo, hi); ldtr.limit = descLimit(lo, hi); ldtr.acc = uint8_t(hi >> 8);
        return;
    }
    case 3: {  // LTR
        checkPriv();
        uint16_t sel = uint16_t(getRM(2));
        if ((sel & 0xFFFC) == 0) fault(13, 0);
        if (sel & 4) fault(13, sel & 0xFFFC);
        uint32_t lo, hi;
        if (!readDesc(sel, lo, hi)) fault(13, sel & 0xFFFC);
        int t = descType(hi);
        if (descS(hi) || (t != 1 && t != 9)) fault(13, sel & 0xFFFC);
        if (!descPresent(hi)) fault(11, sel & 0xFFFC);
        tr.sel = sel; tr.base = descBase(lo, hi); tr.limit = descLimit(lo, hi); tr.acc = uint8_t((hi >> 8) | 2);
        uint32_t a = descAddr(sel) + 5;
        swr8(a, uint8_t(srd8(a) | 2));
        return;
    }
    case 4: case 5: {  // VERR / VERW
        uint16_t sel = uint16_t(getRM(2));
        uint32_t lo, hi;
        bool ok = (sel & 0xFFFC) != 0 && readDesc(sel, lo, hi) && descS(hi);
        if (ok) {
            bool code = descCode(hi), conf = code && (hi & 0x400);
            if (!conf && (descDpl(hi) < cpl || descDpl(hi) < (sel & 3))) ok = false;
            if (reg == 4) ok = ok && (!code || (hi & 0x200));
            else ok = ok && !code && (hi & 0x200);
        }
        setF(ZF, ok);
        return;
    }
    default: faultNoErr(6);
    }
}

void CpuX86::group7() {
    modrm();
    switch (reg) {
    case 0: case 1: {  // SGDT / SIDT
        if (mod == 3) faultNoErr(6);
        const Table& t = reg == 0 ? gdtr : idtr;
        wr16(eaSeg, eaOff, uint16_t(t.limit));
        uint32_t b = os32 ? t.base : (t.base & 0x00FFFFFFu);
        wr32(eaSeg, (eaOff + 2) & (as32 ? 0xFFFFFFFFu : 0xFFFF), b);
        return;
    }
    case 2: case 3: {  // LGDT / LIDT
        if (mod == 3) faultNoErr(6);
        if (pmode() && cpl != 0) fault(13, 0);
        uint16_t lim = rd16(eaSeg, eaOff);
        uint32_t b = rd32(eaSeg, (eaOff + 2) & (as32 ? 0xFFFFFFFFu : 0xFFFF));
        if (!os32) b &= 0x00FFFFFFu;
        Table& t = reg == 2 ? gdtr : idtr;
        t.limit = lim; t.base = b;
        return;
    }
    case 4:  // SMSW
        if (mod == 3) setReg(osz(), rm, cr0); else wr16(eaSeg, eaOff, uint16_t(cr0));
        return;
    case 6: {  // LMSW
        if (pmode() && cpl != 0) fault(13, 0);
        uint16_t v = uint16_t(getRM(2));
        uint32_t nv = (cr0 & ~0xEu) | (v & 0xF) | (cr0 & 1);
        loadCr0(nv);
        return;
    }
    case 7:  // INVLPG
        if (model < M486 || mod == 3) faultNoErr(6);
        if (pmode() && cpl != 0) fault(13, 0);
        if (model >= M586) flushPage(seg[eaSeg].base + eaOff); else flushTlb();
        return;
    default: faultNoErr(6);
    }
}

void CpuX86::larLsl(bool lsl) {
    needPmode();
    modrm();
    uint16_t sel = uint16_t(getRM(2));
    uint32_t lo, hi;
    if ((sel & 0xFFFC) == 0 || !readDesc(sel, lo, hi)) { eflags &= ~ZF; return; }
    bool ok;
    if (descS(hi)) {
        bool conf = descCode(hi) && (hi & 0x400);
        ok = conf || (descDpl(hi) >= cpl && descDpl(hi) >= (sel & 3));
    } else {
        int t = descType(hi);
        ok = lsl ? (t == 1 || t == 2 || t == 3 || t == 9 || t == 0xB)
                 : (t == 1 || t == 2 || t == 3 || t == 4 || t == 5 || t == 9 || t == 0xB || t == 0xC);
        ok = ok && descDpl(hi) >= cpl && descDpl(hi) >= (sel & 3);
    }
    if (!ok) { eflags &= ~ZF; return; }
    eflags |= ZF;
    if (lsl) setReg(osz(), reg, descLimit(lo, hi));
    else setReg(osz(), reg, hi & 0x00FFFF00u);
}
