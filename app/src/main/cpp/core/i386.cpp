// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 80386/80486 CPU: memory access, decoding and the instruction set.
// Protected-mode control transfers, task switching and interrupts are in
// i386_pm.cpp.
#include "i386.h"
#include "i387.h"
#include "mmx.h"

static uint8_t parityTab[256];
static const uint32_t MASK[5] = { 0, 0xFF, 0xFFFF, 0, 0xFFFFFFFFu };
static const uint32_t SIGN[5] = { 0, 0x80, 0x8000, 0, 0x80000000u };

CpuX86::CpuX86(BusX86* b) : bus(b) {
    for (int i = 0; i < 256; i++) { int p = 0; for (int j = 0; j < 8; j++) p ^= (i >> j) & 1; parityTab[i] = p ? 0 : 1; }
    setModel(M486, true);
    reset();
}

CpuX86::~CpuX86() { if (jit) X86Jit::destroy(jit); delete fpu; delete fpu5; }

bool CpuX86::useJit(bool on) {
    if (on && !jit) { jit = X86Jit::create(this); flushTlb(); }
    if (!on && jit) { X86Jit::reset(jit); X86Jit::destroy(jit); jit = nullptr; flushTlb(); }
    return jit != nullptr;
}
void CpuX86::dropWriteEntries() {
    for (auto& t : tlbW) t.tag = 0;
    for (auto& u : js.tlb) for (auto& e : u) e.tagW = 1;
}

void CpuX86::setModel(int m, bool withFpu) {
    model = m;
    eflagsMask = CF | PF | AF | ZF | SF | TF | IF | DF | OF | IOPL | NT | RF | VM;
    if (m >= M486) eflagsMask |= AC | ID;
    if (m >= M586) { eflagsMask |= VIF | VIP; withFpu = false; }
    if (withFpu && !fpu) fpu = new I387(this);
    if (!withFpu && fpu) { delete fpu; fpu = nullptr; }
    if (m >= M586 && !fpu5) fpu5 = new I587(this, x87);
    if (m < M586 && fpu5) { delete fpu5; fpu5 = nullptr; }
}

void CpuX86::reset() {
    memset(r, 0, sizeof(r));
    r[EDX] = model >= M586 ? 0x0543 : model >= M486 ? 0x0480 : 0x0308;   // CPU signature
    eflags = 2;
    eip = 0xFFF0;
    cr0 = model >= M486 ? 0x60000010u : (fpu ? 0x10u : 0u);
    cr2 = cr3 = cr4 = 0;
    for (auto& d : dr) d = 0;
    dr[6] = 0xFFFF0FF0u; dr[7] = 0x400;
    for (int i = 0; i < 6; i++) setRealSeg(i, 0);
    for (auto& s : seg) { s.limit = 0xFFFF; s.lo = 0; s.hi = 0xFFFF; s.big = false; s.g = false; s.acc = 0x93; }
    seg[CS].sel = 0xF000; seg[CS].base = 0xFFFF0000u; seg[CS].acc = 0x9B;
    gdtr = Table(); idtr = Table(); ldtr = Table(); tr = Table();
    gdtr.limit = idtr.limit = 0xFFFF; ldtr.limit = tr.limit = 0xFFFF; tr.acc = 0x8B; ldtr.acc = 0x82;
    setCpl(0);
    halted = false; nmiPending = false; nmiBlocked = false; inhibitIrq = false; excDepth = -1;
    shutdownFlag = false;
    a20Mask = 0xFFFFFFFF;
    if (jit) X86Jit::reset(jit);
    flushTlb();
    if (fpu) fpu->reset();
    if (fpu5) {
        fpu5->reset();
        tscBase = 0 - totalCycles;
        cesr = 0; mcAddr = mcType = 0; ctr[0] = ctr[1] = 0;
        faultRf = 0; dbgPend = 0; acOn = false;
    }
    updateDebug();
}

void CpuX86::setRealSeg(int s, uint16_t sel) {
    Seg& g = seg[s];
    g.sel = sel; g.base = uint32_t(sel) << 4; g.rd = g.wr = true; g.valid = true;
}

void CpuX86::flushTlb() {
    for (int i = 0; i < TLB_SIZE; i++) { tlbR[i].tag = 0; tlbW[i].tag = 0; }
    fetchCodePageTag = 1; fetchHost = nullptr;
    if (jit) X86Jit::flushTlb(jit);
}

[[noreturn]] void CpuX86::fault(int vec, uint32_t err) {
    bool e = vec == 8 || (vec >= 10 && vec <= 14) || vec == 17;
    throw Fault{ vec, e, err };
}
[[noreturn]] void CpuX86::faultNoErr(int vec) { throw Fault{ vec, false, 0 }; }

// ---------------------------------------------------------------- memory

uint8_t CpuX86::prd8(uint32_t pa) {
    pa &= a20Mask;
    uint32_t pg = pa >> 12;
    if (pg < mapPages && rdMap[pg]) return rdMap[pg][pa & 0xFFF];
    return bus->memRead8(pa);
}
void CpuX86::pwr8(uint32_t pa, uint8_t v) {
    pa &= a20Mask;
    uint32_t pg = pa >> 12;
    if (pg < mapPages && wrMap[pg]) { wrMap[pg][pa & 0xFFF] = v; codeWritten(pa, 1); return; }
    bus->memWrite8(pa, v);
}
uint8_t CpuX86::physRead8(uint32_t pa) { return prd8(pa); }

static inline uint32_t prd32raw(CpuX86* c, uint32_t pa, uint8_t** map, uint32_t pages, BusX86* bus) {
    pa &= c->a20Mask;
    uint32_t pg = pa >> 12;
    if (pg < pages && map[pg] && (pa & 0xFFF) <= 0xFFC) { uint32_t v; memcpy(&v, map[pg] + (pa & 0xFFF), 4); return v; }
    return bus->memRead32(pa);
}

uint32_t CpuX86::translate(uint32_t lin, bool write, bool user) {
    if (!(cr0 & CR0_PG)) return lin;
    uint32_t pdeA = (cr3 & 0xFFFFF000u) | ((lin >> 20) & 0xFFC);
    uint32_t pde = prd32raw(this, pdeA, rdMap, mapPages, bus);
    uint32_t err = (write ? 2u : 0u) | (user ? 4u : 0u);
    if (!(pde & 1)) { cr2 = lin; fault(14, err); }
    if ((pde & 0x80) && (cr4 & CR4_PSE)) {
        // A 4 MB page: the directory entry has the attributes, and reserved bits.
        if (pde & 0x003FF000u) { cr2 = lin; fault(14, err | 9); }
        if (user ? (!(pde & 4) || (write && !(pde & 2))) : (write && !(pde & 2) && (cr0 & CR0_WP))) { cr2 = lin; fault(14, err | 1); }
        uint32_t n = pde | 0x20 | (write ? 0x40 : 0);
        if (n != pde) for (int i = 0; i < 4; i++) pwr8(pdeA + i, uint8_t(n >> (8 * i)));
        tlb4M = true;
        return (pde & 0xFFC00000u) | (lin & 0x003FFFFFu);
    }
    uint32_t pteA = (pde & 0xFFFFF000u) | ((lin >> 10) & 0xFFC);
    uint32_t pte = prd32raw(this, pteA, rdMap, mapPages, bus);
    if (!(pte & 1)) { cr2 = lin; fault(14, err); }
    uint32_t perm = pde & pte;
    if (user) {
        if (!(perm & 4) || (write && !(perm & 2))) { cr2 = lin; fault(14, err | 1); }
    } else if (write && !(perm & 2) && (cr0 & CR0_WP) && model >= M486) { cr2 = lin; fault(14, err | 1); }
    if (!(pde & 0x20)) {
        pde |= 0x20;
        for (int i = 0; i < 4; i++) pwr8(pdeA + i, uint8_t(pde >> (8 * i)));
    }
    uint32_t npte = pte | 0x20 | (write ? 0x40 : 0);
    if (npte != pte) for (int i = 0; i < 4; i++) pwr8(pteA + i, uint8_t(npte >> (8 * i)));
    return (pte & 0xFFFFF000u) | (lin & 0xFFF);
}

CpuX86::Tlb* CpuX86::fill(uint32_t lin, bool write, int size) {
    uint32_t pa = translate(lin, write, (userTag & 1) != 0) & a20Mask;
    Tlb& t = (write ? tlbW : tlbR)[(lin >> 12) & (TLB_SIZE - 1)];
    t.tag = (lin & 0xFFFFF000u) | userTag;
    t.phys = pa & 0xFFFFF000u;
    uint32_t pg = pa >> 12;
    t.host = pg < mapPages ? (write ? wrMap : rdMap)[pg] : bus->hostPage(pa & 0xFFFFF000u, write);
    if (jit && write && t.host && X86Jit::isCode(jit, pg)) t.host = nullptr;      // see lwr8
    if (dataBp) {
        // Pages with a data breakpoint are never kept, so every access to
        // them comes here to be compared.
        for (int i = 0; i < 4; i++) if (((dr[i] ^ lin) & 0xFFFFF000u) == 0) t.tag = 0;
        if (size) watchMem(lin, size, write);
    }
    // A20 masking only matters across the 1 MB boundary: a page whose
    // physical address differs from its masked one keeps going through here.
    return &t;
}

