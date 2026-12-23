// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Pentium's floating-point unit: host doubles for ordinary results, exact
// 80-bit arithmetic (f80.cpp) for everything else. See i587.h.
#include "i587.h"
#include "i386.h"
#include <cmath>

enum { IE = 1, DE = 2, ZE = 4, OE = 8, UE = 16, PE = 32, SFLT = 64, ES = 128,
       C0 = 0x100, C1 = 0x200, C2 = 0x400, C3 = 0x4000, CC = 0x4700, BUSY = 0x8000 };
typedef X87State S;

static inline bool nanBits(uint64_t b) { return (b << 1) > 0xFFE0000000000000ull; }

void I587::reset() {
    s.cw = 0x037F; s.sw = 0; s.top = 0;
    for (int i = 0; i < 8; i++) { s.tag[i] = S::EMPTY; s.st[i] = 0; s.man[i] = 0; s.se[i] = 0; }
    s.mmx = 0;
    s.fip = s.fdp = 0; s.fcs = s.fds = s.fop = 0;
    updateMode();
}

void I587::init() {
    s.cw = 0x037F; s.sw = 0; s.top = 0;
    for (auto& t : s.tag) t |= S::EMPTY;
    s.fip = s.fdp = 0; s.fcs = s.fds = s.fop = 0;
    updateMode();
}

void I587::updateMode() {
    bool err = (s.sw & ~s.cw & 0x3F) != 0;
    if (err) s.sw |= ES | BUSY; else { s.sw &= uint16_t(~(ES | BUSY)); s.errorSignalled = 0; }
    int pc = (s.cw >> 8) & 3;
    // An unmasked inexact result must trap; other exceptions show in the result.
    bool ok = !err && (s.cw & PE) && !(s.cw & 0x0C00) && !(exact && (pc & 1));
    s.fast = !ok ? 0 : pc == 0 ? 2 : 1;
    s.masked = !err && (s.cw & 0x3F) == 0x3F;
}

F80 I587::get(int p) const {
    switch (s.tag[p] & 3) {
    case 0: return f80FromF64(f64Bits(s.st[p]));
    case S::KIND_MMX: return f80Make(true, 0x7FFF, s.man[p]);
    default: return f80Make((s.se[p] & 0x8000) != 0, s.se[p] & 0x7FFF, s.man[p]);
    }
}

void I587::set(int p, F80 v) {
    double d;
    if (f80IsF64(v, d)) { s.st[p] = d; s.tag[p] = 0; return; }
    s.man[p] = v.m; s.se[p] = v.se; s.tag[p] = S::KIND_EXACT;
    s.st[p] = f80Nearest(v);
}

uint16_t I587::tagWord() const {
    uint16_t t = 0;
    for (int i = 0; i < 8; i++) {
        int k = 3;
        if (!(s.tag[i] & S::EMPTY)) {
            F80 v = get(i);
            k = f80IsZero(v) ? 1 : (!v.exp() || v.exp() == 0x7FFF || !(v.m & F80_ONE)) ? 2 : 0;
        }
        t |= uint16_t(k << (2 * i));
    }
    return t;
}

// ---------------------------------------------------------------- MMX

void I587::enterMmx() {
    for (int i = 0; i < 8; i++) {
        int k = s.tag[i] & 3;
        if (k == 0) { F80 v = f80FromF64(f64Bits(s.st[i])); s.man[i] = v.m; s.se[i] = v.se; k = S::KIND_EXACT; }
        s.tag[i] = uint8_t(k);
    }
    s.top = 0;
    s.mmx = 1;
}

void I587::leaveMmx() {
    if (!s.mmx) return;
    for (int i = 0; i < 8; i++)
        if ((s.tag[i] & 3) == S::KIND_MMX) {
            s.se[i] = 0xFFFF;
            s.st[i] = f64From(0xFFF8000000000000ull);
            s.tag[i] = uint8_t(S::KIND_EXACT | (s.tag[i] & S::EMPTY));
        }
    s.mmx = 0;
}

void I587::emms() {
    leaveMmx();
    for (auto& t : s.tag) t |= S::EMPTY;
    s.top = 0;
}

// ---------------------------------------------------------------- exceptions

void I587::pending() {
    // An unmasked exception from an earlier instruction is reported now.
    if (cpu->cr0 & CpuX86::CR0_NE) cpu->faultNoErr(16);
    if (s.errorSignalled) return;                    // the handler has asked to carry on
    s.errorSignalled = 1;
    cpu->fpuIrq();                                   // FERR#: IRQ 13, then come back here
    cpu->restartIfIntr();
}

bool I587::raise(uint16_t flags) {
    s.sw |= flags;
    if (!(flags & ~s.cw & 0x3F)) return true;
    s.sw |= ES | BUSY;
    s.fast = s.masked = 0; s.errorSignalled = 0;
    return false;
}

bool I587::stackFault(bool overflow) {
    if (overflow) s.sw |= C1; else s.sw &= uint16_t(~C1);
    s.sw |= SFLT;
    return raise(IE);
}

bool I587::pushRoom() { return (s.tag[phys(-1)] & S::EMPTY) != 0; }

I587::Val I587::reg(int i) const {
    int p = phys(i);
    Val v;
    v.plain = (s.tag[p] & 3) == 0;
    v.d = s.st[p];
    if (!v.plain) v.x = get(p);
    return v;
}

