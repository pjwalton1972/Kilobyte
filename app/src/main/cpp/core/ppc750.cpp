// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ppc750.h"
#include "ppcsteps.h"
#include <cfenv>
#include <cmath>

// ---------------------------------------------------------------- set-up and time

void Ppc750::init(Bus* b, uint8_t* m, uint32_t size, uint32_t hz, uint32_t tb) {
    bus = b; ram = m; ramSize = size; cpuHz = hz; tbHz = tb; ratio = double(tb) / hz;
    reset();
}

void Ppc750::setClock(uint32_t hz) {
    tickBase = ticks(); cycleBase = nowCycles(); cpuHz = hz; ratio = double(tbHz) / hz; aimDec();
}

void Ppc750::reset() {
    if (steps) steps->forgetAll();
    lastFpSet = false; memset(r, 0, sizeof r); memset(f, 0, sizeof f); memset(cr, 0, sizeof cr); memset(spr, 0, sizeof spr);
    memset(sr, 0, sizeof sr); memset(ibat, 0, sizeof ibat); memset(dbat, 0, sizeof dbat); memset(sprg, 0, sizeof sprg);
    lr = ctr = ca = xer = fpscr = srr0 = srr1 = dar = dsisr = sdr1 = hid0 = l2cr = 0; hid1 = 0x80000000u;
    fault = event = stopNow = napping = decPending = resv = false; irq = false;
    msr = 0; tbBase = 0; tickBase = 0; cycleBase = nowCycles();
    setDec(0xFFFFFFFFu);
    setMsr(MSR_IP); pc = npc = 0xFFF00100u;
    flushTlb();
}

Ppc750::~Ppc750() { delete steps; }

// A new segment counts from the next isync, rfi or change of MSR, each of which comes back to run(): often
// all sixteen change together.
void Ppc750::setSr(uint32_t n, uint32_t v) { if (sr[n] != v) { sr[n] = v; mapStale = true; } }

void Ppc750::icbi(uint32_t ea) {
    if (!quick) event = true;
    uint32_t pa; bool w;
    if (steps && translate(ea, READ, pa, w, true) == 0) steps->forget(pa & ~31u, 32);
}

void Ppc750::flushTlb() {
    mapStale = false;
    mapGen++;
    for (auto& c : dtlb) for (auto& e : c) e.rd = e.wr = 0;
    for (auto& c : itlb) for (auto& e : c) e.tag = 0;
    event = true;                        // the page being run from may have moved
}

void Ppc750::setDec(uint32_t v) { decValue = v; decAt = ticks(); decPending = false; aimDec(); }
void Ppc750::aimDec() {
    const uint64_t t = ticks();
    uint32_t now = decValue - uint32_t(t - decAt);
    // it interrupts on going from 0 to -1: when it's negative that's a whole turn away
    decCycle = nowCycles() + uint64_t((double(now) + 1) / ratio) + 1;
    event = true;
}

void Ppc750::setMsr(uint32_t v) {
    msr = v;
    const int pr = v & MSR_PR ? 1 : 0;
    dt = dtlb[(v & MSR_DR ? 2 : 0) | pr];
    it = itlb[(v & MSR_IR ? 2 : 0) | pr];
    event = true;
}

void Ppc750::raise(uint32_t vector, uint32_t b, uint32_t at) {
    srr0 = at; srr1 = (msr & 0x87C0FFFFu) | b;
    setMsr(msr & (MSR_ILE | MSR_ME | MSR_IP));
    npc = vector | (msr & MSR_IP ? 0xFFF00000u : 0);
    fault = true; napping = false;
}

// ---------------------------------------------------------------- memory

uint32_t Ppc750::translate(uint32_t ea, Kind k, uint32_t& pa, bool& canWrite, bool quiet) {
    canWrite = true; pa = ea;
    if (!(msr & (k == EXEC ? MSR_IR : MSR_DR))) return 0;
    const bool pr = msr & MSR_PR;
    const uint32_t* bat = k == EXEC ? ibat : dbat;
    for (int i = 0; i < 8; i += 2) {
        const uint32_t u = bat[i], l = bat[i + 1];
        if (!(u & (pr ? 1 : 2))) continue;
        const uint32_t mask = ~((u & 0x1FFC) << 15 | 0x1FFFF);
        if ((ea ^ u) & mask & 0xFFFE0000u) continue;
        const int pp = l & 3;
        if (pp == 0 || (k == WRITE && pp != 2)) return 0x08000000u;
        canWrite = pp == 2;
        pa = (l & mask & 0xFFFE0000u) | (ea & ~mask);
        return 0;
    }
    const uint32_t seg = sr[ea >> 28];
    if (seg & 0x80000000u) return k == EXEC ? 0x10000000u : 0x80000000u;      // direct-store segments: not on a 750's bus
    if (k == EXEC && (seg & 0x10000000u)) return 0x10000000u;
    const uint32_t vsid = seg & 0xFFFFFF, page = ea >> 12 & 0xFFFF;
    uint32_t hash = (vsid & 0x7FFFF) ^ page;
    const uint32_t want = 0x80000000u | vsid << 7 | page >> 10;
    for (int h = 0; h < 2; h++, hash = ~hash) {
        const uint32_t at = (sdr1 & 0xFE000000u) | (((sdr1 & 0x1FF) << 16 | 0xFFFF) & (hash & 0x7FFFF) << 6 & 0x1FFFFFFu) | (sdr1 & 0x01FF0000u);
        if (at + 64 > ramSize || at + 64 < 64) break;
        for (int i = 0; i < 8; i++) {
            uint8_t* p = ram + at + i * 8;
            if (be32(p) != (want | uint32_t(h) << 6)) continue;
            uint32_t w = be32(p + 4);
            const bool key = seg & (pr ? 0x20000000u : 0x40000000u);
            const int pp = w & 3;
            const bool rd = pp || !key, wr = pp == 2 || (!key && pp < 2);
            if (k == WRITE ? !wr : !rd) return 0x08000000u;
            if (k == EXEC && (w & 8)) return 0x10000000u;                      // guarded
            const uint32_t was = w;
            w |= 0x100; if (k == WRITE) w |= 0x80;
            if (w != was && !quiet) { const uint32_t x = __builtin_bswap32(w); memcpy(p + 4, &x, 4); }
            canWrite = wr && (w & 0x80);
            pa = (w & 0xFFFFF000u) | (ea & 0xFFF);
            return 0;
        }
    }
    return 0x40000000u;
}

