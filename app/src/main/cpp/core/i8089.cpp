// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "i8089.h"
#include <cstddef>

// Instruction layout (Intel): byte 0 = RRR WB AA W, byte 1 = opcode(6) MM,
// then an offset byte when AA = 01, then a literal or jump displacement of
// WB bytes. RRR names a register (or a bit number), MM a base pointer
// (GA, GB, GC, PP), AA the addressing mode (base, base + offset8,
// base + IX, base + IX with IX stepped by the operand size).

void I8089::reset() {
    chan[0] = Channel();
    chan[1] = Channel();
    started = false;
    sysbus = soc = 0;
    last = 1;
    budget = 0;
}

bool I8089::idle() const {
    for (auto& k : chan)
        if (k.attention || k.program || k.moving) return false;
    return true;
}

// The first channel attention after reset makes the chip read its set-up:
// the system bus width at FFFF6, the system configuration block pointer at
// FFFF8, the I/O bus options and the control block pointer from that
// block. It clears channel 1's busy byte when it has finished.
void I8089::startUp() {
    sysbus = rd8(false, 0xFFFF6);
    uint32_t scb = farPtr(0xFFFF8);
    soc = rd8(false, scb);
    uint32_t cb = farPtr(scb + 2);
    chan[0].cp = cb;
    chan[1].cp = (cb + 8) & 0xFFFFF;
    wr8(false, cb + 1, 0x00);
    started = true;
}

void I8089::ca(int sel) {
    if (!started) { startUp(); return; }
    chan[sel & 1].attention = true;
}

void I8089::ext(int ch, bool level) {
    Channel& k = chan[ch & 1];
    int tx = (k.cc >> 5) & 3;
    if (!level || !k.moving || !tx) return;
    if (k.have == 0) finishTransfer(k, tx);
    else k.extSeen = true;          // the byte in hand is delivered first
}

// ------------------------------------------------------------------ commands

// Priority bit, bus load limit and the interrupt control field of a CCW.
void I8089::controlField(Channel& k, int ch, uint8_t ccw) {
    k.psw = uint8_t((k.psw & ~(PSW_P | PSW_B)) | (ccw & 0x80) | ((ccw & 0x20) ? PSW_B : 0));
    switch ((ccw >> 3) & 3) {
        case 1:                                         // remove the request
            k.psw &= ~PSW_IS;
            bus->iopSintr(ch, false);
            break;
        case 2:                                         // enable
            k.psw |= PSW_IC;
            if (k.psw & PSW_IS) bus->iopSintr(ch, true);
            break;
        case 3:                                         // disable
            k.psw &= ~(PSW_IC | PSW_IS);
            bus->iopSintr(ch, false);
            break;
        default: break;
    }
}

void I8089::stop(Channel& k) {
    wr8(false, k.cp + 1, 0x00);                         // not busy
    k.program = k.moving = k.xferNext = false;
    k.have = k.sent = 0;
    k.psw &= ~(PSW_TB | PSW_XF);
}

void I8089::command(Channel& k, int ch) {
    k.attention = false;
    uint8_t ccw = rd8(false, k.cp);
    auto go = [&]() {
        wr8(false, k.cp + 1, 0xFF);                     // busy
        k.moving = k.xferNext = k.extSeen = false;
        k.have = k.sent = 0;
        k.program = true;
        k.psw = uint8_t((k.psw | PSW_TB) & ~PSW_XF);
    };
    switch (ccw & 7) {
        case 0:                                         // update the PSW only
            controlField(k, ch, ccw);
            break;
        case 1:                                         // start, program in local space
        case 3:                                         // start, program in system space
            controlField(k, ch, ccw);
            k.pp.addr = farPtr(k.cp + 2);
            k.pp.local = false;
            if ((ccw & 7) == 1) k.tp = { rd16(false, k.pp.addr), true };
            else k.tp = { farPtr(k.pp.addr), false };
            go();
            break;
        case 5: {                                       // resume a suspended channel
            uint8_t hi = rd8(false, k.pp.addr + 2);
            k.tp.addr = ((uint32_t(hi & 0xF0) << 12) + rd16(false, k.pp.addr)) & 0xFFFFF;
            k.tp.local = hi & 0x08;
            uint8_t psw = rd8(false, k.pp.addr + 3);
            go();
            k.psw = psw;
            if (psw & PSW_XF) { k.program = false; k.moving = true; }
            else k.psw |= PSW_TB;
            break;
        }
        case 6:                                         // suspend: TP and PSW to the parameter block
            wr16(false, k.pp.addr, uint16_t(k.tp.addr));
            wr8(false, k.pp.addr + 2, uint8_t(((k.tp.addr >> 12) & 0xF0) | (k.tp.local ? 0x08 : 0)));
            wr8(false, k.pp.addr + 3, k.psw);
            stop(k);
            break;
        case 7:                                         // halt
            stop(k);
            break;
        default: break;                                 // 2 and 4 are reserved
    }
}