void I587::pushVal(const Val& v) {
    if (!pushRoom()) {
        if (!stackFault(true)) return;
        s.top = (s.top - 1) & 7;
        setEmptyNan(s.top);
        return;
    }
    s.sw &= uint16_t(~C1);
    s.top = (s.top - 1) & 7;
    if (v.plain) setPlain(s.top, v.d); else set(s.top, v.x);
}

// Store a result whose rounding and flags are in c. False: an exception that
// comes before the calculation is unmasked, and nothing has changed.
bool I587::finishMath(int dst, const F80& r, const F80Ctx& c) {
    if (c.flags & ~s.cw & (IE | DE | ZE)) { s.sw &= uint16_t(~C1); raise(c.flags & (IE | DE | ZE)); return false; }
    set(dst, r);
    s.sw = uint16_t((s.sw & ~C1) | (c.c1 ? C1 : 0));
    raise(c.flags);
    return true;
}

// ---------------------------------------------------------------- memory operands

// The return value says whether the operand is a denormal in memory: it isn't
// one in a register, but DE is raised.
bool I587::loadMem(int kind, Val& v) {
    int sg = cpu->eaSeg; uint32_t o = cpu->eaOff;
    v.plain = true;
    switch (kind) {
    case 0: {
        uint32_t b = cpu->rd32(sg, o);
        uint32_t e = b & 0x7F800000u, f = b & 0x7FFFFFu;
        if (e == 0x7F800000u && f && !(f & 0x400000u)) { v.plain = false; v.x = f80FromF32(b); v.d = 0; return false; }
        float x; memcpy(&x, &b, 4); v.d = double(x);
        return !e && f;
    }
    case 1: v.d = double(int32_t(cpu->rd32(sg, o))); return false;
    case 2: {
        uint64_t b = cpu->rd64(sg, o);
        uint64_t e = b & 0x7FF0000000000000ull, f = b & 0xFFFFFFFFFFFFFull;
        if (e == 0x7FF0000000000000ull && f && !(f >> 51)) { v.plain = false; v.x = f80FromF64(b); v.d = 0; return false; }
        v.d = f64From(b);
        return !e && f;
    }
    default: v.d = double(int16_t(cpu->rd16(sg, o))); return false;
    }
}

F80 I587::load80(uint32_t o) {
    F80 v;
    v.m = cpu->rd64(cpu->eaSeg, o);
    v.se = cpu->rd16(cpu->eaSeg, o + 8);
    return v;
}
void I587::store80(uint32_t o, const F80& v) {
    cpu->wr64(cpu->eaSeg, o, v.m);
    cpu->wr16(cpu->eaSeg, o + 8, v.se);
}

// ---------------------------------------------------------------- arithmetic

static const uint64_t EXPF = 0x7FF0000000000000ull;

// Round to 24 bits of mantissa, the exponent keeping its range.
static inline double round24(double d) {
    uint64_t b = f64Bits(d);
    if ((b & EXPF) == EXPF) return d;
    b = (b + 0x0FFFFFFFull + ((b >> 29) & 1)) & ~uint64_t(0x1FFFFFFF);
    return f64From(b);
}

// op: 0 a+b, 1 a*b, 4 a-b, 5 b-a, 6 a/b, 7 b/a. False if nothing was stored.
bool I587::arith(int op, int dst, const Val& a, const Val& b) {
    if (s.fast && a.plain && b.plain) {
        double r;
        switch (op) {
        case 0: r = a.d + b.d; break;
        case 1: r = a.d * b.d; break;
        case 4: r = a.d - b.d; break;
        case 5: r = b.d - a.d; break;
        case 6: r = a.d / b.d; break;
        default: r = b.d / a.d; break;
        }
        if (s.fast == 2) r = round24(r);
        uint64_t e = f64Bits(r) & EXPF;
        if (e - 0x0010000000000000ull < EXPF - 0x0010000000000000ull) { setPlain(dst, r); return true; }
        // An exact zero: a sum, or a zero operand.
        if (r == 0 && (op == 0 || op == 4 || op == 5 || (op == 1 && (a.d == 0 || b.d == 0))
                       || (op == 6 && a.d == 0) || (op == 7 && b.d == 0))) { setPlain(dst, r); return true; }
    }
    F80Ctx c = F80Ctx::of(s.cw);
    F80 x = wide(a), y = wide(b), r;
    switch (op) {
    case 0: r = f80Add(x, y, false, c); break;
    case 1: r = f80Mul(x, y, c); break;
    case 4: r = f80Add(x, y, true, c); break;
    case 5: r = f80Add(y, x, true, c); break;
    case 6: r = f80Div(x, y, c); break;
    default: r = f80Div(y, x, c); break;
    }
    return finishMath(dst, r, c);
}

bool I587::compare(const Val& a, const Val& b, bool quiet) {
    int r; uint16_t f = 0;
    if (a.plain && b.plain) r = a.d < b.d ? -1 : a.d > b.d ? 1 : a.d == b.d ? 0 : 2;
    else r = 3;
    if (r >= 2) {
        F80 x = wide(a), y = wide(b);
        r = f80Compare(x, y);
        if (r == 2) {
            if (!quiet || f80IsSnan(x) || f80IsSnan(y) || f80Unsupported(x) || f80Unsupported(y)) f = IE;
        } else if (f80IsDenormal(x) || f80IsDenormal(y)) f = DE;
    }
    s.sw &= uint16_t(~CC);
    if (r < 0) s.sw |= C0; else if (r == 0) s.sw |= C3; else if (r == 2) s.sw |= C0 | C2 | C3;
    return !f || raise(f);
}