bool Ppc750::probe(uint32_t ea, uint32_t& pa) { bool w; return translate(ea, READ, pa, w, true) == 0; }

void Ppc750::dataFault(uint32_t ea, uint32_t b, bool write) {
    dar = ea; dsisr = b | (write ? 0x02000000u : 0);
    raise(V_DSI, 0, pc);
}

uint32_t Ppc750::loadSlow(uint32_t ea, int size) {
    if (((ea + uint32_t(size) - 1) ^ ea) & ~0xFFFu) {      // across two pages: both have to be there
        uint32_t v = 0;
        for (int i = 0; i < size; i++) { const uint32_t b = load<1>(ea + uint32_t(i)); if (fault) return 0; v = v << 8 | b; }
        return v;
    }
    uint32_t pa; bool w;
    if (uint32_t e = translate(ea, READ, pa, w)) { dataFault(ea, e, false); return 0; }
    const uint32_t page = pa & ~0xFFFu;
    if (page < ramSize) {
        Entry& e = dt[(ea >> 12) & ((1 << TLB_BITS) - 1)];
        const uint32_t tag = (ea & ~0xFFFu) + 1;
        e.rd = tag; e.wr = w ? tag : 0; e.adj = uintptr_t(ram) + page - (ea & ~0xFFFu);
        const uint8_t* p = ram + pa;
        return size == 1 ? *p : size == 2 ? uint32_t(p[0] << 8 | p[1]) : be32(p);
    }
    if (uint8_t* h = bus->memAt(page)) {
        Entry& e = dt[(ea >> 12) & ((1 << TLB_BITS) - 1)];
        const uint32_t tag = (ea & ~0xFFFu) + 1;
        e.rd = tag; e.wr = w ? tag : 0; e.adj = uintptr_t(h) - (ea & ~0xFFFu);
        const uint8_t* p = h + (pa & 0xFFF);
        return size == 1 ? *p : size == 2 ? uint32_t(p[0] << 8 | p[1]) : be32(p);
    }
    return bus->busRead(pa, size);
}

void Ppc750::storeSlow(uint32_t ea, uint32_t v, int size) {
    if (((ea + uint32_t(size) - 1) ^ ea) & ~0xFFFu) {
        uint32_t pa; bool w;
        const uint32_t last = ea + uint32_t(size) - 1;
        if (uint32_t e = translate(ea, WRITE, pa, w)) { dataFault(ea, e, true); return; }
        if (uint32_t e = translate(last, WRITE, pa, w)) { dataFault(last & ~0xFFFu, e, true); return; }
        for (int i = 0; i < size; i++) store<1>(ea + uint32_t(i), v >> (8 * (size - 1 - i)));
        return;
    }
    uint32_t pa; bool w;
    if (uint32_t e = translate(ea, WRITE, pa, w)) { dataFault(ea, e, true); return; }
    const uint32_t page = pa & ~0xFFFu;
    if (uint8_t* h = page < ramSize ? ram + page : bus->memAt(page)) {
        Entry& e = dt[(ea >> 12) & ((1 << TLB_BITS) - 1)];
        e.rd = e.wr = (ea & ~0xFFFu) + 1; e.adj = uintptr_t(h) - (ea & ~0xFFFu);
        for (int i = 0; i < size; i++) h[(pa & 0xFFF) + uint32_t(i)] = uint8_t(v >> (8 * (size - 1 - i)));
        return;
    }
    bus->busWrite(pa, v, size);
}

void Ppc750::store64(uint32_t ea, uint64_t v) {
    // the second word mustn't fault once the first is written
    if ((ea ^ (ea + 7)) & ~0xFFFu) { uint32_t pa; bool w; if (uint32_t e = translate(ea + 7, WRITE, pa, w)) { uint32_t p2; if (uint32_t e1 = translate(ea, WRITE, p2, w)) dataFault(ea, e1, true); else dataFault((ea + 7) & ~0xFFFu, e, true); return; } }
    store<4>(ea, uint32_t(v >> 32)); if (!fault) store<4>(ea + 4, uint32_t(v));
}

const uint8_t* Ppc750::fetchPage(uint32_t ea) {
    IEntry& e = it[(ea >> 12) & 255];
    const uint32_t page = ea & ~0xFFFu;
    if (e.tag == page + 1) return e.host;
    uint32_t pa; bool w;
    if (uint32_t b = translate(ea, EXEC, pa, w)) { raise(V_ISI, b, ea); return nullptr; }
    const uint8_t* h = (pa & ~0xFFFu) < ramSize ? ram + (pa & ~0xFFFu) : bus->romAt(pa & ~0xFFFu);
    if (!h) { raise(V_MCHECK, 0, ea); return nullptr; }
    e.tag = page + 1; e.host = h; e.phys = pa & ~0xFFFu;
    return h;
}

// ---------------------------------------------------------------- the loop

int Ppc750::run(int n) {
    fenv_t host; fegetenv(&host); setRounding();
    runEnd = cycles + uint64_t(n); left = n; stopNow = false;
    while (left > 0 && !stopNow) {
        if (mapStale) flushTlb();
        event = false; fault = false;
        if (nowCycles() >= decCycle) { aimDec(); event = false; decPending = true; }
        if ((irq || decPending) && (msr & MSR_EE)) {
            if (irq) raise(V_EXT, 0, pc); else { decPending = false; raise(V_DEC, 0, pc); }
            pc = npc; continue;
        }
        if (napping) {                   // until something happens
            const uint64_t now = nowCycles();
            const uint64_t skip = decCycle - now < uint64_t(left) ? decCycle - now : uint64_t(left);
            left -= int(skip); continue;
        }
        // as far as the decrementer
        const int64_t toDec = int64_t(decCycle - nowCycles());
        const int stop = toDec < left ? left - int(toDec) : 0;
        const uint8_t* page = fetchPage(pc);
        if (!page) { pc = npc; continue; }
        if (quick) { if (!steps) steps = new PpcSteps(*this); steps->run(page, stop); continue; }
        uint32_t base = pc & ~0xFFFu;
        while (left > stop) {
            const uint32_t op = be32(page + (pc & 0xFFC));
            npc = pc + 4;
            left--;
            exec(op);
            pc = npc;
            if (event) break;
            if ((pc & ~0xFFFu) != base) { page = fetchPage(pc); if (!page) { pc = npc; break; } base = pc & ~0xFFFu; }
        }
    }
    const int done = n - left;
    cycles = nowCycles(); runEnd = cycles; left = 0;
    fesetenv(&host);
    return done;
}