uint8_t CpuX86::lrd8(uint32_t lin) {
    Tlb* t = &tlbR[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, false, 1);
    if (t->host) return t->host[lin & 0xFFF];
    return bus->memRead8(t->phys | (lin & 0xFFF));
}
uint16_t CpuX86::lrd16(uint32_t lin) {
    if ((lin & 0xFFF) == 0xFFF) { uint8_t a = lrd8(lin); return uint16_t(a | (lrd8(lin + 1) << 8)); }
    Tlb* t = &tlbR[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, false, 2);
    if (t->host) { uint16_t v; memcpy(&v, t->host + (lin & 0xFFF), 2); return v; }
    return bus->memRead16(t->phys | (lin & 0xFFF));
}
uint32_t CpuX86::lrd32(uint32_t lin) {
    if ((lin & 0xFFF) > 0xFFC) {
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) v |= uint32_t(lrd8(lin + i)) << (8 * i);
        return v;
    }
    Tlb* t = &tlbR[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, false, 4);
    if (t->host) { uint32_t v; memcpy(&v, t->host + (lin & 0xFFF), 4); return v; }
    return bus->memRead32(t->phys | (lin & 0xFFF));
}
void CpuX86::lwr8(uint32_t lin, uint8_t v) {
    Tlb* t = &tlbW[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, true, 1);
    if (t->host) { t->host[lin & 0xFFF] = v; return; }
    const uint32_t pa = t->phys | (lin & 0xFFF);
    bus->memWrite8(pa, v); codeWritten(pa, 1);
}
void CpuX86::lwr16(uint32_t lin, uint16_t v) {
    if ((lin & 0xFFF) == 0xFFF) {
        Tlb* a = &tlbW[(lin >> 12) & (TLB_SIZE - 1)];
        if (a->tag != ((lin & 0xFFFFF000u) | userTag)) fill(lin, true);
        Tlb* b = &tlbW[((lin + 1) >> 12) & (TLB_SIZE - 1)];
        if (b->tag != (((lin + 1) & 0xFFFFF000u) | userTag)) fill(lin + 1, true);
        lwr8(lin, uint8_t(v)); lwr8(lin + 1, uint8_t(v >> 8));
        return;
    }
    Tlb* t = &tlbW[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, true, 2);
    if (t->host) { memcpy(t->host + (lin & 0xFFF), &v, 2); return; }
    const uint32_t pa = t->phys | (lin & 0xFFF);
    bus->memWrite16(pa, v); codeWritten(pa, 2);
}
void CpuX86::lwr32(uint32_t lin, uint32_t v) {
    if ((lin & 0xFFF) > 0xFFC) {
        Tlb* a = &tlbW[(lin >> 12) & (TLB_SIZE - 1)];
        if (a->tag != ((lin & 0xFFFFF000u) | userTag)) fill(lin, true);
        Tlb* b = &tlbW[((lin + 3) >> 12) & (TLB_SIZE - 1)];
        if (b->tag != (((lin + 3) & 0xFFFFF000u) | userTag)) fill(lin + 3, true);
        for (int i = 0; i < 4; i++) lwr8(lin + i, uint8_t(v >> (8 * i)));
        return;
    }
    Tlb* t = &tlbW[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, true, 4);
    if (t->host) { memcpy(t->host + (lin & 0xFFF), &v, 4); return; }
    const uint32_t pa = t->phys | (lin & 0xFFF);
    bus->memWrite32(pa, v); codeWritten(pa, 4);
}

uint64_t CpuX86::lrd64(uint32_t lin) {
    if ((lin & 0xFFF) > 0xFF8) { uint64_t v = lrd32(lin); return v | (uint64_t(lrd32(lin + 4)) << 32); }
    Tlb* t = &tlbR[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, false, 8);
    if (t->host) { uint64_t v; memcpy(&v, t->host + (lin & 0xFFF), 8); return v; }
    uint64_t v = bus->memRead32(t->phys | (lin & 0xFFF));
    return v | (uint64_t(bus->memRead32(t->phys | ((lin + 4) & 0xFFF))) << 32);
}
void CpuX86::lwr64(uint32_t lin, uint64_t v) {
    if ((lin & 0xFFF) > 0xFF8) {
        // Both pages must be writable before either is written.
        Tlb* a = &tlbW[(lin >> 12) & (TLB_SIZE - 1)];
        if (a->tag != ((lin & 0xFFFFF000u) | userTag)) fill(lin, true);
        Tlb* b = &tlbW[((lin + 7) >> 12) & (TLB_SIZE - 1)];
        if (b->tag != (((lin + 7) & 0xFFFFF000u) | userTag)) fill(lin + 7, true);
        lwr32(lin, uint32_t(v)); lwr32(lin + 4, uint32_t(v >> 32));
        return;
    }
    Tlb* t = &tlbW[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, true, 8);
    if (t->host) { memcpy(t->host + (lin & 0xFFF), &v, 8); return; }
    const uint32_t pa = t->phys | (lin & 0xFFF);
    bus->memWrite32(pa, uint32_t(v));
    bus->memWrite32(pa + 4, uint32_t(v >> 32));
    codeWritten(pa, 8);
}

inline uint32_t CpuX86::chk(int s, uint32_t off, int size, bool write) {
    const Seg& g = seg[s];
    if ((write ? !g.wr : !g.rd) || off < g.lo || off > g.hi || g.hi - off < uint32_t(size - 1))
        fault(s == SS ? 12 : 13, 0);
    if (acOn && ((g.base + off) & uint32_t(size - 1)) && cpl == 3) fault(17, 0);
    return g.base + off;
}

uint8_t CpuX86::rd8(int s, uint32_t off) { return lrd8(chk(s, off, 1, false)); }
uint16_t CpuX86::rd16(int s, uint32_t off) { return lrd16(chk(s, off, 2, false)); }
uint32_t CpuX86::rd32(int s, uint32_t off) { return lrd32(chk(s, off, 4, false)); }
void CpuX86::wr8(int s, uint32_t off, uint8_t v) { lwr8(chk(s, off, 1, true), v); }
void CpuX86::wr16(int s, uint32_t off, uint16_t v) { lwr16(chk(s, off, 2, true), v); }
void CpuX86::wr32(int s, uint32_t off, uint32_t v) { lwr32(chk(s, off, 4, true), v); }
uint64_t CpuX86::rd64(int s, uint32_t off) { return lrd64(chk(s, off, 8, false)); }
void CpuX86::wr64(int s, uint32_t off, uint64_t v) { lwr64(chk(s, off, 8, true), v); }

// ---------------------------------------------------------------- fetch

inline uint8_t CpuX86::fetch8() {
    const Seg& c = seg[CS];
    uint32_t off = eip;
    if (off > c.hi) fault(13, 0);
    uint32_t lin = c.base + off;
    eip = off + 1;
    if (((lin & 0xFFFFF000u) | userTag) == fetchCodePageTag) return fetchHost[lin & 0xFFF];
    Tlb* t = &tlbR[(lin >> 12) & (TLB_SIZE - 1)];
    if (t->tag != ((lin & 0xFFFFF000u) | userTag)) t = fill(lin, false);
    if (t->host) { fetchCodePageTag = t->tag; fetchHost = t->host; return t->host[lin & 0xFFF]; }
    return bus->memRead8(t->phys | (lin & 0xFFF));
}
uint16_t CpuX86::fetch16() { uint8_t a = fetch8(); return uint16_t(a | (fetch8() << 8)); }
uint32_t CpuX86::fetch32() { uint32_t a = fetch16(); return a | (uint32_t(fetch16()) << 16); }

void CpuX86::decodeModrm() {
    if (!as32) {
        uint32_t off; int ds = DS;
        switch (rm) {
        case 0: off = r[EBX] + r[ESI]; break;
        case 1: off = r[EBX] + r[EDI]; break;
        case 2: off = r[EBP] + r[ESI]; ds = SS; break;
        case 3: off = r[EBP] + r[EDI]; ds = SS; break;
        case 4: off = r[ESI]; break;
        case 5: off = r[EDI]; break;
        case 6: if (mod == 0) { off = fetch16(); } else { off = r[EBP]; ds = SS; } break;
        default: off = r[EBX]; break;
        }
        if (mod == 1) off += fetchSimm8();
        else if (mod == 2) off += fetch16();
        eaOff = off & 0xFFFF;
        eaSeg = sdef(ds);
        return;
    }
    uint32_t off; int ds = DS;
    if (rm == 4) {
        uint8_t sib = fetch8();
        int sc = sib >> 6, idx = (sib >> 3) & 7, base = sib & 7;
        if (base == 5 && mod == 0) {
            off = fetch32();
            if (idx != 4) off += r[idx] << sc;
        } else {
            off = r[base]; if (base == 4 || base == 5) ds = SS;
            if (idx != 4) off += r[idx] << sc;
            else if (model < M586) off <<= sc;   // the 386 scales the base when there is no index
        }
    } else if (rm == 5 && mod == 0) off = fetch32();
    else { off = r[rm]; if (rm == 5) ds = SS; }
    if (mod == 1) off += fetchSimm8();
    else if (mod == 2) off += fetch32();
    eaOff = off;
    eaSeg = sdef(ds);
}

// ---------------------------------------------------------------- stack