bool I587::storeReal(bool dbl) {
    int sg = cpu->eaSeg; uint32_t o = cpu->eaOff;
    if (empty(0)) {
        if (s.cw & IE) { if (dbl) cpu->wr64(sg, o, 0xFFF8000000000000ull); else cpu->wr32(sg, o, 0xFFC00000u); }
        return stackFault(false);
    }
    int p = phys(0);
    if (!(s.tag[p] & 3)) {
        double d = s.st[p];
        if (dbl) { cpu->wr64(sg, o, f64Bits(d)); s.sw &= uint16_t(~C1); return true; }
        if (!(s.cw & 0x0C00)) {
            float f = float(d);
            uint32_t b; memcpy(&b, &f, 4);
            uint32_t e = b & 0x7F800000u;
            if (double(f) == d || (e && e != 0x7F800000u && (s.cw & PE))) {
                cpu->wr32(sg, o, b);
                s.sw &= uint16_t(~C1);
                if (double(f) != d) s.sw |= PE;
                return true;
            }
        }
    }
    F80Ctx c = F80Ctx::of(s.cw);
    F80 v = get(p);
    uint64_t b = dbl ? f80ToF64(v, c) : f80ToF32(v, c);
    bool stop = (c.flags & ~s.cw & (IE | OE | UE)) != 0;
    if (!stop) { if (dbl) cpu->wr64(sg, o, b); else cpu->wr32(sg, o, uint32_t(b)); }
    s.sw = uint16_t((s.sw & ~C1) | (c.c1 && !stop ? C1 : 0));
    raise(c.flags);
    return !stop;
}

static inline double roundHost(double d, int rc) {
    switch (rc) {
    case 0: return std::nearbyint(d);
    case 1: return std::floor(d);
    case 2: return std::ceil(d);
    default: return std::trunc(d);
    }
}

bool I587::storeInt(int bytes) {
    int sg = cpu->eaSeg; uint32_t o = cpu->eaOff;
    auto put = [&](uint64_t v) {
        if (bytes == 2) cpu->wr16(sg, o, uint16_t(v));
        else if (bytes == 4) cpu->wr32(sg, o, uint32_t(v));
        else cpu->wr64(sg, o, v);
    };
    if (empty(0)) {
        if (s.cw & IE) put(uint64_t(1) << (bytes * 8 - 1));
        return stackFault(false);
    }
    int p = phys(0);
    if (!(s.tag[p] & 3)) {
        double d = s.st[p], r = roundHost(d, (s.cw >> 10) & 3);
        double lim = bytes == 2 ? 32768.0 : bytes == 4 ? 2147483648.0 : 9223372036854775808.0;
        if (r >= -lim && r < lim) {                  // false for a NaN
            put(uint64_t(int64_t(r)));
            s.sw &= uint16_t(~C1);
            if (r != d) { if (std::fabs(r) > std::fabs(d)) s.sw |= C1; raise(PE); }
            return true;
        }
    }
    F80Ctx c = F80Ctx::of(s.cw);
    int64_t v = f80ToInt(get(p), bytes * 8, c);
    bool stop = (c.flags & ~s.cw & IE) != 0;
    if (!stop) put(uint64_t(v));
    s.sw = uint16_t((s.sw & ~C1) | (c.c1 ? C1 : 0));
    raise(c.flags);
    return !stop;
}

// ---------------------------------------------------------------- environment

void I587::storeEnv() {
    int sg = cpu->eaSeg; uint32_t o = cpu->eaOff;
    bool pm = cpu->pmode() && !cpu->v86();
    uint16_t tw = tagWord(), sww = statusWord();
    uint32_t ip = s.fip + (uint32_t(s.fcs) << 4), dp = s.fdp + (uint32_t(s.fds) << 4);
    if (cpu->os32) {
        cpu->wr32(sg, o, 0xFFFF0000u | s.cw); cpu->wr32(sg, o + 4, 0xFFFF0000u | sww); cpu->wr32(sg, o + 8, 0xFFFF0000u | tw);
        if (pm) {
            cpu->wr32(sg, o + 12, s.fip); cpu->wr32(sg, o + 16, s.fcs | (uint32_t(s.fop & 0x7FF) << 16));
            cpu->wr32(sg, o + 20, s.fdp); cpu->wr32(sg, o + 24, 0xFFFF0000u | s.fds);
        } else {
            cpu->wr32(sg, o + 12, 0xFFFF0000u | (ip & 0xFFFF)); cpu->wr32(sg, o + 16, ((ip >> 16) << 12) | (s.fop & 0x7FF));
            cpu->wr32(sg, o + 20, 0xFFFF0000u | (dp & 0xFFFF)); cpu->wr32(sg, o + 24, (dp >> 16) << 12);
        }
    } else {
        cpu->wr16(sg, o, s.cw); cpu->wr16(sg, o + 2, sww); cpu->wr16(sg, o + 4, tw);
        if (pm) {
            cpu->wr16(sg, o + 6, uint16_t(s.fip)); cpu->wr16(sg, o + 8, s.fcs);
            cpu->wr16(sg, o + 10, uint16_t(s.fdp)); cpu->wr16(sg, o + 12, s.fds);
        } else {
            cpu->wr16(sg, o + 6, uint16_t(ip)); cpu->wr16(sg, o + 8, uint16_t(((ip >> 16) << 12) | (s.fop & 0x7FF)));
            cpu->wr16(sg, o + 10, uint16_t(dp)); cpu->wr16(sg, o + 12, uint16_t((dp >> 16) << 12));
        }
    }
}