// ------------------------------------------------------------------ scheduling

bool I8089::canRun(const Channel& k) const {
    if (k.attention || k.program) return true;
    if (!k.moving) return false;
    int syn = (k.cc >> 11) & 3;
    bool srcW = k.psw & PSW_S, dstW = k.psw & PSW_D;
    bool fetch = k.have == 0 || (!srcW && dstW && k.have == 1 && k.bc != 0);
    if (fetch) return !(syn == 1 && !k.drq);
    return !(syn == 2 && !k.drq);
}

// Transfers, and channel programs with the chain bit set, run at DMA
// priority, ahead of ordinary channel programs.
int I8089::rank(const Channel& k) const {
    if (k.attention) return 4;
    if (k.moving) return 3;
    return (k.cc & 0x100) ? 3 : 2;
}

int I8089::pick() const {
    bool r0 = canRun(chan[0]), r1 = canRun(chan[1]);
    if (!r0 || !r1) return r0 ? 0 : r1 ? 1 : -1;
    int a = rank(chan[0]), b = rank(chan[1]);
    if (a != b) return a > b ? 0 : 1;
    bool p0 = chan[0].psw & PSW_P, p1 = chan[1].psw & PSW_P;
    if (p0 != p1) return p0 ? 0 : 1;
    return last ^ 1;                                    // equal: take turns
}

void I8089::run(int cycles) {
    budget += cycles;
    while (budget > 0) {
        int ch = pick();
        if (ch < 0) { budget = 0; return; }             // idle or waiting on DRQ
        last = ch;
        budget -= step(ch);
    }
}

void I8089::runUntilBlocked(int cap) {
    while (cap > 0) {
        int ch = pick();
        if (ch < 0) return;
        last = ch;
        cap -= step(ch);
    }
}

int I8089::step(int ch) {
    Channel& k = chan[ch];
    if (k.attention) { command(k, ch); return 8; }
    if (k.moving) return moveStep(k);
    return instruction(k, ch);
}

// ------------------------------------------------------------------ DMA

// CC: 15 destination is memory (address steps), 14 source is memory, 13
// translate through GC, 12-11 synchronise (01 source, 10 destination),
// 10 source is GB (else GA), 9 lock, 8 chain, 7 single transfer, 6-5 EXT
// ends it, 4-3 byte count ends it, 2-0 mask/compare ends it. The 2-bit
// end fields pick where the program carries on: TP + 0, 4 or 8.
void I8089::finishTransfer(Channel& k, int sel) {
    k.tp.addr = (k.tp.addr + uint32_t(sel - 1) * 4) & 0xFFFFF;
    k.moving = false;
    k.program = true;
    k.extSeen = false;
    k.have = k.sent = 0;
    k.psw = uint8_t((k.psw | PSW_TB) & ~PSW_XF);
}