void CpuX86::push(uint32_t v, int sz) {
    uint32_t s = (sp() - sz) & spMask();
    wrSz(SS, s, sz, v);
    setSp(s);
}
uint32_t CpuX86::pop(int sz) {
    uint32_t s = sp();
    uint32_t v = rdSz(SS, s, sz);
    setSp(s + sz);
    return v;
}
uint32_t CpuX86::peek(int sz, uint32_t at) { return rdSz(SS, (sp() + at) & spMask(), sz); }

// ---------------------------------------------------------------- flags and ALU

inline void CpuX86::szp(uint32_t v, int sz) {
    v &= MASK[sz];
    eflags &= ~(SF | ZF | PF);
    if (!v) eflags |= ZF;
    if (v & SIGN[sz]) eflags |= SF;
    if (parityTab[v & 0xFF]) eflags |= PF;
}

uint32_t CpuX86::alu(int op, uint32_t a, uint32_t b, int sz) {
    uint32_t m = MASK[sz], sb = SIGN[sz];
    a &= m; b &= m;
    uint32_t res, f = 0;
    switch (op) {
    case 0: res = (a + b) & m; if (res < a) f |= CF; if ((a ^ res) & (b ^ res) & sb) f |= OF; f |= (a ^ b ^ res) & AF; break;
    case 2: { uint32_t c = eflags & CF; res = (a + b + c) & m;
        if (c ? res <= a : res < a) f |= CF;
        if ((a ^ res) & (b ^ res) & sb) f |= OF;
        f |= (a ^ b ^ res) & AF; break; }
    case 3: { uint32_t c = eflags & CF; res = (a - b - c) & m;
        if (c ? a <= b : a < b) f |= CF;
        if ((a ^ b) & (a ^ res) & sb) f |= OF;
        f |= (a ^ b ^ res) & AF; break; }
    case 5: case 7: res = (a - b) & m; if (a < b) f |= CF; if ((a ^ b) & (a ^ res) & sb) f |= OF; f |= (a ^ b ^ res) & AF; break;
    case 1: res = a | b; break;
    case 4: res = a & b; break;
    default: res = a ^ b; break;
    }
    eflags = (eflags & ~(CF | OF | AF)) | f;
    szp(res, sz);
    return res;
}

uint32_t CpuX86::incdec(uint32_t v, bool dec, int sz) {
    uint32_t m = MASK[sz], sb = SIGN[sz];
    v &= m;
    uint32_t res = (dec ? v - 1 : v + 1) & m, f = 0;
    if (dec ? v == sb : res == sb) f |= OF;
    if ((v ^ res) & 0x10) f |= AF;
    eflags = (eflags & ~(OF | AF)) | f;
    szp(res, sz);
    return res;
}

uint32_t CpuX86::shift(int op, uint32_t v, unsigned count, int sz) {
    uint32_t m = MASK[sz], sb = SIGN[sz];
    unsigned bits = sz * 8;
    v &= m;
    count &= 31;
    if (!count) return v;
    uint32_t res;
    switch (op) {
    case 0: { unsigned n = count % bits;   // ROL
        res = n ? ((v << n) | (v >> (bits - n))) & m : v;
        setF(CF, res & 1);
        setF(OF, ((res & sb) != 0) != ((res & 1) != 0));
        return res; }
    case 1: { unsigned n = count % bits;   // ROR
        res = n ? ((v >> n) | (v << (bits - n))) & m : v;
        setF(CF, (res & sb) != 0);
        setF(OF, (((res << 1) ^ res) & sb) != 0);
        return res; }
    case 2: { unsigned n = count % (bits + 1);  // RCL
        uint64_t x = v | (uint64_t(eflags & CF) << bits);
        uint64_t wm = (uint64_t(1) << (bits + 1)) - 1;
        if (n) x = ((x << n) | (x >> (bits + 1 - n))) & wm;
        res = uint32_t(x) & m;
        bool c = (x >> bits) & 1;
        setF(CF, c);
        setF(OF, ((res & sb) != 0) != c);
        return res; }
    case 3: { unsigned n = count % (bits + 1);  // RCR
        uint64_t x = v | (uint64_t(eflags & CF) << bits);
        uint64_t wm = (uint64_t(1) << (bits + 1)) - 1;
        if (n) x = ((x >> n) | (x << (bits + 1 - n))) & wm;
        res = uint32_t(x) & m;
        setF(CF, (x >> bits) & 1);
        setF(OF, (((res << 1) ^ res) & sb) != 0);
        return res; }
    case 4: case 6: {                       // SHL/SAL
        uint64_t x = uint64_t(v) << count;
        res = uint32_t(x) & m;
        bool c = (x >> bits) & 1;
        if (sz == 1 && (count == 16 || count == 24)) c = v & 1;   // as the 386 does
        setF(CF, c);
        setF(OF, ((res & sb) != 0) != c);
        setF(AF, false);
        szp(res, sz);
        return res; }
    case 5:                                 // SHR
        res = count >= 32 ? 0 : v >> count;
        setF(CF, ((uint64_t(v) >> (count - 1)) & 1) != 0);
        if (sz == 1 && (count == 16 || count == 24)) setF(CF, (v & 0x80) != 0);
        setF(OF, (((res << 1) ^ res) & sb) != 0);
        setF(AF, false);
        szp(res, sz);
        return res;
    default: {                              // SAR
        int32_t sv = sz == 1 ? int8_t(v) : sz == 2 ? int16_t(v) : int32_t(v);
        res = uint32_t(sv >> (count > 31 ? 31 : count)) & m;
        setF(CF, ((sv >> (count - 1 > 31 ? 31 : count - 1)) & 1) != 0);
        setF(OF, false);
        setF(AF, false);
        szp(res, sz);
        return res; }
    }
}

uint32_t CpuX86::shld(uint32_t a, uint32_t b, unsigned count, int sz, bool right) {
    count &= 31;
    if (!count) return a & MASK[sz];
    uint32_t res; bool c, of;
    if (sz == 2) {
        // The 386 shifts a 48-bit value: dest:src:src left, or src:src:dest right.
        uint64_t a16 = a & 0xFFFF, b16 = b & 0xFFFF;
        if (!right) {
            uint64_t x = (a16 << 32) | (b16 << 16) | b16;
            uint64_t y = x << count;
            res = uint32_t(y >> 32) & 0xFFFF;
            c = (y >> 48) & 1;
            of = ((res >> 15) & 1) != c;
        } else {
            uint64_t x = (b16 << 32) | (b16 << 16) | a16;
            res = uint32_t(x >> count) & 0xFFFF;
            c = (x >> (count - 1)) & 1;
            of = ((a16 ^ res) & 0x8000) != 0;
        }
    } else {
        if (!right) {
            res = (a << count) | (count ? b >> (32 - count) : 0);
            c = (a >> (32 - count)) & 1;
        } else {
            res = (a >> count) | (b << (32 - count));
            c = (a >> (count - 1)) & 1;
        }
        of = ((a ^ res) & 0x80000000u) != 0;
    }
    setF(CF, c);
    setF(OF, of);
    setF(AF, false);
    szp(res, sz);
    return res;
}

bool CpuX86::cond(int c) const {
    bool v;
    switch (c >> 1) {
    case 0: v = eflags & OF; break;
    case 1: v = eflags & CF; break;
    case 2: v = eflags & ZF; break;
    case 3: v = eflags & (CF | ZF); break;
    case 4: v = eflags & SF; break;
    case 5: v = eflags & PF; break;
    case 6: v = ((eflags & SF) != 0) != ((eflags & OF) != 0); break;
    default: v = (eflags & ZF) || (((eflags & SF) != 0) != ((eflags & OF) != 0)); break;
    }
    return (c & 1) ? !v : v;
}

void CpuX86::setFlags(uint32_t v, uint32_t sizeMask) {
    uint32_t m = CF | PF | AF | ZF | SF | TF | DF | OF | NT | (eflagsMask & (AC | ID));
    if (!pmode()) m |= IF | IOPL;
    else if (v86()) m |= IF;
    else if (cpl == 0) m |= IF | IOPL;
    else if (cpl <= iopl()) m |= IF;
    m &= sizeMask;
    eflags = (eflags & ~m) | (v & m) | 2;
}

// ---------------------------------------------------------------- I/O

uint32_t CpuX86::ioIn(uint16_t port, int sz) {
    checkIo(port, sz);
    if (dbgOn) watchIo(port, sz);
    cyc += 20;
    return sz == 1 ? bus->in8(port) : sz == 2 ? bus->in16(port) : bus->in32(port);
}
void CpuX86::ioOut(uint16_t port, uint32_t v, int sz) {
    checkIo(port, sz);
    if (dbgOn) watchIo(port, sz);
    cyc += 20;
    if (sz == 1) bus->out8(port, uint8_t(v)); else if (sz == 2) bus->out16(port, uint16_t(v)); else bus->out32(port, v);
}

// ---------------------------------------------------------------- run loop