void I587::loadEnv() {
    int sg = cpu->eaSeg; uint32_t o = cpu->eaOff;
    bool pm = cpu->pmode() && !cpu->v86();
    uint32_t w[7];
    int step = cpu->os32 ? 4 : 2;
    for (int i = 0; i < 7; i++) w[i] = cpu->os32 ? cpu->rd32(sg, o + i * step) : cpu->rd16(sg, o + i * step);
    s.cw = uint16_t((w[0] & 0x1F3F) | 0x40);
    s.sw = uint16_t(w[1] & ~0x3800u);
    s.top = int(w[1] >> 11) & 7;
    for (int i = 0; i < 8; i++) {
        s.tag[i] = uint8_t((s.tag[i] & 3) | (((w[2] >> (2 * i)) & 3) == 3 ? S::EMPTY : 0));
    }
    if (pm) {
        s.fip = w[3]; s.fcs = uint16_t(w[4]); s.fdp = w[5]; s.fds = uint16_t(w[6]);
        if (cpu->os32) s.fop = uint16_t((w[4] >> 16) & 0x7FF);
    } else {
        s.fcs = s.fds = 0; s.fop = uint16_t(w[4] & 0x7FF);
        s.fip = (w[3] & 0xFFFF) | ((w[4] >> 12) << 16);
        s.fdp = (w[5] & 0xFFFF) | ((w[6] >> 12) << 16);
    }
    updateMode();
}

// ---------------------------------------------------------------- D9 E0-FF

void I587::fxam() {
    F80 v = get(phys(0));
    s.sw &= uint16_t(~CC);
    if (v.sign()) s.sw |= C1;
    if (empty(0)) { s.sw |= C3 | C0; return; }
    if (f80Unsupported(v)) return;
    if (f80IsNan(v)) s.sw |= C0;
    else if (f80IsInf(v)) s.sw |= C2 | C0;
    else if (f80IsZero(v)) s.sw |= C3;
    else if (f80IsDenormal(v)) s.sw |= C3 | C2;
    else s.sw |= C2;
}

// FSIN, FCOS, FSINCOS and FPTAN: the host's functions in double, with the
// argument's bits beyond a double allowed for.
void I587::trig(uint8_t op) {
    bool two = op == 0xF2 || op == 0xFB;             // leaves a second result
    s.sw &= uint16_t(~C2);
    if (empty(0) || (two && !pushRoom())) {
        if (!stackFault(!empty(0))) return;
        setEmptyNan(s.top);
        if (two) { s.top = (s.top - 1) & 7; setEmptyNan(s.top); }
        return;
    }
    int p = s.top;
    F80 x = get(p);
    F80Ctx c = F80Ctx::of(s.cw);
    F80 r1, r2 = f80Make(false, 16383, F80_ONE);
    if (f80Unsupported(x) || f80IsInf(x)) { c.flags = IE; r1 = r2 = f80Indefinite(); }
    else if (f80IsNan(x)) r1 = r2 = f80PickNan(x, x, c);
    else if (x.exp() >= 16383 + 63) { s.sw = uint16_t((s.sw | C2) & ~C1); return; }   // too big to reduce
    else if (f80IsZero(x)) r1 = op == 0xFF ? r2 : x;
    else {
        bool den = f80IsDenormal(x);
        if (x.exp() < 16383 - 40) {
            if (op == 0xFF) { r1 = r2; c.flags = PE | (den ? DE : 0); }
            else {
                F80Ctx t = c; t.bits = 64;
                r1 = f80Mul(x, r2, t);               // x itself, if tiny with the exceptions for that
                c.flags = uint16_t(t.flags | PE | (den && !(x.m & F80_ONE) ? UE : 0));
            }
        }
        else {
            c.flags = PE;
            double hi = s.st[p], lo = 0;
            if (s.tag[p] & 3) { F80Ctx t; lo = f80Nearest(f80Add(x, f80FromF64(f64Bits(hi)), true, t)); }
            double sn = 0, cs = 0;
            if (op == 0xF2) {
                double t = std::tan(hi);
                sn = t + lo * (1 + t * t); cs = 1;
            } else {
                if (op != 0xFF || lo != 0) sn = std::sin(hi);
                if (op != 0xFE || lo != 0) cs = std::cos(hi);
                double s0 = sn;
                sn += lo * cs; cs -= lo * s0;
            }
            r1 = f80FromF64(f64Bits(op == 0xFF ? cs : sn));
            if (op == 0xFB) r2 = f80FromF64(f64Bits(cs));
        }
    }
    if (!finishMath(p, r1, c)) return;
    s.sw &= uint16_t(~C1);
    if (two) { s.top = (s.top - 1) & 7; set(s.top, r2); }
}