// ---------------------------------------------------------------- integer instructions

#define RD (op >> 21 & 31)
#define RA (op >> 16 & 31)
#define RB (op >> 11 & 31)
#define SIMM uint32_t(int32_t(int16_t(op)))
#define UIMM (op & 0xFFFF)
#define A0 (RA ? r[RA] : 0)
static inline uint32_t rol(uint32_t v, uint32_t n) { n &= 31; return n ? v << n | v >> (32 - n) : v; }
static inline uint32_t maskOf(uint32_t mb, uint32_t me) { const uint32_t a = 0xFFFFFFFFu >> mb, b = 0xFFFFFFFFu << (31 - me); return mb <= me ? a & b : a | b; }

bool Ppc750::branchTaken(uint32_t bo, uint32_t bi) {
    if (!(bo & 4)) { ctr--; if ((ctr != 0) == bool(bo & 2)) return false; }
    return (bo & 16) || (cr[bi >> 2] >> (3 - (bi & 3)) & 1) == (bo >> 3 & 1);
}

void Ppc750::exec(uint32_t op) {
    uint32_t ea, v;
    switch (op >> 26) {
    case 3: {                            // twi
        const int32_t a = int32_t(r[RA]), b = int32_t(SIMM); const uint32_t t = RD;
        if ((a < b && (t & 16)) || (a > b && (t & 8)) || (a == b && (t & 4)) || (uint32_t(a) < uint32_t(b) && (t & 2)) || (uint32_t(a) > uint32_t(b) && (t & 1))) program(0x20000);
        return;
    }
    case 7: r[RD] = r[RA] * SIMM; return;
    case 8: { const uint32_t a = r[RA], i = SIMM; r[RD] = i - a; ca = i >= a; return; }
    case 10: { const uint32_t a = r[RA], b = UIMM; cmpTo(RD >> 2, a < b, a > b); return; }
    case 11: { const int32_t a = int32_t(r[RA]), b = int32_t(SIMM); cmpTo(RD >> 2, a < b, a > b); return; }
    case 12: case 13: { const uint32_t a = r[RA], s = a + SIMM; ca = s < a; r[RD] = s; if (op >> 26 & 1) rc(s); return; }
    case 14: r[RD] = A0 + SIMM; return;
    case 15: r[RD] = A0 + (op << 16); return;
    case 16: { const uint32_t t = (op & 2 ? 0 : pc) + uint32_t(int32_t(int16_t(op & 0xFFFC))); if (op & 1) lr = pc + 4; if (branchTaken(RD, RA)) npc = t; return; }
    case 17: if (op & 2) raise(V_SC, 0, pc + 4); else program(0x80000); return;
    case 18: { const uint32_t t = (op & 2 ? 0 : pc) + uint32_t(int32_t(op << 6) >> 6 & ~3); if (op & 1) lr = pc + 4; npc = t; return; }
    case 19: exec19(op); return;
    case 20: { const uint32_t m = maskOf(op >> 6 & 31, op >> 1 & 31); v = (rol(r[RD], RB) & m) | (r[RA] & ~m); r[RA] = v; if (op & 1) rc(v); return; }
    case 21: v = rol(r[RD], RB) & maskOf(op >> 6 & 31, op >> 1 & 31); r[RA] = v; if (op & 1) rc(v); return;
    case 23: v = rol(r[RD], r[RB]) & maskOf(op >> 6 & 31, op >> 1 & 31); r[RA] = v; if (op & 1) rc(v); return;
    case 24: r[RA] = r[RD] | UIMM; return;
    case 25: r[RA] = r[RD] | op << 16; return;
    case 26: r[RA] = r[RD] ^ UIMM; return;
    case 27: r[RA] = r[RD] ^ op << 16; return;
    case 28: v = r[RD] & UIMM; r[RA] = v; rc(v); return;
    case 29: v = r[RD] & op << 16; r[RA] = v; rc(v); return;
    case 31: exec31(op); return;
#define LOAD_D(n, S, conv) case n: ea = A0 + SIMM; v = load<S>(ea); if (!fault) r[RD] = conv(v); return; \
                     case n + 1: ea = r[RA] + SIMM; v = load<S>(ea); if (!fault) { r[RA] = ea; r[RD] = conv(v); } return;
#define SX16(v) uint32_t(int32_t(int16_t(v)))
    LOAD_D(32, 4, uint32_t) LOAD_D(34, 1, uint32_t) LOAD_D(40, 2, uint32_t) LOAD_D(42, 2, SX16)
#define STORE_D(n, S) case n: store<S>(A0 + SIMM, r[RD]); return; \
                     case n + 1: ea = r[RA] + SIMM; store<S>(ea, r[RD]); if (!fault) r[RA] = ea; return;
    STORE_D(36, 4) STORE_D(38, 1) STORE_D(44, 2)
    case 46: ea = A0 + SIMM; for (uint32_t i = RD; i < 32; i++, ea += 4) { v = load<4>(ea); if (fault) return; if (i != RA || i == 0) r[i] = v; } left -= int(32 - RD) - 1; return;
    case 47: ea = A0 + SIMM; for (uint32_t i = RD; i < 32; i++, ea += 4) { store<4>(ea, r[i]); if (fault) return; } left -= int(32 - RD) - 1; return;
    default: break;
    }
    // floating point
    const uint32_t p = op >> 26;
    if (p < 48 || p == 56 || p == 57 || p == 58 || p == 60 || p == 61 || p == 62) { illegalAt = pc; illegalOp = op; program(0x80000); return; }
    if (!(msr & MSR_FP)) { raise(V_FPU, 0, pc); return; }
    switch (p) {
    case 48: case 49: ea = (p & 1 ? r[RA] : A0) + SIMM; v = load<4>(ea); if (fault) return; f[RD] = widen(v); break;
    case 50: case 51: { ea = (p & 1 ? r[RA] : A0) + SIMM; const uint64_t x = load64(ea); if (fault) return; f[RD] = x; break; }
    case 52: case 53: ea = (p & 1 ? r[RA] : A0) + SIMM; store<4>(ea, narrow(f[RD])); if (fault) return; break;
    case 54: case 55: ea = (p & 1 ? r[RA] : A0) + SIMM; store64(ea, f[RD]); if (fault) return; break;
    case 59: exec59(op); return;
    default: exec63(op); return;
    }
    if (p & 1) r[RA] = ea;
}