int CpuX86::step() {
    cyc = 0;
    uint32_t& savedFlags = startFlags;
    savedFlags = eflags;
    try {
        startEip = eip; startEsp = r[ESP];
        bool inh = inhibitIrq;
        inhibitIrq = false;
        if (nmiPending && !nmiBlocked && !inh) {
            nmiPending = false; nmiBlocked = true; halted = false;
            interrupt(2, INT_EXT, false, 0, eip);
            return ran(cyc + 20);
        }
        if ((eflags & IF) && !inh && bus->intr()) {
            halted = false;
            int v = bus->inta();
            interrupt(v, INT_EXT, false, 0, eip);
            return ran(cyc + 20);
        }
        if (halted) return ran(4);
        bool tf = (eflags & TF) != 0;
        savedFlags = eflags;
        if (model >= M586) {
            tookInt = false;
            int c = special() ? execSpecial() : execute();
            cyc += p5Cycles(c);
            if (tookInt) tf = false;     // INT n in itself is not a single step
            if (dbgPend && !tf) {        // a data breakpoint: a trap after the instruction
                dr[6] |= dbgPend; dbgPend = 0;
                startEip = eip; startEsp = r[ESP]; savedFlags = eflags;
                interrupt(1, INT_EXC, false, 0, eip);
                return ran(cyc);
            }
        } else cyc += execute();
        if (tf && !inhibitIrq) {
            dr[6] |= 0x4000 | dbgPend; dbgPend = 0;
            startEip = eip; startEsp = r[ESP]; savedFlags = eflags;
            interrupt(1, INT_EXC, false, 0, eip);
        }
    } catch (const Fault& f) {
        eip = startEip; r[ESP] = startEsp; eflags = savedFlags;
        acOn = false; dbgPend = 0;
        if (excDepth == -2) { excDepth = -1; return ran(cyc + 10); }
        raise(f);
        if (model >= M586) cyc += 30;
    }
    return ran(cyc);
}

int CpuX86::run(int cycles) {
    if (jit) return X86Jit::run(jit, cycles);
    int done = 0;
    while (done < cycles) {
        if (halted && !(eflags & IF) && !nmiPending) { totalCycles += uint64_t(cycles - done); return cycles; }
        if (halted && !nmiPending && !((eflags & IF) && bus->intr())) {
            totalCycles += uint64_t(cycles - done);
            done = cycles;  // sleep to the end of the slice
            break;
        }
        done += step();
    }
    return done;
}

void CpuX86::raise(const Fault& first) {
    Fault f = first;
    for (;;) {
        uint32_t keepEip = eip, keepEsp = r[ESP], keepFlags = eflags;
        try {
            excDepth = f.vec;
            faultRf = model >= M586 && f.vec != 1 && f.vec != 8 ? uint32_t(RF) : 0u;
            deliver(f.vec, INT_EXC, f.hasErr, f.err, startEip);
            excDepth = -1; faultRf = 0;
            return;
        } catch (const Fault& g) {
            eip = keepEip; r[ESP] = keepEsp; eflags = keepFlags;
            excDepth = -1; faultRf = 0;
            if (f.vec == 8) {             // triple fault: shutdown
                shutdownFlag = true;
                halted = true;
                bus->shutdown();
                return;
            }
            auto contrib = [](int v) { return v == 0 || (v >= 10 && v <= 13); };
            if ((contrib(f.vec) && contrib(g.vec)) || (f.vec == 14 && (contrib(g.vec) || g.vec == 14)))
                f = Fault{ 8, true, 0 };
            else f = g;
        }
    }
}

void CpuX86::interrupt(int vec, int kind, bool hasErr, uint32_t err, uint32_t retEip) {
    tookInt = true;
    deliver(vec, kind, hasErr, err, retEip);
}

// ---------------------------------------------------------------- instructions

static const uint8_t prefixTab[256] = {
    // 26 2E 36 3E 64 65 66 67 F0 F2 F3
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,1,0,0,0,0,0,0,0,1,0, 0,0,0,0,0,0,1,0,0,0,0,0,0,0,1,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,1,1,1,1,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 1,0,1,1,0,0,0,0,0,0,0,0,0,0,0,0,
};

// Which instructions accept LOCK (with a memory destination).
static bool lockable(uint8_t op, uint8_t op2, int regField, bool twoByte) {
    if (!twoByte) {
        if (op < 0x40 && (op & 7) < 2 && (op & 0x38) != 0x38) return true;  // ALU rm,r except CMP
        switch (op) {
        case 0x80: case 0x81: case 0x82: case 0x83: return regField != 7;
        case 0x86: case 0x87: return true;
        case 0xF6: case 0xF7: return regField == 2 || regField == 3;
        case 0xFE: case 0xFF: return regField <= 1;
        }
        return false;
    }
    switch (op2) {
    case 0xAB: case 0xB3: case 0xBB: case 0xB0: case 0xB1: case 0xC0: case 0xC1: return true;
    case 0xBA: return regField >= 5;
    case 0xC7: return regField == 1;
    }
    return false;
}