int I8089::moveStep(Channel& k) {
    bool gbSrc = k.cc & 0x400;
    Ptr& src = gbSrc ? k.gb : k.ga;
    Ptr& dst = gbSrc ? k.ga : k.gb;
    bool srcW = k.psw & PSW_S, dstW = k.psw & PSW_D;
    bool fetch = k.have == 0 || (!srcW && dstW && k.have == 1 && k.bc != 0);

    if (fetch) {
        int n = srcW ? 2 : 1;
        if (srcW) {
            uint16_t w = rd16(src.local, src.addr);
            k.buf[0] = uint8_t(w);
            k.buf[1] = uint8_t(w >> 8);
        } else {
            uint8_t b = rd8(src.local, src.addr);
            if (k.cc & 0x2000) b = rd8(k.gc.local, k.gc.addr + b);
            k.buf[k.have] = b;
        }
        k.have = uint8_t(k.have + n);
        if (k.cc & 0x4000) src.addr = (src.addr + n) & 0xFFFFF;
        k.bc = uint16_t(k.bc - n);
        return 4;
    }

    int n = (dstW && k.have - k.sent == 2) ? 2 : 1;
    if (n == 2) wr16(dst.local, dst.addr, uint16_t(k.buf[k.sent] | k.buf[k.sent + 1] << 8));
    else wr8(dst.local, dst.addr, k.buf[k.sent]);
    k.sent = uint8_t(k.sent + n);
    if (k.cc & 0x8000) dst.addr = (dst.addr + n) & 0xFFFFF;
    if (k.sent < k.have) return 4;

    // a whole unit delivered: see whether the transfer ends here
    int sel = 0;
    int tx = (k.cc >> 5) & 3, tbc = (k.cc >> 3) & 3, tmc = k.cc & 7;
    if (k.extSeen && tx) sel = tx;
    if (!sel && (tmc & 3)) {
        uint8_t mask = uint8_t(k.mc >> 8), want = uint8_t(k.mc);
        for (int i = 0; i < k.have && !sel; i++) {
            bool same = ((k.buf[i] ^ want) & mask) == 0;
            if (same != bool(tmc & 4)) sel = tmc & 3;
        }
    }
    if (!sel && tbc && k.bc == 0) sel = tbc;
    if (!sel && (k.cc & 0x80)) sel = 1;
    k.have = k.sent = 0;
    k.extSeen = false;
    if (sel) finishTransfer(k, sel);
    return 4;
}

// ------------------------------------------------------------------ registers

I8089::Ptr* I8089::pointer(Channel& k, int r) {
    switch (r) {
        case RGA: return &k.ga;
        case RGB: return &k.gb;
        case RGC: return &k.gc;
        case RTP: return &k.tp;
        default: return nullptr;
    }
}

uint32_t I8089::get(const Channel& k, int r) const {
    switch (r) {
        case RGA: return k.ga.addr;
        case RGB: return k.gb.addr;
        case RGC: return k.gc.addr;
        case RTP: return k.tp.addr;
        case RBC: return k.bc;
        case RIX: return k.ix;
        case RCC: return k.cc;
        default: return k.mc;
    }
}

// Arithmetic on a pointer register is 20 bits wide and keeps its tag;
// loading one from a 16-bit source sign-extends and tags it local.
void I8089::put(Channel& k, int r, uint32_t v, bool load) {
    if (Ptr* p = pointer(k, r)) {
        p->addr = v & 0xFFFFF;
        if (load) p->local = true;
        return;
    }
    uint16_t w = uint16_t(v);
    switch (r) {
        case RBC: k.bc = w; break;
        case RIX: k.ix = w; break;
        case RCC: k.cc = w; break;
        default: k.mc = w; break;
    }
}

// ------------------------------------------------------------------ programs