void Ppc750::exec19(uint32_t op) {
    const uint32_t xo = op >> 1 & 0x3FF;
    auto bit = [&](uint32_t n) { return cr[n >> 2] >> (3 - (n & 3)) & 1; };
    auto put = [&](int b) { const uint32_t d = RD; const uint8_t m = uint8_t(8 >> (d & 3)); if (b & 1) cr[d >> 2] |= m; else cr[d >> 2] &= uint8_t(~m); };
    switch (xo) {
    case 0: cr[RD >> 2] = cr[RA >> 2]; return;
    case 16: { const uint32_t t = lr & ~3u; const bool y = branchTaken(RD, RA); if (op & 1) lr = pc + 4; if (y) npc = t; return; }
    case 528: { const uint32_t t = ctr & ~3u; const bool y = branchTaken(RD | 4, RA); if (op & 1) lr = pc + 4; if (y) npc = t; return; }
    case 33: put(~(bit(RA) | bit(RB))); return;
    case 129: put(bit(RA) & ~bit(RB)); return;
    case 193: put(bit(RA) ^ bit(RB)); return;
    case 225: put(~(bit(RA) & bit(RB))); return;
    case 257: put(bit(RA) & bit(RB)); return;
    case 289: put(~(bit(RA) ^ bit(RB))); return;
    case 417: put(bit(RA) | ~bit(RB)); return;
    case 449: put(bit(RA) | bit(RB)); return;
    case 50:                             // rfi
        if (msr & MSR_PR) { program(0x40000); return; }
        npc = srr0 & ~3u; setMsr((msr & ~0x87C0FF73u & ~MSR_POW) | (srr1 & 0x87C0FF73u)); return;
    case 150: event = true; return;      // isync
    default: illegalAt = pc; illegalOp = op; program(0x80000);
    }
}

void Ppc750::strings(uint32_t op, uint32_t ea, uint32_t n, bool st) {
    uint32_t reg = RD, i = 0, v = 0;
    left -= int(n / 4);
    if (st) {
        for (; i < n; i++) { store<1>(ea + i, r[(reg + i / 4) & 31] >> (24 - 8 * (i & 3))); if (fault) return; }
        return;
    }
    for (; i < n; i++) {
        const uint32_t b = load<1>(ea + i); if (fault) return;
        v |= b << (24 - 8 * (i & 3));
        if ((i & 3) == 3 || i + 1 == n) { r[(reg + i / 4) & 31] = v; v = 0; }
    }
}

uint32_t Ppc750::readSpr(int n) {
    switch (n) {
    case 1: return getXer(); case 8: return lr; case 9: return ctr;
    case 18: return dsisr; case 19: return dar; case 22: return decValue - uint32_t(ticks() - decAt); case 25: return sdr1; case 26: return srr0; case 27: return srr1;
    case 268: return uint32_t(timebase()); case 269: return uint32_t(timebase() >> 32);
    case 272: case 273: case 274: case 275: return sprg[n - 272];
    case 287: return pvr;
    case 1008: return hid0; case 1009: return hid1; case 1017: return l2cr;
    default: break;
    }
    if (n >= 528 && n < 536) return ibat[n - 528];
    if (n >= 536 && n < 544) return dbat[n - 536];
    if (n >= 936 && n < 944) n += 16;    // the counters as programs see them
    return spr[n];
}

void Ppc750::writeSpr(int n, uint32_t v) {
    switch (n) {
    case 1: setXer(v); return; case 8: lr = v; return; case 9: ctr = v; return;
    case 18: dsisr = v; return; case 19: dar = v; return; case 22: {
        const bool was = int32_t(decValue - uint32_t(ticks() - decAt)) >= 0, pend = decPending;
        setDec(v); decPending = pend || (was && int32_t(v) < 0); return;
    }
    case 25: sdr1 = v; flushTlb(); return; case 26: srr0 = v; return; case 27: srr1 = v; return;
    case 272: case 273: case 274: case 275: sprg[n - 272] = v; return;
    case 284: { const uint64_t t = timebase(); tbBase += ((t & ~0xFFFFFFFFull) | v) - t; return; }
    case 285: { const uint64_t t = timebase(); tbBase += ((t & 0xFFFFFFFFull) | uint64_t(v) << 32) - t; return; }
    case 287: return;
    case 1008: if ((v & 0x800) && steps) steps->forgetAll(); hid0 = v & ~0xC00u; event = true; return;     // the caches' flash invalidations finish at once
    case 1009: return;
    case 1017: l2cr = v & ~1u; return;
    default: break;
    }
    if (n >= 528 && n < 536) { ibat[n - 528] = v; flushTlb(); return; }
    if (n >= 536 && n < 544) { dbat[n - 536] = v; flushTlb(); return; }
    spr[n] = v;
    if (n >= 1020 && n <= 1021 && (v & 1)) spr[n] |= 0x40000000u;      // the thermal sensor's comparison is ready
}

void Ppc750::exec31(uint32_t op) {
    const uint32_t xo = op >> 1 & 0x3FF;
    uint32_t ea, v;
    // with OE, which is the top bit of these ones' codes
    switch (xo & 0x1FF) {
#define ADDER(X, Y, C, SETCA) { const uint32_t x = X, y = Y, c = C; const uint64_t s = uint64_t(x) + y + c; const uint32_t d = uint32_t(s); if (SETCA) ca = uint32_t(s >> 32); \
        if (op & 0x400) setOv(((x ^ d) & (y ^ d)) >> 31); r[RD] = d; if (op & 1) rc(d); return; }
    case 266: ADDER(r[RA], r[RB], 0, false)
    case 10: ADDER(r[RA], r[RB], 0, true)
    case 138: ADDER(r[RA], r[RB], ca, true)
    case 234: ADDER(r[RA], 0xFFFFFFFFu, ca, true)
    case 202: ADDER(r[RA], 0, ca, true)
    case 40: ADDER(~r[RA], r[RB], 1, false)
    case 8: ADDER(~r[RA], r[RB], 1, true)
    case 136: ADDER(~r[RA], r[RB], ca, true)
    case 232: ADDER(~r[RA], 0xFFFFFFFFu, ca, true)
    case 200: ADDER(~r[RA], 0, ca, true)
    case 104: ADDER(~r[RA], 0, 1, false)
    case 235: { const int64_t p = int64_t(int32_t(r[RA])) * int32_t(r[RB]); v = uint32_t(p); if (op & 0x400) setOv(p != int32_t(v)); r[RD] = v; if (op & 1) rc(v); left--; return; }
    case 459: { const uint32_t a = r[RA], b = r[RB]; const bool bad = !b; v = bad ? 0 : a / b; if (op & 0x400) setOv(bad); r[RD] = v; if (op & 1) rc(v); left -= 18; return; }
    case 491: { const int32_t a = int32_t(r[RA]), b = int32_t(r[RB]); const bool bad = !b || (a == INT32_MIN && b == -1); v = bad ? uint32_t(a >> 31) : uint32_t(a / b); if (op & 0x400) setOv(bad); r[RD] = v; if (op & 1) rc(v); left -= 18; return; }
    default: break;
    }