int CpuX86::execute() {
    os32 = as32 = seg[CS].big;
    segOv = -1; rep = 0; lockPf = false;
    uint8_t op;
    int npf = 0;
    for (;;) {
        op = fetch8();
        if (!prefixTab[op]) break;
        if (++npf >= 15) fault(13, 0);
        switch (op) {
        case 0x26: segOv = ES; break;
        case 0x2E: segOv = CS; break;
        case 0x36: segOv = SS; break;
        case 0x3E: segOv = DS; break;
        case 0x64: segOv = FS; break;
        case 0x65: segOv = GS; break;
        case 0x66: os32 = !seg[CS].big; break;
        case 0x67: as32 = !seg[CS].big; break;
        case 0xF0: lockPf = true; break;
        default: rep = op; break;
        }
    }
    curOp = op;
    if (lockPf) {
        // Peek at the rest of the instruction to see if LOCK is allowed.
        uint32_t save = eip;
        bool two = op == 0x0F;
        uint8_t op2 = two ? fetch8() : 0;
        bool hasModrm = !two ? true : true;
        uint8_t m = hasModrm ? fetch8() : 0;
        eip = save;
        if ((m >> 6) == 3 || !lockable(op, op2, (m >> 3) & 7, two)) faultNoErr(6);
    }

    if (op < 0x40) {
        int k = op & 7;
        if (k < 6) {
            int aop = op >> 3;
            int sz = (op & 1) ? osz() : 1;
            switch (k) {
            case 0: case 1: {
                modrm();
                uint32_t a = getRM(sz), b = getReg(sz, reg);
                uint32_t res = alu(aop, a, b, sz);
                if (aop != 7) setRM(sz, res);
                return mod == 3 ? 1 : 3;
            }
            case 2: case 3: {
                modrm();
                uint32_t b = getRM(sz), a = getReg(sz, reg);
                uint32_t res = alu(aop, a, b, sz);
                if (aop != 7) setReg(sz, reg, res);
                return mod == 3 ? 1 : 2;
            }
            case 4: { uint32_t b = fetch8(); uint32_t res = alu(aop, r8(0), b, 1); if (aop != 7) setR8(0, uint8_t(res)); return 1; }
            default: { uint32_t b = fetchOp(); int s2 = osz(); uint32_t res = alu(aop, r[EAX], b, s2); if (aop != 7) setReg(s2, EAX, res); return 1; }
            }
        }
        switch (op) {
        case 0x06: push(seg[ES].sel, osz()); return 3;
        case 0x0E: push(seg[CS].sel, osz()); return 3;
        case 0x16: push(seg[SS].sel, osz()); return 3;
        case 0x1E: push(seg[DS].sel, osz()); return 3;
        case 0x07: { uint32_t v = peek(2, 0); loadSeg(ES, uint16_t(v)); setSp(sp() + osz()); return 3; }
        case 0x17: { uint32_t v = peek(2, 0); loadSeg(SS, uint16_t(v)); setSp(sp() + osz()); inhibitIrq = true; return 3; }
        case 0x1F: { uint32_t v = peek(2, 0); loadSeg(DS, uint16_t(v)); setSp(sp() + osz()); return 3; }
        case 0x0F: return execute0F();
        case 0x27: case 0x2F: case 0x37: case 0x3F: bcd(op); return 2;
        }
        faultNoErr(6);
    }

    switch (op) {
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        setReg(osz(), op & 7, incdec(getReg(osz(), op & 7), false, osz())); return 1;
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
        setReg(osz(), op & 7, incdec(getReg(osz(), op & 7), true, osz())); return 1;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
        push(getReg(osz(), op & 7), osz()); return 1;
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F: {
        uint32_t v = pop(osz()); setReg(osz(), op & 7, v); return 1; }
    case 0x60: {
        // The 386 writes from the lowest address up (EDI first); a stack
        // fault part way leaves the words already written, and ESP as it was.
        int s = osz(); uint32_t t = r[ESP];
        uint32_t sp0 = sp();
        for (int j = 0; j < 8; j++) {
            int i = 7 - j;
            uint32_t v = i == ESP ? t : r[i];
            wrSz(SS, (sp0 - 8 * s + j * s) & spMask(), s, v);
        }
        setSp(sp0 - 8 * s);
        return 11;
    }
    case 0x61: {
        // Registers are loaded one at a time; a stack fault part way
        // through leaves the ones already popped. With a 16-bit stack,
        // POPAD loads the top half of ESP from the skipped ESP slot.
        int s = osz(); uint32_t sp0 = sp();
        uint32_t espSlot = 0;
        for (int i = 0; i < 8; i++) {
            uint32_t v = rdSz(SS, (sp0 + i * s) & spMask(), s);
            if (7 - i != ESP) setReg(s, 7 - i, v); else espSlot = v;
        }
        setSp(sp0 + 8 * s);
        if (s == 4 && !seg[SS].big) r[ESP] = (espSlot & 0xFFFF0000u) | (r[ESP] & 0xFFFF);
        return 9;
    }
    case 0x62: {                          // BOUND
        modrm(); if (mod == 3) faultNoErr(6);
        int s = osz();
        int32_t idx, lo, hi;
        if (s == 2) { idx = int16_t(r[reg]); lo = int16_t(rd16(eaSeg, eaOff)); hi = int16_t(rd16(eaSeg, (eaOff + 2) & (as32 ? 0xFFFFFFFFu : 0xFFFF))); }
        else { idx = int32_t(r[reg]); lo = int32_t(rd32(eaSeg, eaOff)); hi = int32_t(rd32(eaSeg, eaOff + 4)); }
        if (idx < lo || idx > hi) faultNoErr(5);
        return 7;
    }
    case 0x63: {                          // ARPL
        needPmode();
        modrm();
        uint16_t d = uint16_t(getRM(2)), s = uint16_t(r[reg]);
        if ((d & 3) < (s & 3)) { setRM(2, (d & ~3u) | (s & 3)); eflags |= ZF; }
        else eflags &= ~ZF;
        return 9;
    }
    case 0x68: push(fetchOp(), osz()); return 1;
    case 0x6A: push(fetchSimm8(), osz()); return 1;
    case 0x69: case 0x6B: {
        modrm();
        int s = osz();
        uint32_t a = getRM(s);
        uint32_t b = op == 0x69 ? fetchOp() : fetchSimm8();
        int64_t res;
        bool ov;
        if (s == 2) { res = int64_t(int16_t(a)) * int16_t(b); ov = res != int16_t(res); }
        else { res = int64_t(int32_t(a)) * int32_t(b); ov = res != int32_t(res); }
        setReg(s, reg, uint32_t(res));
        setF(CF, ov); setF(OF, ov);
        szp(uint32_t(res), s);
        return 13;
    }
    case 0x6C: case 0x6D: case 0x6E: case 0x6F: stringOp(op); return 0;
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
        uint32_t d = fetchSimm8();
        if (cond(op & 15)) {
            uint32_t t = (eip + d) & (os32 ? 0xFFFFFFFFu : 0xFFFF);
            if (t > seg[CS].hi) fault(13, 0);
            eip = t; return 3;
        }
        return 1;
    }
    case 0x80: case 0x81: case 0x82: case 0x83: {
        int sz = op & 1 ? osz() : 1;
        modrm();
        uint32_t a = getRM(sz);
        uint32_t b = op == 0x81 ? fetchOp() : op == 0x83 ? fetchSimm8() : fetch8();
        uint32_t res = alu(reg, a, b, sz);
        if (reg != 7) setRM(sz, res);
        return mod == 3 ? 1 : 3;
    }
    case 0x84: case 0x85: { int sz = op & 1 ? osz() : 1; modrm(); alu(4, getRM(sz), getReg(sz, reg), sz); return 1; }
    case 0x86: case 0x87: {
        int sz = op & 1 ? osz() : 1; modrm();
        uint32_t a = getRM(sz), b = getReg(sz, reg);
        setRM(sz, b); setReg(sz, reg, a);
        return mod == 3 ? 3 : 5;
    }
    case 0x88: case 0x89: { int sz = op & 1 ? osz() : 1; modrm(); setRM(sz, getReg(sz, reg)); return 1; }
    case 0x8A: case 0x8B: { int sz = op & 1 ? osz() : 1; modrm(); setReg(sz, reg, getRM(sz)); return 1; }
    case 0x8C: {
        modrm(); if (reg > 5) faultNoErr(6);
        if (mod == 3) setReg(osz(), rm, seg[reg].sel); else wr16(eaSeg, eaOff, seg[reg].sel);
        return 3;
    }
    case 0x8D: {
        modrm(); if (mod == 3) faultNoErr(6);
        setReg(osz(), reg, eaOff);
        return 1;
    }
    case 0x8E: {
        modrm(); if (reg > 5 || reg == CS) faultNoErr(6);
        uint16_t v = uint16_t(getRM(2));
        loadSeg(reg, v);
        if (reg == SS) inhibitIrq = true;
        return 3;
    }
    case 0x8F: {
        uint8_t b = fetch8(); mod = b >> 6; reg = (b >> 3) & 7; rm = b & 7;
        if (reg) faultNoErr(6);
        int s = osz();
        uint32_t v = peek(s, 0);
        setSp(sp() + s);
        if (mod != 3) decodeModrm();
        setRM(s, v);
        return 6;
    }
    case 0x90: return 1;
    case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
        int s = osz(); uint32_t a = getReg(s, EAX); setReg(s, EAX, getReg(s, op & 7)); setReg(s, op & 7, a); return 3;
    }
    case 0x98:
        if (os32) r[EAX] = uint32_t(int32_t(int16_t(r[EAX])));
        else r[EAX] = (r[EAX] & 0xFFFF0000u) | uint16_t(int16_t(int8_t(r[EAX])));
        return 3;
    case 0x99:
        if (os32) r[EDX] = (r[EAX] & 0x80000000u) ? 0xFFFFFFFFu : 0;
        else r[EDX] = (r[EDX] & 0xFFFF0000u) | ((r[EAX] & 0x8000) ? 0xFFFF : 0);
        return 3;
    case 0x9A: {
        uint32_t off = fetchOp(); uint16_t sel = fetch16();
        farJump(sel, off, true, osz());
        return 18;
    }
    case 0x9B:
        if ((cr0 & (CR0_MP | CR0_TS)) == (CR0_MP | CR0_TS)) faultNoErr(7);
        if (fpu) fpu->wait();
        if (fpu5) fpu5->wait();
        return 1;
    case 0x9C:
        if (v86() && iopl() < 3) {
            if (!vme() || os32) fault(13, 0);
            push((readFlags() & ~uint32_t(IF)) | IOPL | ((eflags & VIF) ? uint32_t(IF) : 0u), 2);
            return 4;
        }
        push(os32 ? (readFlags() & 0x00FCFFFFu) : readFlags(), osz());
        return 4;
    case 0x9D: {
        if (v86() && iopl() < 3) {
            if (!vme() || os32) fault(13, 0);
            uint32_t v = peek(2, 0);
            if ((v & TF) || ((v & IF) && (eflags & VIP))) fault(13, 0);
            setSp(sp() + 2);
            setFlags(v, 0xFFFF & ~uint32_t(IF | IOPL));
            setF(VIF, (v & IF) != 0);
            return 9;
        }
        uint32_t v = pop(osz());
        setFlags(v, os32 ? 0xFFFFFFFFu : 0xFFFF);
        return 9;
    }
    case 0x9E: eflags = (eflags & ~0xD5u) | (r8(4) & 0xD5u) | 2; return 2;
    case 0x9F: setR8(4, uint8_t(readFlags())); return 3;
    case 0xA0: case 0xA1: case 0xA2: case 0xA3: {
        int sz = op & 1 ? osz() : 1;
        uint32_t off = as32 ? fetch32() : fetch16();
        int s = sdef(DS);
        if (op < 0xA2) setReg(sz, EAX, rdSz(s, off, sz)); else wrSz(s, off, sz, getReg(sz, EAX));
        return 1;
    }
    case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB:
    case 0xAC: case 0xAD: case 0xAE: case 0xAF: stringOp(op); return 0;
    case 0xA8: alu(4, r8(0), fetch8(), 1); return 1;
    case 0xA9: { int s = osz(); alu(4, r[EAX], fetchOp(), s); return 1; }
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
        setR8(op & 7, fetch8()); return 1;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
        setReg(osz(), op & 7, fetchOp()); return 1;
    case 0xC0: case 0xC1: {
        int sz = op & 1 ? osz() : 1; modrm();
        uint32_t v = getRM(sz); unsigned c = fetch8();
        setRM(sz, shift(reg, v, c, sz)); return 3;
    }
    case 0xC2: case 0xC3: {
        uint32_t n = op == 0xC2 ? fetch16() : 0;
        int s = osz();
        uint32_t t = peek(s, 0);
        if (t > seg[CS].hi) fault(13, 0);
        setSp(sp() + s + n);
        eip = t;
        return 5;
    }
    case 0xC4: case 0xC5: lxs(op == 0xC4 ? ES : DS); return 6;
    case 0xC6: case 0xC7: {
        int sz = op & 1 ? osz() : 1; modrm();
        if (reg) faultNoErr(6);
        uint32_t v = sz == 1 ? fetch8() : fetchOp();
        setRM(sz, v); return 1;
    }
    case 0xC8: doEnter(); return 14;
    case 0xC9: {
        uint32_t bp = r[EBP] & spMask();
        uint32_t v = rdSz(SS, bp, osz());
        setSp(bp + osz());
        setReg(osz(), EBP, v);
        return 5;
    }
    case 0xCA: case 0xCB: { uint32_t n = op == 0xCA ? fetch16() : 0; farReturn(osz(), n); return 13; }
    case 0xCC: interrupt(3, INT_SOFT, false, 0, eip); return 26;
    case 0xCD: {
        uint8_t v = fetch8();
        if (v86() && (iopl() < 3 || vme())) { softIntV86(v); return 30; }
        interrupt(v, INT_SOFT, false, 0, eip);
        return 30;
    }
    case 0xCE: if (eflags & OF) { interrupt(4, INT_SOFT, false, 0, eip); return 28; } return 3;
    case 0xCF: iret(osz()); return 15;
    case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
        int sz = op & 1 ? osz() : 1; modrm();
        uint32_t v = getRM(sz);
        unsigned c = op < 0xD2 ? 1 : r8(1);
        setRM(sz, shift(reg, v, c, sz)); return 3;
    }
    case 0xD4: case 0xD5: case 0xD6: bcd(op); return 15;
    case 0xD7: {
        uint32_t off = (r[EBX] + r8(0)) & (as32 ? 0xFFFFFFFFu : 0xFFFF);
        setR8(0, rd8(sdef(DS), off)); return 4;
    }
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
        fpuOp(op); return 4;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: {
        uint32_t d = fetchSimm8();
        uint32_t cm = as32 ? 0xFFFFFFFFu : 0xFFFF;
        uint32_t c = r[ECX] & cm;
        bool jump;
        if (op == 0xE3) jump = c == 0;
        else {
            c = (c - 1) & cm;
            r[ECX] = (r[ECX] & ~cm) | c;
            jump = c != 0;
            if (op == 0xE0) jump = jump && !(eflags & ZF);
            if (op == 0xE1) jump = jump && (eflags & ZF);
        }
        if (jump) {
            uint32_t t = (eip + d) & (os32 ? 0xFFFFFFFFu : 0xFFFF);
            if (t > seg[CS].hi) fault(13, 0);
            eip = t; return 7;
        }
        return 3;
    }
    case 0xE4: setR8(0, uint8_t(ioIn(fetch8(), 1))); return 14;
    case 0xE5: { uint8_t p = fetch8(); setReg(osz(), EAX, ioIn(p, osz())); return 14; }
    case 0xE6: { uint8_t p = fetch8(); ioOut(p, r8(0), 1); return 16; }
    case 0xE7: { uint8_t p = fetch8(); ioOut(p, r[EAX], osz()); return 16; }
    case 0xE8: {
        uint32_t d = fetchOp();
        uint32_t t = (eip + d) & (os32 ? 0xFFFFFFFFu : 0xFFFF);
        if (t > seg[CS].hi) fault(13, 0);
        push(eip, osz());
        eip = t; return 3;
    }
    case 0xE9: case 0xEB: {
        uint32_t d = op == 0xE9 ? fetchOp() : fetchSimm8();
        uint32_t t = (eip + d) & (os32 ? 0xFFFFFFFFu : 0xFFFF);
        if (t > seg[CS].hi) fault(13, 0);
        eip = t; return 3;
    }
    case 0xEA: { uint32_t off = fetchOp(); uint16_t sel = fetch16(); farJump(sel, off, false, osz()); return 17; }
    case 0xEC: setR8(0, uint8_t(ioIn(uint16_t(r[EDX]), 1))); return 14;
    case 0xED: setReg(osz(), EAX, ioIn(uint16_t(r[EDX]), osz())); return 14;
    case 0xEE: ioOut(uint16_t(r[EDX]), r8(0), 1); return 16;
    case 0xEF: ioOut(uint16_t(r[EDX]), r[EAX], osz()); return 16;
    case 0xF1: interrupt(1, INT_ICEBP, false, 0, eip); return 26;
    case 0xF4:
        if (pmode() && cpl != 0) fault(13, 0);
        halted = true; return 4;
    case 0xF5: eflags ^= CF; return 2;
    case 0xF6: group3(1); return 0;
    case 0xF7: group3(osz()); return 0;
    case 0xF8: eflags &= ~CF; return 2;
    case 0xF9: eflags |= CF; return 2;
    case 0xFA:
        if (pmode() && (v86() ? iopl() < 3 : cpl > iopl())) {
            if (v86() ? vme() : cpl == 3 && (cr4 & CR4_PVI)) { eflags &= ~VIF; return 5; }
            fault(13, 0);
        }
        eflags &= ~IF; return 5;
    case 0xFB:
        if (pmode() && (v86() ? iopl() < 3 : cpl > iopl())) {
            if ((v86() ? vme() : cpl == 3 && (cr4 & CR4_PVI)) && !(eflags & VIP)) { eflags |= VIF; return 5; }
            fault(13, 0);
        }
        if (!(eflags & IF)) inhibitIrq = true;
        eflags |= IF; return 5;
    case 0xFC: eflags &= ~DF; return 2;
    case 0xFD: eflags |= DF; return 2;
    case 0xFE: {
        modrm();
        if (reg > 1) faultNoErr(6);
        setRM(1, incdec(getRM(1), reg == 1, 1)); return mod == 3 ? 1 : 3;
    }
    case 0xFF: group5(); return 0;
    }
    faultNoErr(6);
}