int I8089::instruction(Channel& k, int ch) {
    bool thenMove = k.xferNext;

    auto next8 = [&]() -> uint8_t {
        uint8_t b = rd8(k.tp.local, k.tp.addr);
        k.tp.addr = (k.tp.addr + 1) & 0xFFFFF;
        return b;
    };
    auto next16 = [&]() -> uint16_t { uint16_t lo = next8(); return uint16_t(lo | next8() << 8); };

    uint8_t b0 = next8(), b1 = next8();
    int rrr = b0 >> 5, wb = (b0 >> 3) & 3, aa = (b0 >> 1) & 3;
    bool wide = b0 & 1;
    int op = b1 >> 2;

    struct Where { bool local; uint32_t a; };
    auto locate = [&](int mode, int base) -> Where {
        const Ptr& p = base == 0 ? k.ga : base == 1 ? k.gb : base == 2 ? k.gc : k.pp;
        uint32_t a = p.addr;
        if (mode == 1) a += next8();
        else if (mode >= 2) {
            a += k.ix;
            if (mode == 3) k.ix = uint16_t(k.ix + (wide ? 2 : 1));
        }
        return { base == 3 ? false : p.local, a & 0xFFFFF };
    };
    auto literal = [&]() -> int32_t {
        if (wb == 1) return int8_t(next8());
        if (wb == 2) return int16_t(next16());
        return 0;
    };
    auto fetchOp = [&](Where w) -> int32_t {
        return wide ? int32_t(int16_t(rd16(w.local, w.a))) : int32_t(int8_t(rd8(w.local, w.a)));
    };
    auto storeOp = [&](Where w, int32_t v) {
        if (wide) wr16(w.local, w.a, uint16_t(v)); else wr8(w.local, w.a, uint8_t(v));
    };
    auto branch = [&](int32_t d, bool taken) {
        if (taken) k.tp.addr = (k.tp.addr + uint32_t(d)) & 0xFFFFF;
    };
    auto combine = [](int f, int32_t a, int32_t b) -> int32_t {
        switch (f) {
            case 0: return a + b;
            case 1: return a | b;
            case 2: return a & b;
            default: return ~b;
        }
    };
    auto storePtr = [&](Where w, const Ptr& p) {
        wr16(w.local, w.a, uint16_t(p.addr));
        wr8(w.local, w.a + 2, uint8_t(((p.addr >> 12) & 0xF0) | (p.local ? 0x08 : 0)));
    };

    Where m{ false, 0 };
    if (op >= 0x13) m = locate(aa, b1 & 3);
    // read when used: TP as an operand means the address after the literal
    auto R = [&]() { return int32_t(get(k, rrr)); };

    switch (op) {
        case 0x00:
            if (rrr == 2) {                                         // SINTR
                k.psw |= PSW_IS;
                if (k.psw & PSW_IC) bus->iopSintr(ch, true);
            } else if (rrr == 3) {                                  // XFER
                k.xferNext = true;
            } else if (rrr >= 4) {                                  // WID source, destination
                k.psw = uint8_t((k.psw & ~(PSW_S | PSW_D)) | ((rrr & 2) ? PSW_S : 0) | ((rrr & 1) ? PSW_D : 0));
            }
            break;                                                  // NOP
        case 0x02: {                                                // LPDI
            uint16_t off = next16(), seg = next16();
            if (Ptr* p = pointer(k, rrr)) *p = { ((uint32_t(seg) << 4) + off) & 0xFFFFF, false };
            break;
        }
        case 0x08: case 0x09: case 0x0A:                            // ADDI/ORI/ANDI r (JMP, LJMP on TP)
            put(k, rrr, uint32_t(combine(op - 0x08, R(), literal())), false);
            break;
        case 0x0B: put(k, rrr, uint32_t(~R()), false); break;       // NOT r
        case 0x0C: put(k, rrr, uint32_t(literal()), true); break;   // MOVI r
        case 0x0E: put(k, rrr, uint32_t(R() + 1), false); break;    // INC r
        case 0x0F: put(k, rrr, uint32_t(R() - 1), false); break;    // DEC r
        case 0x10: { int32_t d = literal(); branch(d, (R() & 0xFFFF) != 0); break; }   // JNZ r
        case 0x11: { int32_t d = literal(); branch(d, (R() & 0xFFFF) == 0); break; }   // JZ r
        case 0x12: stop(k); break;                                  // HLT
        case 0x13: storeOp(m, literal()); break;                    // MOVI m
        case 0x20: put(k, rrr, uint32_t(fetchOp(m)), true); break;  // MOV r, m
        case 0x21: storeOp(m, R()); break;                          // MOV m, r
        case 0x22:                                                  // LPD p, m
            if (Ptr* p = pointer(k, rrr))
                *p = { ((uint32_t(rd16(m.local, m.a + 2)) << 4) + rd16(m.local, m.a)) & 0xFFFFF, false };
            break;
        case 0x23:                                                  // MOVP p, m
            if (Ptr* p = pointer(k, rrr)) {
                uint8_t hi = rd8(m.local, m.a + 2);
                *p = { ((uint32_t(hi & 0xF0) << 12) + rd16(m.local, m.a)) & 0xFFFFF, bool(hi & 0x08) };
            }
            break;
        case 0x24: {                                                // MOV m, m
            int32_t v = fetchOp(m);
            uint8_t c0 = next8(), c1 = next8();
            storeOp(locate((c0 >> 1) & 3, c1 & 3), v);
            break;
        }
        case 0x25: {                                                // TSL m, value, displacement
            uint8_t set = next8();
            int32_t d = int8_t(next8());
            if (rd8(m.local, m.a)) branch(d, true);
            else wr8(m.local, m.a, set);
            break;
        }
        case 0x26: if (Ptr* p = pointer(k, rrr)) storePtr(m, *p); break;   // MOVP m, p
        case 0x27: { int32_t d = literal(); storePtr(m, k.tp); branch(d, true); break; }   // CALL
        case 0x28: case 0x29: case 0x2A:                            // ADD/OR/AND r, m
            put(k, rrr, uint32_t(combine(op - 0x28, R(), fetchOp(m))), false);
            break;
        case 0x2B: put(k, rrr, uint32_t(~fetchOp(m)), false); break;   // NOT r, m
        case 0x2C: case 0x2D: {                                     // JMCE / JMCNE
            int32_t d = literal();
            bool same = ((rd8(m.local, m.a) ^ k.mc) & (k.mc >> 8) & 0xFF) == 0;
            branch(d, op == 0x2C ? same : !same);
            break;
        }
        case 0x2E: case 0x2F: {                                     // JNBT / JBT
            int32_t d = literal();
            bool set = (rd8(m.local, m.a) >> rrr) & 1;
            branch(d, op == 0x2F ? set : !set);
            break;
        }
        case 0x30: case 0x31: case 0x32:                            // ADDI/ORI/ANDI m
            storeOp(m, combine(op - 0x30, fetchOp(m), literal()));
            break;
        case 0x34: case 0x35: case 0x36:                            // ADD/OR/AND m, r
            storeOp(m, combine(op - 0x34, fetchOp(m), R()));
            break;
        case 0x37: storeOp(m, ~fetchOp(m)); break;                  // NOT m
        case 0x38: case 0x39: {                                     // JNZ / JZ m
            int32_t d = literal();
            bool zero = fetchOp(m) == 0;
            branch(d, op == 0x39 ? zero : !zero);
            break;
        }
        case 0x3A: storeOp(m, fetchOp(m) + 1); break;               // INC m
        case 0x3B: storeOp(m, fetchOp(m) - 1); break;               // DEC m
        case 0x3D: wr8(m.local, m.a, uint8_t(rd8(m.local, m.a) | (1 << rrr))); break;    // SETB
        case 0x3E: wr8(m.local, m.a, uint8_t(rd8(m.local, m.a) & ~(1 << rrr))); break;   // CLR
        default: break;
    }

    if (thenMove && k.program) {                                    // the instruction after XFER
        k.xferNext = false;
        k.program = false;
        k.moving = true;
        k.have = k.sent = 0;
        k.extSeen = false;
        k.psw = uint8_t((k.psw | PSW_XF) & ~PSW_TB);
    }
    return 8;
}