#define LOGIC(n, X) case n: { const uint32_t s = r[RD], b = r[RB]; (void)b; v = X; r[RA] = v; if (op & 1) rc(v); return; }
#define SUPER if (msr & MSR_PR) { program(0x40000); return; }
#define LOAD_X(n, S, conv) case n: v = load<S>(A0 + r[RB]); if (!fault) r[RD] = conv(v); return; \
                     case n + 32: ea = r[RA] + r[RB]; v = load<S>(ea); if (!fault) { r[RA] = ea; r[RD] = conv(v); } return;
#define STORE_X(n, S) case n: store<S>(A0 + r[RB], r[RD]); return; \
                     case n + 32: ea = r[RA] + r[RB]; store<S>(ea, r[RD]); if (!fault) r[RA] = ea; return;
    switch (xo) {
    case 0: { const int32_t a = int32_t(r[RA]), b = int32_t(r[RB]); cmpTo(RD >> 2, a < b, a > b); return; }
    case 32: { const uint32_t a = r[RA], b = r[RB]; cmpTo(RD >> 2, a < b, a > b); return; }
    case 4: {
        const int32_t a = int32_t(r[RA]), b = int32_t(r[RB]); const uint32_t t = RD;
        if ((a < b && (t & 16)) || (a > b && (t & 8)) || (a == b && (t & 4)) || (uint32_t(a) < uint32_t(b) && (t & 2)) || (uint32_t(a) > uint32_t(b) && (t & 1))) program(0x20000);
        return;
    }
    case 11: v = uint32_t(uint64_t(r[RA]) * r[RB] >> 32); r[RD] = v; if (op & 1) rc(v); left--; return;
    case 75: v = uint32_t(int64_t(int32_t(r[RA])) * int32_t(r[RB]) >> 32); r[RD] = v; if (op & 1) rc(v); left--; return;
    LOGIC(28, s & b) LOGIC(60, s & ~b) LOGIC(124, ~(s | b)) LOGIC(284, ~(s ^ b)) LOGIC(316, s ^ b) LOGIC(412, s | ~b) LOGIC(444, s | b) LOGIC(476, ~(s & b))
    LOGIC(24, (b & 32) ? 0 : s << (b & 31)) LOGIC(536, (b & 32) ? 0 : s >> (b & 31))
    LOGIC(26, s ? uint32_t(__builtin_clz(s)) : 32) LOGIC(922, uint32_t(int32_t(int16_t(s)))) LOGIC(954, uint32_t(int32_t(int8_t(s))))
    case 792: case 824: {                // sraw, srawi
        const int32_t s = int32_t(r[RD]); const uint32_t n = xo == 824 ? RB : r[RB] & 63;
        if (n > 31) { v = uint32_t(s >> 31); ca = v & 1; } else { v = uint32_t(s >> n); ca = s < 0 && (uint32_t(s) & ((1u << n) - 1)); }
        r[RA] = v; if (op & 1) rc(v); return;
    }
    case 19: r[RD] = getCr(); return;
    case 144: { const uint32_t m = op >> 12 & 0xFF; v = r[RD]; for (int i = 0; i < 8; i++) if (m & (0x80 >> i)) cr[i] = v >> (28 - 4 * i) & 15; return; }
    case 512: cr[RD >> 2] = getXer() >> 28; ca = 0; xer &= 0x7F; return;
    case 83: SUPER { r[RD] = msr; } return;
    case 146: SUPER {
        const uint32_t n = r[RD]; const bool nap = (n & MSR_POW) && (hid0 & 0x00E00000u);
        setMsr(n & ~MSR_POW & 0x0007FFFFu & ~0x80u); if (nap) napping = true; return; }
    case 210: SUPER setSr(RA & 15, r[RD]); return;
    case 242: SUPER setSr(r[RB] >> 28, r[RD]); return;
    case 595: SUPER { r[RD] = sr[RA & 15]; } return;
    case 659: SUPER { r[RD] = sr[r[RB] >> 28]; } return;
    case 306: SUPER {                    // tlbie: every page with this index, in every context
        const uint32_t p = r[RB] >> 12;
        for (auto& c : dtlb) for (uint32_t k = p & 63; k < (1u << TLB_BITS); k += 64) c[k].rd = c[k].wr = 0;
        for (auto& c : itlb) for (uint32_t k = p & 63; k < 256; k += 64) c[k].tag = 0;
        event = true; return; }
    case 566: case 598: case 854: return;                    // tlbsync, sync, eieio
    case 339: { const int n = int(RA | RB << 5); if ((n & 16) && (msr & MSR_PR)) { program(0x40000); return; } r[RD] = readSpr(n); return; }
    case 467: { const int n = int(RA | RB << 5); if ((n & 16) && (msr & MSR_PR)) { program(0x40000); return; } writeSpr(n, r[RD]); return; }
    case 371: r[RD] = readSpr(int(RA | RB << 5)); return;
    LOAD_X(23, 4, uint32_t) LOAD_X(87, 1, uint32_t) LOAD_X(279, 2, uint32_t) LOAD_X(343, 2, SX16)
    STORE_X(151, 4) STORE_X(215, 1) STORE_X(407, 2)
    case 534: v = load<4>(A0 + r[RB]); if (!fault) r[RD] = __builtin_bswap32(v); return;
    case 790: v = load<2>(A0 + r[RB]); if (!fault) r[RD] = __builtin_bswap16(uint16_t(v)); return;
    case 662: store<4>(A0 + r[RB], __builtin_bswap32(r[RD])); return;
    case 918: store<2>(A0 + r[RB], __builtin_bswap16(uint16_t(r[RD]))); return;
    case 20: ea = A0 + r[RB]; v = load<4>(ea); if (!fault) { r[RD] = v; resv = true; resvAt = ea & ~31u; } return;
    case 150: {
        ea = A0 + r[RB]; bool ok = resv;
        if (ok) { store<4>(ea, r[RD]); if (fault) return; }
        resv = false; cr[0] = uint8_t((ok ? 2 : 0) | xer >> 31); return;
    }
    case 597: strings(op, A0, RB ? RB : 32, false); return;
    case 725: strings(op, A0, RB ? RB : 32, true); return;
    case 533: strings(op, A0 + r[RB], xer & 0x7F, false); return;
    case 661: strings(op, A0 + r[RB], xer & 0x7F, true); return;
    case 1014:                           // dcbz
        ea = (A0 + r[RB]) & ~31u; for (int i = 0; i < 32; i += 4) { store<4>(ea + uint32_t(i), 0); if (fault) return; } return;
    case 54: case 86: load<1>(A0 + r[RB]); return;           // dcbst, dcbf
    case 470: SUPER { const uint32_t b = load<1>(A0 + r[RB]); if (!fault) store<1>(A0 + r[RB], b); } return;       // dcbi
    case 246: case 278: case 758: return;                    // dcbtst, dcbt, dcba
    case 982: icbi(A0 + r[RB]); return;
    // floating point loads and stores
    case 535: case 567: case 599: case 631: case 663: case 695: case 727: case 759: case 983: {
        if (!(msr & MSR_FP)) { raise(V_FPU, 0, pc); return; }
        const bool up = xo & 32 && xo != 983; ea = (up ? r[RA] : A0) + r[RB];
        switch (xo & ~32u) {
        case 535: v = load<4>(ea); if (fault) return; f[RD] = widen(v); break;
        case 599: { const uint64_t x = load64(ea); if (fault) return; f[RD] = x; break; }
        case 663: store<4>(ea, narrow(f[RD])); break;
        case 727: store64(ea, f[RD]); break;
        default: store<4>(ea, uint32_t(f[RD])); break;       // stfiwx (983 & ~32 = 951)
        }
        if (up && !fault) r[RA] = ea;
        return;
    }
    default: illegalAt = pc; illegalOp = op; program(0x80000);
    }
}