static F80 atan2F80(F80 y, F80 x, F80Ctx& c) {
    if (f80Unsupported(x) || f80Unsupported(y)) { c.flags |= IE; return f80Indefinite(); }
    if (f80IsNan(x) || f80IsNan(y)) return f80PickNan(x, y, c);
    if (f80IsDenormal(x) || f80IsDenormal(y)) c.flags |= DE;
    if ((f80IsZero(y) && !x.sign()) || (f80IsInf(x) && !x.sign() && !f80IsInf(y))) return f80Zero(y.sign());
    c.flags |= PE;
    F80 unit = f80Make(false, 16383, F80_ONE);
    if (f80IsInf(x) != f80IsInf(y) || !x.m != !y.m) {
        // Only the signs matter: make the ordinary one 1.
        F80& v = f80IsInf(x) || (!f80IsInf(y) && !x.m) ? y : x;
        v.m = unit.m; v.se = uint16_t((v.se & 0x8000) | unit.se);
    } else if (!f80IsInf(x)) {
        // Bring both into a double's range by the same power of two.
        int xe = x.exp() ? x.exp() : 1, ye = y.exp() ? y.exp() : 1;
        if (ye - xe < -54 && !x.sign()) {
            F80Ctx t = c; t.bits = 64;
            F80 r = f80Div(y, x, t);
            c.flags |= t.flags | (r.exp() ? 0 : UE);
            return r;
        }
        int big = xe > ye ? xe : ye;
        F80Ctx t;
        F80 k = f80FromInt(16383 - big);
        x = f80Scale(x, k, t); y = f80Scale(y, k, t);
    }
    return f80FromF64(f64Bits(std::atan2(f80Nearest(y), f80Nearest(x))));
}

void I587::group9(uint8_t modrm) {
    switch (modrm) {
    case 0xE0: case 0xE1: {                          // FCHS, FABS
        if (empty(0)) { if (stackFault(false)) setEmptyNan(s.top); return; }
        int p = s.top;
        uint64_t b = f64Bits(s.st[p]);
        s.st[p] = f64From(modrm == 0xE0 ? b ^ F80_ONE : b & ~F80_ONE);
        s.se[p] = uint16_t(modrm == 0xE0 ? s.se[p] ^ 0x8000 : s.se[p] & 0x7FFF);
        s.sw &= uint16_t(~C1);
        return;
    }
    case 0xE4:                                       // FTST
        if (empty(0)) { s.sw |= C0 | C2 | C3; stackFault(false); return; }
        { Val z; z.d = 0; z.plain = true; compare(reg(0), z, false); }
        return;
    case 0xE5: fxam(); return;
    case 0xE8: case 0xE9: case 0xEA: case 0xEB: case 0xEC: case 0xED: case 0xEE: {
        // The constants, rounded as the control word says.
        static const struct { uint16_t se; uint64_t down; uint8_t near, up; } k[7] = {
            { 0x3FFF, 0x8000000000000000ull, 0, 0 },  // 1
            { 0x4000, 0xD49A784BCD1B8AFEull, 0, 1 },  // log2 10
            { 0x3FFF, 0xB8AA3B295C17F0BBull, 1, 1 },  // log2 e
            { 0x4000, 0xC90FDAA22168C234ull, 1, 1 },  // pi
            { 0x3FFD, 0x9A209A84FBCFF798ull, 1, 1 },  // log10 2
            { 0x3FFE, 0xB17217F7D1CF79ABull, 1, 1 },  // ln 2
            { 0, 0, 0, 0 },                           // 0
        };
        const auto& q = k[modrm - 0xE8];
        int rc = (s.cw >> 10) & 3;
        Val v; v.plain = false; v.d = 0;
        v.x.se = q.se; v.x.m = q.down + (rc == 0 ? q.near : rc == 2 ? q.up : 0);
        pushVal(v);
        return;
    }
    case 0xF0: case 0xFA: case 0xFC: {               // F2XM1, FSQRT, FRNDINT
        if (empty(0)) { if (stackFault(false)) setEmptyNan(s.top); return; }
        int p = s.top;
        if (!(s.tag[p] & 3)) {
            double d = s.st[p];
            if (modrm == 0xFA && s.fast && d > 0) {
                double r = std::sqrt(d);
                if (s.fast == 2) r = round24(r);
                if ((f64Bits(r) & EXPF) != EXPF) { setPlain(p, r); return; }
            }
            if (modrm == 0xFC && std::fabs(d) < 4503599627370496.0) {
                double r = roundHost(d, (s.cw >> 10) & 3);
                s.st[p] = r;
                s.sw &= uint16_t(~C1);
                if (r != d) { if (std::fabs(r) > std::fabs(d)) s.sw |= C1; raise(PE); }
                return;
            }
        }
        F80Ctx c = F80Ctx::of(s.cw);
        F80 v = get(p);
        F80 r = modrm == 0xF0 ? f80Exp2m1(v, c) : modrm == 0xFA ? f80Sqrt(v, c) : f80RoundInt(v, c);
        finishMath(p, r, c);
        return;
    }
    case 0xF1: case 0xF3: case 0xF9: {               // FYL2X, FPATAN, FYL2XP1
        if (empty(0) || empty(1)) {
            if (stackFault(false)) { setEmptyNan(phys(1)); pop(); }
            return;
        }
        F80Ctx c = F80Ctx::of(s.cw);
        F80 x = get(phys(0)), y = get(phys(1)), r;
        if (modrm == 0xF3) {
            double a = s.st[phys(1)], b = s.st[phys(0)];
            if (!((s.tag[phys(0)] | s.tag[phys(1)]) & 3) && std::fabs(a) > 1e-150 && std::fabs(a) < 1e150
                && std::fabs(b) > 1e-150 && std::fabs(b) < 1e150) {
                r = f80FromF64(f64Bits(std::atan2(a, b)));
                c.flags = PE;
            } else r = atan2F80(y, x, c);
        } else r = modrm == 0xF1 ? f80Yl2x(y, x, c) : f80Yl2xp1(y, x, c);
        if (finishMath(phys(1), r, c)) pop();
        return;
    }
    case 0xF2: case 0xFB: case 0xFE: case 0xFF: trig(modrm); return;
    case 0xF4: {                                     // FXTRACT
        if (empty(0) || !pushRoom()) {
            if (!stackFault(!empty(0))) return;
            setEmptyNan(s.top); s.top = (s.top - 1) & 7; setEmptyNan(s.top);
            return;
        }
        int p = s.top;
        F80 v = get(p), e, m = v;
        F80Ctx c = F80Ctx::of(s.cw);
        if (f80Unsupported(v)) { c.flags = IE; e = m = f80Indefinite(); }
        else if (f80IsNan(v)) e = m = f80PickNan(v, v, c);
        else if (f80IsInf(v)) e = f80Inf(false);
        else if (f80IsZero(v)) { c.flags = ZE; e = f80Inf(true); }
        else {
            if (f80IsDenormal(v)) c.flags = DE;
            int x = v.exp() ? v.exp() : 1;
            while (!(m.m & F80_ONE)) { m.m <<= 1; x--; }
            m.se = uint16_t((v.se & 0x8000) | 16383);
            e = f80FromInt(x - 16383);
        }
        if (!finishMath(p, e, c)) return;
        s.top = (s.top - 1) & 7;
        set(s.top, m);
        return;
    }
    case 0xF5: case 0xF8: case 0xFD: {               // FPREM1, FPREM, FSCALE
        if (modrm != 0xFD) s.sw &= uint16_t(~C2);
        if (empty(0) || empty(1)) { if (stackFault(false)) setEmptyNan(s.top); return; }
        F80Ctx c = F80Ctx::of(s.cw);
        F80 a = get(phys(0)), b = get(phys(1));
        if (modrm == 0xFD) { finishMath(s.top, f80Scale(a, b, c), c); return; }
        uint16_t cc;
        F80 r = f80Rem(a, b, modrm == 0xF5, c, cc);
        if (!finishMath(s.top, r, c)) return;
        if (r.exp() != 0x7FFF) s.sw = uint16_t((s.sw & ~CC) | cc);
        return;
    }
    case 0xF6: s.top = (s.top - 1) & 7; s.sw &= uint16_t(~C1); return;
    case 0xF7: s.top = (s.top + 1) & 7; s.sw &= uint16_t(~C1); return;
    }
    cpu->faultNoErr(6);
}