void CpuX86::lxs(int s) {
    modrm(); if (mod == 3) faultNoErr(6);
    int sz = osz();
    uint32_t off = rdSz(eaSeg, eaOff, sz);
    uint16_t sel = rd16(eaSeg, (eaOff + sz) & (as32 ? 0xFFFFFFFFu : 0xFFFF));
    loadSeg(s, sel);
    if (s == SS) inhibitIrq = true;
    setReg(sz, reg, off);
}

void CpuX86::doEnter() {
    uint32_t size = fetch16();
    int level = fetch8() & 31;
    int s = osz();
    uint32_t m = spMask();
    uint32_t spv = sp();
    uint32_t bp = r[EBP];
    // Do all the stack writes before changing anything.
    spv = (spv - s) & m;
    wrSz(SS, spv, s, bp);
    uint32_t frame = spv;
    if (level > 0) {
        uint32_t b = bp;
        for (int i = 1; i < level; i++) {
            b = (b - s) & m;
            uint32_t v = rdSz(SS, b, s);
            spv = (spv - s) & m;
            wrSz(SS, spv, s, v);
        }
        spv = (spv - s) & m;
        wrSz(SS, spv, s, frame);
    }
    spv = (spv - size) & m;
    // The 386 checks the final stack pointer is writable.
    if (size) chk(SS, spv, 1, true);
    setReg(s, EBP, frame);
    setSp(spv);
    cyc += level * 4;
}

void CpuX86::group3(int sz) {
    modrm();
    uint32_t m = MASK[sz];
    switch (reg) {
    case 0: case 1: { uint32_t a = getRM(sz); uint32_t b = sz == 1 ? fetch8() : fetchOp(); alu(4, a, b, sz); cyc += 1; return; }
    case 2: setRM(sz, ~getRM(sz) & m); cyc += mod == 3 ? 1 : 3; return;
    case 3: { uint32_t a = getRM(sz); uint32_t res = alu(5, 0, a, sz); setRM(sz, res); setF(CF, a != 0); cyc += mod == 3 ? 1 : 3; return; }
    case 4: {
        uint32_t b = getRM(sz);
        if (sz == 1) { uint32_t res = r8(0) * b; r[EAX] = (r[EAX] & 0xFFFF0000u) | (res & 0xFFFF); bool c = res > 0xFF; setF(CF, c); setF(OF, c); szp(res, 1); }
        else if (sz == 2) { uint32_t res = (r[EAX] & 0xFFFF) * b; setReg(2, EAX, res); setReg(2, EDX, res >> 16); bool c = (res >> 16) != 0; setF(CF, c); setF(OF, c); szp(res, 2); }
        else { uint64_t res = uint64_t(r[EAX]) * b; r[EAX] = uint32_t(res); r[EDX] = uint32_t(res >> 32); bool c = r[EDX] != 0; setF(CF, c); setF(OF, c); szp(uint32_t(res), 4); }
        cyc += 13 + (sz == 4 ? 26 : sz == 2 ? 13 : 0);
        return;
    }
    case 5: {
        uint32_t b = getRM(sz);
        bool c;
        if (sz == 1) { int32_t res = int8_t(r8(0)) * int8_t(b); r[EAX] = (r[EAX] & 0xFFFF0000u) | (uint32_t(res) & 0xFFFF); c = res != int8_t(res); szp(uint32_t(res), 1); }
        else if (sz == 2) { int32_t res = int16_t(r[EAX]) * int16_t(b); setReg(2, EAX, uint32_t(res)); setReg(2, EDX, uint32_t(res) >> 16); c = res != int16_t(res); szp(uint32_t(res), 2); }
        else { int64_t res = int64_t(int32_t(r[EAX])) * int32_t(b); r[EAX] = uint32_t(res); r[EDX] = uint32_t(uint64_t(res) >> 32); c = res != int32_t(res); szp(uint32_t(res), 4); }
        setF(CF, c); setF(OF, c);
        cyc += 13 + (sz == 4 ? 26 : sz == 2 ? 13 : 0);
        return;
    }
    case 6: {
        uint32_t b = getRM(sz);
        if (!b) faultNoErr(0);
        if (sz == 1) {
            uint32_t a = r[EAX] & 0xFFFF; uint32_t q = a / b;
            if (q > 0xFF) faultNoErr(0);
            r[EAX] = (r[EAX] & 0xFFFF0000u) | ((a % b) << 8) | q;
        } else if (sz == 2) {
            uint32_t a = ((r[EDX] & 0xFFFF) << 16) | (r[EAX] & 0xFFFF); uint32_t q = a / b;
            if (q > 0xFFFF) faultNoErr(0);
            setReg(2, EAX, q); setReg(2, EDX, a % b);
        } else {
            uint64_t a = (uint64_t(r[EDX]) << 32) | r[EAX]; uint64_t q = a / b;
            if (q > 0xFFFFFFFFu) faultNoErr(0);
            r[EAX] = uint32_t(q); r[EDX] = uint32_t(a % b);
        }
        cyc += sz == 1 ? 16 : sz == 2 ? 24 : 40;
        return;
    }
    default: {
        uint32_t b = getRM(sz);
        if (!b) faultNoErr(0);
        if (sz == 1) {
            int32_t a = int16_t(r[EAX]); int32_t d = int8_t(b);
            int32_t q = a / d, rr = a % d;
            if (q > 127 || q < -128) faultNoErr(0);
            r[EAX] = (r[EAX] & 0xFFFF0000u) | ((uint32_t(rr) & 0xFF) << 8) | (uint32_t(q) & 0xFF);
        } else if (sz == 2) {
            int32_t a = int32_t(((r[EDX] & 0xFFFF) << 16) | (r[EAX] & 0xFFFF)); int32_t d = int16_t(b);
            if (a == INT32_MIN && d == -1) faultNoErr(0);
            int32_t q = a / d, rr = a % d;
            if (q > 32767 || q < -32768) faultNoErr(0);
            setReg(2, EAX, uint32_t(q)); setReg(2, EDX, uint32_t(rr));
        } else {
            int64_t a = int64_t((uint64_t(r[EDX]) << 32) | r[EAX]); int64_t d = int32_t(b);
            if (a == INT64_MIN && d == -1) faultNoErr(0);
            int64_t q = a / d, rr = a % d;
            if (q > INT32_MAX || q < INT32_MIN) faultNoErr(0);
            r[EAX] = uint32_t(q); r[EDX] = uint32_t(rr);
        }
        cyc += sz == 1 ? 19 : sz == 2 ? 27 : 43;
        return;
    }
    }
}