// ---------------------------------------------------------------- floating point

enum : uint32_t {
    FX = 0x80000000u, FEX = 0x40000000u, VX = 0x20000000u, OX = 0x10000000u, UX = 0x08000000u, ZX = 0x04000000u, XX = 0x02000000u,
    VXSNAN = 0x01000000u, VXISI = 0x00800000u, VXIDI = 0x00400000u, VXZDZ = 0x00200000u, VXIMZ = 0x00100000u, VXVC = 0x00080000u,
    FR = 0x40000u, FI = 0x20000u, FPRF = 0x1F000u, VXSOFT = 0x400u, VXSQRT = 0x200u, VXCVI = 0x100u,
    VXALL = VXSNAN | VXISI | VXIDI | VXZDZ | VXIMZ | VXVC | VXSOFT | VXSQRT | VXCVI, STICKY = VXALL | OX | UX | ZX | XX
};
static const uint64_t QNAN = 0x7FF8000000000000ull, QUIET = 0x0008000000000000ull, SIGN = 0x8000000000000000ull;
static inline bool isNan(uint64_t v) { return (v & ~SIGN) > 0x7FF0000000000000ull; }
static inline bool isSnan(uint64_t v) { return isNan(v) && !(v & QUIET); }
static inline bool isInf(uint64_t v) { return (v & ~SIGN) == 0x7FF0000000000000ull; }
static inline bool isZero(uint64_t v) { return !(v & ~SIGN); }

uint64_t Ppc750::widen(uint32_t s) {
    const uint32_t e = s >> 23 & 0xFF, m = s & 0x7FFFFF; const uint64_t sg = uint64_t(s & 0x80000000u) << 32;
    if (e == 255) return sg | 0x7FF0000000000000ull | uint64_t(m) << 29;
    if (e) return sg | uint64_t(e + 896) << 52 | uint64_t(m) << 29;
    if (!m) return sg;
    const int n = __builtin_clz(m) - 8;
    return sg | uint64_t(897 - n) << 52 | (uint64_t(m << n) & 0x7FFFFF) << 29;
}

uint32_t Ppc750::narrow(uint64_t d) {
    const uint32_t e = uint32_t(d >> 52 & 0x7FF), s = uint32_t(d >> 32) & 0x80000000u;
    if (e > 896 || !(d & ~SIGN)) return (uint32_t(d >> 32) & 0xC0000000u) | (uint32_t(d >> 29) & 0x3FFFFFFFu);
    if (e < 874) return s;
    return s | uint32_t(((d & 0xFFFFFFFFFFFFFull) | 0x10000000000000ull) >> 29 >> (897 - e));
}

void Ppc750::setRounding() {
    static const int M[4] = { FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD };
    fesetround(M[fpscr & 3]);
}

void Ppc750::fpscrSummary() {
    fpscr &= ~0x800u;                    // reserved
    if (fpscr & VXALL) fpscr |= VX; else fpscr &= ~VX;
    const uint32_t en = fpscr >> 3 & 31, ex = fpscr >> 25 & 31;      // VE OE UE ZE XE against VX OX UX ZX XX
    if (en & ex) fpscr |= FEX; else fpscr &= ~FEX;
}
bool Ppc750::fpTrap() {
    if (!(fpscr & FEX) || !(msr & (MSR_FE0 | MSR_FE1))) return false;
    program(0x100000); return true;
}

void Ppc750::fpFlags(uint32_t set) {
    if (set & ~fpscr & STICKY) fpscr |= FX;
    fpscr |= set; fpscrSummary();
}

void Ppc750::fpClass(uint64_t v) {
    uint32_t c; const bool neg = v >> 63;
    if (isNan(v)) c = 0x11; else if (isInf(v)) c = neg ? 9 : 5; else if (isZero(v)) c = neg ? 0x12 : 2;
    else if (!(v & 0x7FF0000000000000ull)) c = neg ? 0x18 : 0x14; else c = neg ? 8 : 4;
    fpscr = (fpscr & ~FPRF) | c << 12;
}