// ---------------------------------------------------------------- decoding

// Which encodings are instructions on the Pentium (no FCMOV, FCOMI or FISTTP).
static bool defined(uint8_t op, int mod, int reg, uint8_t m) {
    if (mod != 3) {
        switch (op) {
        case 0xD9: return reg != 1;
        case 0xDB: return reg != 1 && reg != 4 && reg != 6;
        case 0xDD: return reg != 1 && reg != 5;
        case 0xDF: return reg != 1;
        }
        return true;
    }
    switch (op) {
    case 0xD9: return m < 0xD1 || (m >= 0xD8 && m < 0xE2) || m == 0xE4 || m == 0xE5 || (m >= 0xE8 && m != 0xEF);
    case 0xDA: return m == 0xE9;
    case 0xDB: return m >= 0xE0 && m <= 0xE4;
    case 0xDD: return m < 0xF0;
    case 0xDE: return reg != 3 || m == 0xD9;
    case 0xDF: return m <= 0xE0;
    }
    return true;
}

void I587::exec(uint8_t op, uint8_t modrm) {
    int mod = modrm >> 6, r = (modrm >> 3) & 7, rm = modrm & 7;
    if (s.mmx) leaveMmx();
    if (!defined(op, mod, r, modrm)) cpu->faultNoErr(6);
    // The FN- forms don't wait for a pending exception.
    bool control = (op == 0xD9 && mod != 3 && r >= 6) || (op == 0xDB && mod == 3 && r == 4)
                || (op == 0xDD && mod != 3 && r >= 6) || (op == 0xDF && modrm == 0xE0);
    if (!control) {
        wait();
        if (!(op == 0xD9 && mod != 3 && r >= 4) && !(op == 0xDD && mod != 3 && r == 4)) {
            s.fop = uint16_t(((op & 7) << 8) | modrm);
            s.fcs = cpu->seg[CpuX86::CS].sel; s.fip = cpu->startEip;
            if (mod != 3) { s.fds = cpu->seg[cpu->eaSeg].sel; s.fdp = cpu->eaOff; }
        }
    }
    int sg = cpu->eaSeg; uint32_t o = cpu->eaOff;

    switch (op) {
    case 0xD8: case 0xDC: case 0xDA: case 0xDE: {
        if (op == 0xDA && mod == 3) { r = 3; rm = 1; }     // FUCOMPP
        bool cmp = r == 2 || r == 3;
        bool both = mod == 3 && (op == 0xDA || (op == 0xDE && r == 3));   // pops two
        Val b; bool den = false;
        if (mod != 3) den = loadMem(op == 0xD8 ? 0 : op == 0xDC ? 2 : op == 0xDA ? 1 : 3, b);
        bool toRm = mod == 3 && !cmp && (op == 0xDC || op == 0xDE);
        if (empty(0) || (mod == 3 && empty(rm))) {
            if (cmp) s.sw |= C0 | C2 | C3;
            if (!stackFault(false)) return;
            if (!cmp) setEmptyNan(phys(toRm ? rm : 0));
            if ((mod == 3 && op == 0xDE) || r == 3) pop();
            if (both) pop();
            return;
        }
        Val a = reg(0);
        if (mod == 3) b = reg(rm);
        if (cmp) {
            // A denormal in memory is an ordinary value once loaded, but counts.
            if (!compare(a, b, mod == 3 && op == 0xDA)) return;
            if (den && !(a.plain ? nanBits(f64Bits(a.d)) : f80IsNan(a.x) || f80Unsupported(a.x)) && !raise(DE)) return;
            if (r == 3 || (mod == 3 && op == 0xDE)) pop();
            if (both) pop();
            return;
        }
        if (den) {
            F80 x = wide(a);
            bool special = f80IsNan(x) || f80Unsupported(x) || (r == 7 && f80IsZero(x));
            if (!special) { s.sw &= uint16_t(~C1); if (!raise(DE)) return; }
        }
        if (!toRm) { arith(r, s.top, a, b); return; }
        // DC and DE: the destination is ST(i), and the reversed forms swap.
        if (arith(r >= 4 ? r ^ 1 : r, phys(rm), b, a) && op == 0xDE) pop();
        return;
    }
    case 0xD9:
        if (mod != 3) {
            switch (r) {
            case 0: {
                Val v;
                bool den = loadMem(0, v);
                if (!v.plain) {
                    F80Ctx c = F80Ctx::of(s.cw);
                    v.x = f80PickNan(v.x, v.x, c);
                    if (pushRoom() && !raise(c.flags)) return;
                }
                den = den && pushRoom();
                pushVal(v);
                if (den) raise(DE);
                return;
            }
            case 2: storeReal(false); return;
            case 3: if (storeReal(false)) pop(); return;
            case 4: loadEnv(); return;
            case 5: s.cw = uint16_t((cpu->rd16(sg, o) & 0x1F3F) | 0x40); updateMode(); return;
            case 6: storeEnv(); s.cw |= 0x3F; updateMode(); return;
            default: cpu->wr16(sg, o, s.cw); return;
            }
        }
        if (r == 0) {                                // FLD ST(i)
            if (empty(rm)) {
                if (stackFault(!pushRoom())) { s.top = (s.top - 1) & 7; setEmptyNan(s.top); }
                return;
            }
            pushVal(reg(rm));
            return;
        }
        if (r == 1) goto fxch;
        if (modrm == 0xD0) return;                   // FNOP
        if (r == 3) goto fstp;                       // D9 D8: FSTP again
        group9(modrm);
        return;
    case 0xDB:
        if (mod != 3) {
            switch (r) {
            case 0: { Val v; loadMem(1, v); pushVal(v); return; }
            case 2: storeInt(4); return;
            case 3: if (storeInt(4)) pop(); return;
            case 5: { Val v; v.plain = false; v.d = 0; v.x = load80(o); pushVal(v); return; }
            default:
                if (empty(0)) { if (s.cw & IE) store80(o, f80Indefinite()); if (stackFault(false)) pop(); return; }
                store80(o, get(phys(0))); s.sw &= uint16_t(~C1); pop(); return;
            }
        }
        if (modrm == 0xE2) { s.sw &= 0x7F00; updateMode(); }              // FNCLEX
        else if (modrm == 0xE3) {                                        // FNINIT
            init();
        }
        return;                                      // FENI, FDISI, FSETPM do nothing
    case 0xDD:
        if (mod != 3) {
            switch (r) {
            case 0: {
                Val v;
                bool den = loadMem(2, v);
                if (!v.plain) {
                    F80Ctx c = F80Ctx::of(s.cw);
                    v.x = f80PickNan(v.x, v.x, c);
                    if (pushRoom() && !raise(c.flags)) return;
                }
                den = den && pushRoom();
                pushVal(v);
                if (den) raise(DE);
                return;
            }
            case 2: storeReal(true); return;
            case 3: if (storeReal(true)) pop(); return;
            case 4: {                                // FRSTOR
                F80 v[8];
                uint32_t base = o + (cpu->os32 ? 28 : 14);
                for (int i = 0; i < 8; i++) v[i] = load80(base + i * 10);
                loadEnv();
                for (int i = 0; i < 8; i++) { int p = phys(i); uint8_t e = s.tag[p] & S::EMPTY; set(p, v[i]); s.tag[p] |= e; }
                return;
            }
            case 6: {                                // FNSAVE
                storeEnv();
                uint32_t base = o + (cpu->os32 ? 28 : 14);
                for (int i = 0; i < 8; i++) store80(base + i * 10, get(phys(i)));
                init();
                return;
            }
            default: cpu->wr16(sg, o, statusWord()); return;
            }
        }
        switch (r) {
        case 0: s.tag[phys(rm)] |= S::EMPTY; s.sw &= uint16_t(~C1); return;   // FFREE
        case 1: goto fxch;
        case 2: case 3: goto fstp;
        default:                                                         // FUCOM, FUCOMP
            if (empty(0) || empty(rm)) { s.sw |= C0 | C2 | C3; if (!stackFault(false)) return; }
            else if (!compare(reg(0), reg(rm), true)) return;
            if (r == 5) pop();
            return;
        }
    default:                                         // DF
        if (mod != 3) {
            switch (r) {
            case 0: { Val v; loadMem(3, v); pushVal(v); return; }
            case 2: storeInt(2); return;
            case 3: if (storeInt(2)) pop(); return;
            case 4: {                                // FBLD
                uint8_t b[10];
                for (int i = 0; i < 10; i++) b[i] = cpu->rd8(sg, o + i);
                int64_t n = 0;
                for (int i = 8; i >= 0; i--) n = n * 100 + (b[i] >> 4) * 10 + (b[i] & 15);
                Val v; v.plain = false; v.d = 0; v.x = f80FromInt(n);
                if (b[9] & 0x80) v.x.se |= 0x8000;
                pushVal(v);
                return;
            }
            case 5: {
                int64_t q = int64_t(cpu->rd64(sg, o));
                Val v; v.d = double(q);
                v.plain = q < (int64_t(1) << 53) && q > -(int64_t(1) << 53);
                if (!v.plain) v.x = f80FromInt(q);
                pushVal(v);
                return;
            }
            case 6: {                                // FBSTP
                F80Ctx c = F80Ctx::of(s.cw);
                bool none = empty(0);
                F80 x = get(phys(0));
                int64_t n = none ? 0 : f80ToInt(x, 64, c);
                uint64_t a = n < 0 ? 0 - uint64_t(n) : uint64_t(n);
                if (a >= 1000000000000000000ull) { c.flags = IE; c.c1 = false; }
                bool bad = none || (c.flags & IE);
                if (!bad || (s.cw & IE)) {
                    static const uint8_t ind[10] = { 0, 0, 0, 0, 0, 0, 0, 0xC0, 0xFF, 0xFF };
                    for (int i = 0; i < 9; i++) {
                        uint8_t lo = uint8_t(a % 10); a /= 10; uint8_t hi = uint8_t(a % 10); a /= 10;
                        cpu->wr8(sg, o + i, bad ? ind[i] : uint8_t(hi << 4 | lo));
                    }
                    cpu->wr8(sg, o + 9, bad ? ind[9] : x.sign() ? 0x80 : 0);
                }
                if (none) { if (stackFault(false)) pop(); return; }
                s.sw = uint16_t((s.sw & ~C1) | (c.c1 ? C1 : 0));
                raise(c.flags);
                if (!(c.flags & ~s.cw & IE)) pop();
                return;
            }
            default: if (storeInt(8)) pop(); return;
            }
        }
        if (r == 0) { s.tag[phys(rm)] |= S::EMPTY; pop(); s.sw &= uint16_t(~C1); return; }   // FFREEP
        if (r == 1) goto fxch;
        if (r == 2 || r == 3) { r = 3; goto fstp; }
        cpu->r[CpuX86::EAX] = (cpu->r[CpuX86::EAX] & 0xFFFF0000u) | statusWord();   // FNSTSW AX
        return;
    }
fxch: {
        int a = phys(0), b = phys(rm);
        if ((s.tag[a] | s.tag[b]) & S::EMPTY) {
            if (!stackFault(false)) return;
            if (s.tag[a] & S::EMPTY) setEmptyNan(a);
            if (s.tag[b] & S::EMPTY) setEmptyNan(b);
        }
        double d = s.st[a]; s.st[a] = s.st[b]; s.st[b] = d;
        uint64_t m = s.man[a]; s.man[a] = s.man[b]; s.man[b] = m;
        uint16_t e = s.se[a]; s.se[a] = s.se[b]; s.se[b] = e;
        uint8_t t = s.tag[a]; s.tag[a] = s.tag[b]; s.tag[b] = t;
        s.sw &= uint16_t(~C1);
        return;
    }
fstp: {                                              // FST ST(i), FSTP ST(i); D9 D8 doesn't complain of an empty one
        int a = phys(0), b = phys(rm);
        if (s.tag[a] & S::EMPTY) { if (op == 0xD9) s.sw &= uint16_t(~C1); else if (stackFault(false)) setEmptyNan(b); else return; }
        else {
            s.st[b] = s.st[a]; s.man[b] = s.man[a]; s.se[b] = s.se[a]; s.tag[b] = s.tag[a];
            s.sw &= uint16_t(~C1);
        }
        if (r == 3) pop();
        return;
    }
}

void I587::serialize(StateIO& io) {
    if (io.saving) leaveMmx();
    io.arr(s.st); io.arr(s.man); io.arr(s.se); io.arr(s.tag);
    io.v(s.top); io.v(s.cw); io.v(s.sw); io.v(s.errorSignalled);
    io.v(s.fip); io.v(s.fdp); io.v(s.fcs); io.v(s.fds); io.v(s.fop);
    if (!io.saving) {
        s.top &= 7; s.mmx = 0;
        for (auto& t : s.tag) { t &= S::EMPTY | 3; if ((t & 3) > 1) t = uint8_t((t & S::EMPTY) | 1); }
        uint8_t sig = s.errorSignalled;
        updateMode();
        if (s.sw & 0x80) s.errorSignalled = sig;
    }
}