void CpuX86::group5() {
    modrm();
    int s = osz();
    switch (reg) {
    case 0: case 1: setRM(s, incdec(getRM(s), reg == 1, s)); cyc += mod == 3 ? 1 : 3; return;
    case 2: {
        uint32_t t = getRM(s);
        if (!os32) t &= 0xFFFF;
        if (t > seg[CS].hi) fault(13, 0);
        push(eip, s); eip = t; cyc += 5; return;
    }
    case 3: case 5: {
        if (mod == 3) faultNoErr(6);
        uint32_t off = rdSz(eaSeg, eaOff, s);
        uint16_t sel = rd16(eaSeg, (eaOff + s) & (as32 ? 0xFFFFFFFFu : 0xFFFF));
        farJump(sel, off, reg == 3, s);
        cyc += 18; return;
    }
    case 4: {
        uint32_t t = getRM(s);
        if (!os32) t &= 0xFFFF;
        if (t > seg[CS].hi) fault(13, 0);
        eip = t; cyc += 5; return;
    }
    case 6: push(getRM(s), s); cyc += 4; return;
    default: faultNoErr(6);
    }
}

void CpuX86::bcd(uint8_t op) {
    uint8_t al = r8(0);
    switch (op) {
    case 0x27: {   // DAA
        uint8_t old = al; bool oc = eflags & CF; bool c = false;
        if ((al & 0xF) > 9 || (eflags & AF)) { c = oc || al > 0xF9; al += 6; eflags |= AF; } else eflags &= ~AF;
        if (old > 0x99 || oc) { al += 0x60; c = true; }
        setF(CF, c); setR8(0, al); szp(al, 1);
        return;
    }
    case 0x2F: {   // DAS
        uint8_t old = al; bool oc = eflags & CF; bool c = false;
        if ((al & 0xF) > 9 || (eflags & AF)) { c = oc || al < 6; al -= 6; eflags |= AF; } else eflags &= ~AF;
        if (old > 0x99 || oc) { al -= 0x60; c = true; }
        setF(CF, c); setR8(0, al); szp(al, 1);
        return;
    }
    case 0x37: case 0x3F: {   // AAA / AAS
        bool adj = (al & 0xF) > 9 || (eflags & AF);
        uint16_t ax = uint16_t(r[EAX]);
        if (adj) {
            if (op == 0x37) ax = uint16_t(ax + 0x106); else ax = uint16_t(ax - 0x106);
            eflags |= AF | CF;
        } else eflags &= ~(AF | CF);
        ax &= 0xFF0F;
        setReg(2, EAX, ax);
        szp(ax & 0xFF, 1);
        return;
    }
    case 0xD4: {   // AAM
        uint8_t b = fetch8();
        if (!b) faultNoErr(0);
        setR8(4, al / b); setR8(0, al % b);
        szp(al % b, 1);
        eflags &= ~(CF | OF | AF);
        return;
    }
    case 0xD5: {   // AAD
        uint8_t b = fetch8();
        uint8_t ah = r8(4);
        uint8_t res = uint8_t(alu(0, al, uint8_t(ah * b), 1));
        setR8(0, res); setR8(4, 0);
        return;
    }
    default:       // SALC
        setR8(0, (eflags & CF) ? 0xFF : 0);
        return;
    }
}

// ---------------------------------------------------------------- strings

bool CpuX86::stringStep(uint8_t op, int sz, uint32_t am) {
    int d = (eflags & DF) ? -sz : sz;
    uint32_t si = r[ESI] & am, di = r[EDI] & am;
    auto advSi = [&]() { r[ESI] = (r[ESI] & ~am) | ((si + d) & am); };
    auto advDi = [&]() { r[EDI] = (r[EDI] & ~am) | ((di + d) & am); };
    switch (op) {
    case 0x6C: case 0x6D: {
        uint16_t port = uint16_t(r[EDX]);
        checkIo(port, sz);
        if (dbgOn) watchIo(port, sz);
        chk(ES, di, sz, true);
        uint32_t v = sz == 1 ? bus->in8(port) : sz == 2 ? bus->in16(port) : bus->in32(port);
        wrSz(ES, di, sz, v); advDi(); cyc += 17; return false;
    }
    case 0x6E: case 0x6F: {
        uint16_t port = uint16_t(r[EDX]);
        uint32_t v = rdSz(sdef(DS), si, sz);
        checkIo(port, sz);
        if (dbgOn) watchIo(port, sz);
        if (sz == 1) bus->out8(port, uint8_t(v)); else if (sz == 2) bus->out16(port, uint16_t(v)); else bus->out32(port, v);
        advSi(); cyc += 17; return false;
    }
    case 0xA4: case 0xA5: { uint32_t v = rdSz(sdef(DS), si, sz); wrSz(ES, di, sz, v); advSi(); advDi(); cyc += 3; return false; }
    case 0xA6: case 0xA7: {
        uint32_t a = rdSz(sdef(DS), si, sz), b = rdSz(ES, di, sz);
        alu(7, a, b, sz); advSi(); advDi(); cyc += 5; return true;
    }
    case 0xAA: case 0xAB: wrSz(ES, di, sz, getReg(sz, EAX)); advDi(); cyc += 2; return false;
    case 0xAC: case 0xAD: setReg(sz, EAX, rdSz(sdef(DS), si, sz)); advSi(); cyc += 3; return false;
    default: { uint32_t b = rdSz(ES, di, sz); alu(7, getReg(sz, EAX), b, sz); advDi(); cyc += 4; return true; }
    }
}

void CpuX86::stringOp(uint8_t op) {
    int sz = (op & 1) ? osz() : 1;
    uint32_t am = as32 ? 0xFFFFFFFFu : 0xFFFF;
    if (!rep) { stringStep(op, sz, am); return; }
    cyc += 5;
    // Run a batch, then let interrupts in by restarting the instruction.
    for (int n = 0; n < 512; n++) {
        uint32_t c = r[ECX] & am;
        if (!c) return;
        bool cmp = stringStep(op, sz, am);
        r[ECX] = (r[ECX] & ~am) | ((c - 1) & am);
        startFlags = eflags;             // a fault in a later iteration keeps these
        if (cmp) {
            bool z = (eflags & ZF) != 0;
            if (rep == 0xF3 && !z) return;
            if (rep == 0xF2 && z) return;
        }
        if (model >= M586 && special()) break;   // a trap after every turn
    }
    if (r[ECX] & am) eip = startEip;
}

// ---------------------------------------------------------------- 0F xx

void CpuX86::bitOp(int kind, bool immediate) {
    // kind: 0 BT, 1 BTS, 2 BTR, 3 BTC
    int s = osz();
    uint32_t bits = s * 8;
    uint32_t v, off;
    if (immediate) off = fetch8() & (bits - 1);
    else off = getReg(s, reg);
    if (mod == 3) {
        uint32_t o = off & (bits - 1);
        v = getReg(s, rm);
        setF(CF, (v >> o) & 1);
        if (kind) {
            uint32_t b = 1u << o;
            v = kind == 1 ? (v | b) : kind == 2 ? (v & ~b) : (v ^ b);
            setReg(s, rm, v);
        }
        cyc += 3;
        return;
    }
    uint32_t addr = eaOff;
    uint32_t o;
    if (immediate) o = off;
    else {
        int32_t so = s == 2 ? int32_t(int16_t(off)) : int32_t(off);
        addr += uint32_t((so >> (s == 2 ? 4 : 5)) * s);
        if (!as32) addr &= 0xFFFF;
        o = uint32_t(so) & (bits - 1);
    }
    v = rdSz(eaSeg, addr, s);
    setF(CF, (v >> o) & 1);
    if (kind) {
        uint32_t b = 1u << o;
        v = kind == 1 ? (v | b) : kind == 2 ? (v & ~b) : (v ^ b);
        wrSz(eaSeg, addr, s, v);
    }
    cyc += 6;
}