bool Ppc750::fpEnd(uint32_t op, int d, uint64_t v, uint32_t ex) {
    syncFp();
    fpscr &= ~(FR | FI);
    if (ex) fpFlags(ex);
    const bool stopped = ((ex & VXALL) && (fpscr & 0x80)) || ((ex & ZX) && (fpscr & 0x10));
    if (!stopped) { f[d] = v; fpClass(v); }
    if (op & 1) cr1();
    if (ex && fpTrap()) return false;
    return !stopped;
}

// kind: 0 add 1 sub 2 mul 3 div 4 madd 5 msub 6 nmadd 7 nmsub
void Ppc750::fpArith(uint32_t op, int kind, bool single) {
    const uint64_t ab = f[RA], bb = kind == 2 ? 0 : f[RB], cb = f[op >> 6 & 31];
    const double a = toD(ab), b = toD(bb), c = toD(cb);
    double d;
    switch (kind) {
    case 0: d = a + b; break;
    case 1: d = a - b; break;
    case 2: d = a * c; break;
    case 3: d = a / b; left -= single ? 17 : 31; break;
    case 4: case 6: d = std::fma(a, c, b); break;
    default: d = std::fma(a, c, -b); break;
    }
    uint32_t ex = 0;
    uint64_t v = bits(d);
    const bool fused = kind >= 4;
    if ((v >> 52 & 0x7FF) == 0x7FF) {    // infinity or not a number: why?
        const bool useC = kind == 2 || fused, useB = kind != 2;
        if (isSnan(ab) || (useB && isSnan(bb)) || (useC && isSnan(cb))) ex |= VXSNAN;
        const bool anyNan = isNan(ab) || (useB && isNan(bb)) || (useC && isNan(cb));
        if (useC && ((isInf(ab) && isZero(cb)) || (isZero(ab) && isInf(cb)))) ex |= VXIMZ;
        if (anyNan) {
            v = (isNan(ab) ? ab : useB && isNan(bb) ? bb : cb) | QUIET;
            if (single) v &= ~0x1FFFFFFFull;
        } else if (isNan(v)) {
            if (kind <= 1) ex |= VXISI; else if (kind == 3) ex |= isInf(ab) ? VXIDI : VXZDZ; else if (fused && !(ex & VXIMZ)) ex |= VXISI;
            v = QNAN;
        } else {
            if (kind == 3 && isZero(bb) && !isInf(ab)) ex |= ZX;
            else if (!isInf(ab) && !(useB && isInf(bb)) && !(useC && isInf(cb))) ex |= OX | XX;
            if (kind >= 6) v ^= SIGN;
        }
        fpEnd(op, RD, v, ex);
        return;
    }
    if (single) {
        if (fused && (v & 0x1FFFFFFF) == 0x10000000) {       // looks like a tie: rounded twice it could go the wrong way
            const int rm = fegetround();
            if (rm == FE_TONEAREST) {
                volatile double va = a, vb = kind == 4 || kind == 6 ? b : -b, vc = c;
                fesetround(FE_DOWNWARD); const uint64_t lo = bits(std::fma(double(va), double(vc), double(vb)));
                fesetround(FE_UPWARD); const uint64_t hi = bits(std::fma(double(va), double(vc), double(vb)));
                fesetround(rm);
                if (lo != hi) v = (lo == v) == (d > 0) ? v + 1 : v - 1;      // a nudge towards the true value
            }
        }
        const double dd = toD(v);
        volatile float s = float(dd);
        const double w = double(float(s));
        const uint64_t wb = bits(w);
        const bool exactZero = isZero(v) && (kind <= 1 || isZero(ab) || (fused ? isZero(cb) || isZero(bb) : kind == 2 ? isZero(cb) : isInf(bb)));
        if (isInf(wb) || std::fabs(dd) > 3.4028234663852886e38) ex |= OX | XX;
        else if ((std::fabs(w) < 1.1754943508222875e-38 && w != dd) || (isZero(v) && !exactZero)) ex |= UX | XX;
        v = wb;
    } else if (!(v & 0x7FF0000000000000ull) && !(kind <= 1)) {
        // tiny: an underflow only if it isn't exact
        bool zero = isZero(ab) || (kind != 3 && isZero(cb));
        if (kind == 2) { if (!zero && std::fma(a, c, -d) != 0) ex |= UX | XX; else if (!zero && d == 0) ex |= UX | XX; }
        else if (kind == 3) { if (!zero && !isInf(bb) && (d == 0 || std::fma(d, b, -a) != 0)) ex |= UX | XX; }
    }
    if (kind >= 6) v ^= SIGN;
    fpEnd(op, RD, v, ex);
}

void Ppc750::fcmp(uint32_t op, bool ordered) {
    syncFp();
    const uint64_t ab = f[RA], bb = f[RB]; const double a = toD(ab), b = toD(bb);
    const uint8_t c = isNan(ab) || isNan(bb) ? 1 : a < b ? 8 : a > b ? 4 : 2;
    fpscr = (fpscr & ~0xF000u) | uint32_t(c) << 12;
    cr[RD >> 2] = c;
    uint32_t ex = 0;
    if (c == 1) {
        if (isSnan(ab) || isSnan(bb)) { ex = VXSNAN; if (ordered && !(fpscr & 0x80)) ex |= VXVC; }
        else if (ordered) ex = VXVC;
    }
    if (ex) { fpFlags(ex); fpTrap(); }
}

void Ppc750::fctiw(uint32_t op, bool zero) {
    syncFp();
    const uint64_t bb = f[RB]; const double b = toD(bb);
    uint32_t ex = 0; int32_t n;
    if (isNan(bb)) { n = INT32_MIN; ex = VXCVI | (isSnan(bb) ? uint32_t(VXSNAN) : 0u); }
    else {
        const double x = zero ? std::trunc(b) : std::nearbyint(b);
        if (x > 2147483647.0) { n = INT32_MAX; ex = VXCVI; } else if (x < -2147483648.0) { n = INT32_MIN; ex = VXCVI; } else { n = int32_t(x); if (x != b) ex = XX; }
    }
    fpscr &= ~(FR | FI);
    if (ex) fpFlags(ex);
    if (!((ex & VXALL) && (fpscr & 0x80))) f[RD] = 0xFFF8000000000000ull | uint32_t(n);
    if (op & 1) cr1();
    if (ex) fpTrap();
}