// ------------------------------------------------------------------ state

void I8089::save(std::vector<uint8_t>& v) const {
    auto u32 = [&](uint32_t x) { for (int i = 0; i < 4; i++) v.push_back(uint8_t(x >> (8 * i))); };
    auto u16 = [&](uint16_t x) { v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8)); };
    auto ptr = [&](const Ptr& p) { u32(p.addr); v.push_back(p.local); };
    v.push_back(0x89); v.push_back(2);                              // format marker
    v.push_back(started); v.push_back(sysbus); v.push_back(soc); v.push_back(uint8_t(last));
    for (auto& k : chan) {
        ptr(k.ga); ptr(k.gb); ptr(k.gc); ptr(k.tp); ptr(k.pp);
        u16(k.bc); u16(k.ix); u16(k.cc); u16(k.mc);
        u32(k.cp);
        v.push_back(k.psw);
        v.push_back(uint8_t(k.attention | k.program << 1 | k.moving << 2 | k.xferNext << 3 | k.drq << 4 | k.extSeen << 5));
        v.push_back(k.buf[0]); v.push_back(k.buf[1]); v.push_back(k.have); v.push_back(k.sent);
    }
}

bool I8089::load(const uint8_t*& p, const uint8_t* end) {
    const size_t perChan = 5 * 5 + 4 * 2 + 4 + 1 + 1 + 4;
    if (size_t(end - p) < 6 + 2 * perChan || p[0] != 0x89 || p[1] != 2) return false;
    p += 2;
    auto u32 = [&]() { uint32_t x = p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; p += 4; return x; };
    auto u16 = [&]() { uint16_t x = uint16_t(p[0] | p[1] << 8); p += 2; return x; };
    auto ptr = [&](Ptr& q) { q.addr = u32() & 0xFFFFF; q.local = *p++ != 0; };
    started = *p++; sysbus = *p++; soc = *p++; last = *p++ & 1;
    budget = 0;
    for (auto& k : chan) {
        ptr(k.ga); ptr(k.gb); ptr(k.gc); ptr(k.tp); ptr(k.pp);
        k.bc = u16(); k.ix = u16(); k.cc = u16(); k.mc = u16();
        k.cp = u32() & 0xFFFFF;
        k.psw = *p++;
        uint8_t f = *p++;
        k.attention = f & 1; k.program = f & 2; k.moving = f & 4; k.xferNext = f & 8; k.drq = f & 16; k.extSeen = f & 32;
        k.buf[0] = *p++; k.buf[1] = *p++; k.have = *p++ & 3; k.sent = *p++ & 3;
    }
    return true;
}