void CpuX86::cpuid() {
    if (model >= M586 && r[EAX] == 1) {
        r[EAX] = 0x0543; r[EBX] = r[ECX] = 0;
        r[EDX] = 0x008001BF;             // FPU VME DE PSE TSC MSR MCE CX8 MMX
        return;
    }
    switch (r[EAX]) {
    case 0: r[EAX] = 1; r[EBX] = 0x756E6547; r[EDX] = 0x49656E69; r[ECX] = 0x6C65746E; break;  // GenuineIntel
    case 1: r[EAX] = 0x0480; r[EBX] = 0; r[ECX] = 0; r[EDX] = fpu ? 1 : 0; break;
    default: r[EAX] = r[EBX] = r[ECX] = r[EDX] = 0; break;
    }
}

// The second bytes of the MMX instructions.
static inline bool mmxCode(uint8_t op) {
    return mmxFn[op] || op == 0x6E || op == 0x6F || (op >= 0x71 && op <= 0x73) || op == 0x77 || op == 0x7E || op == 0x7F;
}

int CpuX86::execute0F() {
    uint8_t op = fetch8();
    curOp = uint16_t(0x100 | op);
    if (model >= M586 && mmxCode(op)) return mmxOp(op);
    switch (op) {
    case 0x00: group6(); return 10;
    case 0x01: group7(); return 10;
    case 0x02: larLsl(false); return 15;
    case 0x03: larLsl(true); return 15;
    case 0x06:
        if (pmode() && cpl != 0) fault(13, 0);
        cr0 &= ~CR0_TS; return 7;
    case 0x08: case 0x09:
        if (model < M486) faultNoErr(6);
        if (pmode() && cpl != 0) fault(13, 0);
        return 4;
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x26: {
        uint8_t b = fetch8(); mod = 3; reg = (b >> 3) & 7; rm = b & 7;
        if (model >= M586 && (op == 0x24 || op == 0x26)) faultNoErr(6);   // no test registers
        if (pmode() && cpl != 0) fault(13, 0);
        if (model >= M586 && (op & 1)) { moveDebugReg(op == 0x23); return 4; }
        switch (op) {
        case 0x20:
            if (reg == 0) r[rm] = cr0;
            else if (reg == 2) r[rm] = cr2;
            else if (reg == 3) r[rm] = cr3;
            else if (reg == 4 && model >= M486) r[rm] = cr4;
            else faultNoErr(6);
            break;
        case 0x22:
            if (reg == 0) loadCr0(r[rm]);
            else if (reg == 2) cr2 = r[rm];
            else if (reg == 3) { cr3 = r[rm] & 0xFFFFF018u; flushTlb(); }
            else if (reg == 4 && model >= M586) loadCr4(r[rm]);
            else if (reg == 4 && model >= M486) cr4 = r[rm] & 0;
            else faultNoErr(6);
            break;
        case 0x21: r[rm] = dr[(reg == 4 || reg == 5) ? reg + 2 : reg]; break;
        case 0x23: dr[(reg == 4 || reg == 5) ? reg + 2 : reg] = r[rm]; break;
        case 0x24: r[rm] = 0; break;
        default: break;
        }
        return 4;
    }
    case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87:
    case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8E: case 0x8F: {
        uint32_t d = fetchOp();
        if (cond(op & 15)) {
            uint32_t t = (eip + d) & (os32 ? 0xFFFFFFFFu : 0xFFFF);
            if (t > seg[CS].hi) fault(13, 0);
            eip = t; return 3;
        }
        return 1;
    }
    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
    case 0x98: case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F:
        modrm(); setRM(1, cond(op & 15) ? 1 : 0); return 3;
    case 0xA0: push(seg[FS].sel, osz()); return 3;
    case 0xA8: push(seg[GS].sel, osz()); return 3;
    case 0xA1: { uint32_t v = peek(2, 0); loadSeg(FS, uint16_t(v)); setSp(sp() + osz()); return 3; }
    case 0xA9: { uint32_t v = peek(2, 0); loadSeg(GS, uint16_t(v)); setSp(sp() + osz()); return 3; }
    case 0xA2:
        if (model < M486) faultNoErr(6);
        cpuid(); return 14;
    case 0x30: if (model < M586) break; wrmsr(); return 30;
    case 0x31:
        if (model < M586) break;
        if ((cr4 & CR4_TSD) && cpl != 0) fault(13, 0);
        { uint64_t t = tsc(); r[EAX] = uint32_t(t); r[EDX] = uint32_t(t >> 32); }
        return 6;
    case 0x32: if (model < M586) break; rdmsr(); return 20;
    case 0x33: {
        if (model < M586) break;
        if (!(cr4 & CR4_PCE) && cpl != 0) fault(13, 0);
        if (r[ECX] > 1) fault(13, 0);
        uint64_t t = readCtr(int(r[ECX]));
        r[EAX] = uint32_t(t); r[EDX] = uint32_t(t >> 32);
        return 10;
    }
    case 0xC7: if (model < M586) break; cmpxchg8b(); return 10;
    case 0xA3: modrm(); bitOp(0, false); return 0;
    case 0xAB: modrm(); bitOp(1, false); return 0;
    case 0xB3: modrm(); bitOp(2, false); return 0;
    case 0xBB: modrm(); bitOp(3, false); return 0;
    case 0xBA: modrm(); if (reg < 4) faultNoErr(6); bitOp(reg - 4, true); return 0;
    case 0xA4: case 0xA5: case 0xAC: case 0xAD: {
        modrm();
        int s = osz();
        uint32_t a = getRM(s);
        unsigned c = (op & 1) ? r8(1) : fetch8();
        uint32_t res = shld(a, getReg(s, reg), c, s, op >= 0xAC);
        setRM(s, res);
        return 3;
    }
    case 0xAF: {
        modrm();
        int s = osz();
        uint32_t b = getRM(s), a = getReg(s, reg);
        int64_t res; bool ov;
        if (s == 2) { res = int64_t(int16_t(a)) * int16_t(b); ov = res != int16_t(res); }
        else { res = int64_t(int32_t(a)) * int32_t(b); ov = res != int32_t(res); }
        setReg(s, reg, uint32_t(res));
        setF(CF, ov); setF(OF, ov);
        szp(uint32_t(res), s);
        return 13;
    }
    case 0xB0: case 0xB1: {
        if (model < M486) faultNoErr(6);
        int sz = op & 1 ? osz() : 1;
        modrm();
        uint32_t d = getRM(sz), a = getReg(sz, EAX);
        alu(7, a, d, sz);
        if (eflags & ZF) setRM(sz, getReg(sz, reg));
        else { setRM(sz, d); setReg(sz, EAX, d); }
        return 6;
    }
    case 0xB2: lxs(SS); return 7;
    case 0xB4: lxs(FS); return 7;
    case 0xB5: lxs(GS); return 7;
    case 0xB6: modrm(); setReg(osz(), reg, getRM(1)); return 3;
    case 0xB7: modrm(); setReg(osz(), reg, getRM(2)); return 3;
    case 0xBE: modrm(); setReg(osz(), reg, uint32_t(int32_t(int8_t(getRM(1))))); return 3;
    case 0xBF: modrm(); setReg(osz(), reg, uint32_t(int32_t(int16_t(getRM(2))))); return 3;
    case 0xBC: case 0xBD: {
        modrm();
        int s = osz();
        uint32_t v = getRM(s);
        if (!v) { eflags |= ZF; return 6; }
        eflags &= ~ZF;
        int i;
        if (op == 0xBC) { i = 0; while (!((v >> i) & 1)) i++; }
        else { i = s * 8 - 1; while (!((v >> i) & 1)) i--; }
        setReg(s, reg, uint32_t(i));
        return 6 + i / 4;
    }
    case 0xC0: case 0xC1: {
        if (model < M486) faultNoErr(6);
        int sz = op & 1 ? osz() : 1;
        modrm();
        uint32_t d = getRM(sz), s = getReg(sz, reg);
        uint32_t res = alu(0, d, s, sz);
        setRM(sz, res);
        setReg(sz, reg, d);
        if (mod == 3) setRM(sz, res);    // the sum wins if both are one register
        return 3;
    }
    case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xCC: case 0xCD: case 0xCE: case 0xCF: {
        if (model < M486) faultNoErr(6);
        uint32_t v = r[op & 7];
        uint32_t sw = (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24);
        if (os32) r[op & 7] = sw; else r[op & 7] = (r[op & 7] & 0xFFFF0000u);
        return 1;
    }
    }
    faultNoErr(6);
}

void CpuX86::fpuOp(uint8_t op) {
    uint8_t b = fetch8();
    mod = b >> 6; reg = (b >> 3) & 7; rm = b & 7;
    if (mod != 3) decodeModrm();
    if (cr0 & (CR0_EM | CR0_TS)) faultNoErr(7);
    if (fpu5) { fpu5->exec(op, b); return; }
    if (!fpu) return;
    fpu->exec(op, b);
}