void Ppc750::exec59(uint32_t op) {
    switch (op >> 1 & 31) {
    case 18: fpArith(op, 3, true); return;
    case 20: fpArith(op, 1, true); return;
    case 21: fpArith(op, 0, true); return;
    case 25: fpArith(op, 2, true); return;
    case 28: fpArith(op, 5, true); return;
    case 29: fpArith(op, 4, true); return;
    case 30: fpArith(op, 7, true); return;
    case 31: fpArith(op, 6, true); return;
    case 24: {                           // fres: an estimate, good to 1 part in 256
        const uint64_t bb = f[RB]; const double b = toD(bb); uint32_t ex = 0; uint64_t v;
        if (isNan(bb)) { v = (bb | QUIET) & ~0x1FFFFFFFull; if (isSnan(bb)) ex = VXSNAN; }
        else if (isZero(bb)) { v = (bb & SIGN) | 0x7FF0000000000000ull; ex = ZX; }
        else { const float s = float(1.0 / b); v = bits(double(s)); if (std::isinf(s)) ex = OX | XX; }
        fpEnd(op, RD, v, ex); return;
    }
    default: illegalAt = pc; illegalOp = op; program(0x80000);
    }
}

void Ppc750::exec63(uint32_t op) {
    switch (op >> 1 & 31) {
    case 18: fpArith(op, 3, false); return;
    case 20: fpArith(op, 1, false); return;
    case 21: fpArith(op, 0, false); return;
    case 25: fpArith(op, 2, false); return;
    case 28: fpArith(op, 5, false); return;
    case 29: fpArith(op, 4, false); return;
    case 30: fpArith(op, 7, false); return;
    case 31: fpArith(op, 6, false); return;
    case 23: { const uint64_t ab = f[RA]; f[RD] = !isNan(ab) && toD(ab) >= 0 ? f[op >> 6 & 31] : f[RB]; if (op & 1) cr1(); return; }
    case 26: {                           // frsqrte: an estimate, good to 1 part in 32
        const uint64_t bb = f[RB]; uint32_t ex = 0; uint64_t v;
        if (isNan(bb)) { v = bb | QUIET; if (isSnan(bb)) ex = VXSNAN; }
        else if (isZero(bb)) { v = (bb & SIGN) | 0x7FF0000000000000ull; ex = ZX; }
        else if (bb >> 63) { v = QNAN; ex = VXSQRT; }
        else v = bits(1.0 / std::sqrt(toD(bb)));
        fpEnd(op, RD, v, ex); return;
    }
    default: break;
    }
    const uint64_t bb = f[RB];
    syncFp();
    switch (op >> 1 & 0x3FF) {
    case 0: fcmp(op, false); return;
    case 32: fcmp(op, true); return;
    case 12: {                           // frsp
        if (isNan(bb)) { fpEnd(op, RD, (bb | QUIET) & ~0x1FFFFFFFull, isSnan(bb) ? uint32_t(VXSNAN) : 0u); return; }
        const double d = toD(bb); volatile float s = float(d); const double w = double(float(s)); uint32_t ex = 0;
        if (std::isinf(w) && !isInf(bb)) ex = OX | XX; else if (std::fabs(w) < 1.1754943508222875e-38 && w != d) ex = UX | XX; else if (w != d) ex = XX;
        fpEnd(op, RD, bits(w), ex); return;
    }
    case 14: fctiw(op, false); return;
    case 15: fctiw(op, true); return;
    case 40: f[RD] = bb ^ SIGN; if (op & 1) cr1(); return;
    case 72: f[RD] = bb; if (op & 1) cr1(); return;
    case 136: f[RD] = bb | SIGN; if (op & 1) cr1(); return;
    case 264: f[RD] = bb & ~SIGN; if (op & 1) cr1(); return;
    case 38: case 70: {                  // mtfsb1, mtfsb0
        const uint32_t m = 0x80000000u >> RD;
        if (!(m & (FEX | VX))) { if ((op >> 1 & 0x3FF) == 38) { if (m & STICKY & ~fpscr) fpscr |= FX; fpscr |= m; } else fpscr &= ~m; }
        fpscrSummary(); setRounding(); if (op & 1) cr1(); fpTrap(); return;
    }
    case 64: {                           // mcrfs
        const int s = int(28 - 4 * (RA >> 2)); cr[RD >> 2] = fpscr >> s & 15;
        fpscr &= ~((15u << s) & (FX | STICKY)); fpscrSummary(); return;
    }
    case 134: {                          // mtfsfi
        const int s = int(28 - 4 * (RD >> 2)); fpscr = (fpscr & ~(15u << s)) | (op >> 12 & 15) << s;
        fpscrSummary(); setRounding(); if (op & 1) cr1(); fpTrap(); return;
    }
    case 583: f[RD] = 0xFFF8000000000000ull | fpscr; if (op & 1) cr1(); return;
    case 711: {                          // mtfsf
        uint32_t m = 0; for (int i = 0; i < 8; i++) if (op >> 17 & (0x80 >> i)) m |= 0xF0000000u >> (4 * i);
        fpscr = (fpscr & ~m) | (uint32_t(bb) & m);
        fpscrSummary(); setRounding(); if (op & 1) cr1(); fpTrap(); return;
    }
    default: illegalAt = pc; illegalOp = op; program(0x80000);
    }
}

// ---------------------------------------------------------------- saved states

void Ppc750::serialize(StateIO& s) {
    syncFp();
    uint64_t t = timebase(); uint32_t d = readSpr(22); uint8_t pend = decPending, nap = napping, rs = resv;
    s.raw(r, 32 * sizeof r[0]); r[32] = 0; s.raw(f, sizeof f); s.v(pc); s.v(lr); s.v(ctr); s.raw(cr, 8); s.v(ca); s.v(xer); s.v(msr); s.v(fpscr);
    s.v(srr0); s.v(srr1); s.v(dar); s.v(dsisr); s.v(sdr1); s.raw(sprg, sizeof sprg); s.raw(sr, sizeof sr); s.raw(ibat, sizeof ibat); s.raw(dbat, sizeof dbat);
    s.v(hid0); s.v(l2cr); s.raw(spr, sizeof spr); s.v(t); s.v(d); s.v(pend); s.v(nap); s.v(rs); s.v(resvAt); s.v(cycles);
    if (!s.saving) {
        runEnd = cycles; left = 0; cycleBase = cycles; tickBase = 0; tbBase = t; setDec(d); decPending = pend; napping = nap; resv = rs;
        ca &= 1; for (auto& c : cr) c &= 15; pc &= ~3u; npc = pc; setMsr(msr); flushTlb(); if (steps) steps->forgetAll();
    }
}
