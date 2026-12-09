// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 80387 / 486DX floating-point unit.
#include "i387.h"
#include "i386.h"
#include <cmath>
#include <cstring>

typedef I387::F F;

static const F L2T = 3.321928094887362347870319429489390175864831393L;
static const F L2E = 1.442695040888963407359924681001892137426645954L;
static const F PI_ = 3.141592653589793238462643383279502884197169399L;
static const F LG2 = 0.301029995663981195213738894724493026768189881L;
static const F LN2 = 0.693147180559945309417232121458176568075500134L;

enum { IE = 1, DE = 2, ZE = 4, OE = 8, UE = 16, PE = 32, SFLT = 64, ES = 128,
       C0 = 0x100, C1 = 0x200, C2 = 0x400, C3 = 0x4000, BUSY = 0x8000 };

void I387::reset() {
    cw = 0x037F; sw = 0; top = 0;
    for (int i = 0; i < 8; i++) { tag[i] = 3; st[i] = 0; }
    fip = fdp = 0; fcs = fds = fop = 0;
    errorSignalled = false;
}

F I387::indefinite() const { return -std::nanl(""); }

void I387::setTag(int p) {
    F v = st[p];
    if (std::isnan(v) || std::isinf(v)) tag[p] = 2;
    else if (v == 0) tag[p] = 1;
    else tag[p] = 0;
}

uint16_t I387::tagWord() const {
    uint16_t t = 0;
    for (int i = 0; i < 8; i++) t |= uint16_t(tag[i] & 3) << (2 * i);
    return t;
}
void I387::setTagWord(uint16_t t) {
    for (int i = 0; i < 8; i++) {
        int v = (t >> (2 * i)) & 3;
        if (v == 3) tag[i] = 3; else setTag(i);
    }
}

void I387::raise(uint16_t flags) {
    sw |= flags;
    if (flags & ~cw & 0x3F) sw |= ES | BUSY;
}

bool I387::checkPending() {
    if (!(sw & ES)) return false;
    // An unmasked exception from an earlier instruction is reported now.
    if (cpu->cr0 & CpuX86::CR0_NE) cpu->faultNoErr(16);
    if (!errorSignalled) { errorSignalled = true; cpu->fpuIrq(); }
    return false;
}

void I387::wait() { checkPending(); }

void I387::push(F v) {
    top = (top - 1) & 7;
    if (tag[top] != 3) {
        // Stack overflow.
        raise(IE | SFLT | C1);
        if (cw & IE) { st[top] = indefinite(); tag[top] = 2; }
        return;
    }
    st[top] = v;
    setTag(top);
}

void I387::pop() { tag[top] = 3; top = (top + 1) & 7; }

bool I387::underflowCheck(int i) {
    if (!empty(i)) return false;
    raise(IE | SFLT);
    sw &= ~C1;
    return true;
}

F I387::rdMem(int kind) {
    int s = cpu->eaSeg; uint32_t o = cpu->eaOff;
    switch (kind) {
    case 0: { uint32_t v = cpu->rd32(s, o); float f; memcpy(&f, &v, 4); return F(f); }
    case 1: return F(int32_t(cpu->rd32(s, o)));
    case 2: { uint64_t v = cpu->rd32(s, o) | (uint64_t(cpu->rd32(s, o + 4)) << 32); double d; memcpy(&d, &v, 8); return F(d); }
    default: return F(int16_t(cpu->rd16(s, o)));
    }
}

void I387::arith(int op, F& dst, F a, F b) {
    F r;
    switch (op) {
    case 0: r = a + b; break;
    case 1: r = a * b; break;
    case 4: r = a - b; break;
    case 5: r = b - a; break;
    case 6:
        if (b == 0 && !std::isnan(a)) {
            if (a == 0) { raise(IE); if (!(cw & IE)) return; r = indefinite(); }
            else { raise(ZE); if (!(cw & ZE)) return; r = (std::signbit(a) != std::signbit(b)) ? -INFINITY : INFINITY; }
        } else r = a / b;
        break;
    default:
        if (a == 0 && !std::isnan(b)) {
            if (b == 0) { raise(IE); if (!(cw & IE)) return; r = indefinite(); }
            else { raise(ZE); if (!(cw & ZE)) return; r = (std::signbit(a) != std::signbit(b)) ? -INFINITY : INFINITY; }
        } else r = b / a;
        break;
    }
    if (std::isnan(r) && !std::isnan(a) && !std::isnan(b)) { raise(IE); if (!(cw & IE)) return; }
    // Precision control: round the result to single or double if asked.
    int pc = (cw >> 8) & 3;
    if (pc == 0) r = F(float(r));
    else if (pc == 2) r = F(double(r));
    dst = r;
}

void I387::compare(F a, F b, bool quiet) {
    sw &= ~(C0 | C2 | C3 | C1);
    if (std::isnan(a) || std::isnan(b)) {
        if (!quiet) raise(IE);
        sw |= C0 | C2 | C3;
        return;
    }
    if (a < b) sw |= C0;
    else if (a == b) sw |= C3;
}

F I387::roundToInt(F v) {
    switch ((cw >> 10) & 3) {
    case 0: return std::nearbyintl(v);
    case 1: return std::floor(v);
    case 2: return std::ceil(v);
    default: return std::trunc(v);
    }
}

int64_t I387::roundInt(F v) { return int64_t(roundToInt(v)); }

void I387::storeInt(int bytes, F v) {
    int s = cpu->eaSeg; uint32_t o = cpu->eaOff;
    F r = roundToInt(v);
    F lim = bytes == 2 ? 32768.0L : bytes == 4 ? 2147483648.0L : 9223372036854775808.0L;
    bool bad = std::isnan(r) || r >= lim || r < -lim;
    if (bad) {
        raise(IE);
        if (!(cw & IE)) return;
    } else if (r != v) raise(PE);
    if (bytes == 2) cpu->wr16(s, o, bad ? 0x8000 : uint16_t(int16_t(r)));
    else if (bytes == 4) cpu->wr32(s, o, bad ? 0x80000000u : uint32_t(int32_t(r)));
    else {
        uint64_t q = bad ? 0x8000000000000000ull : uint64_t(int64_t(r));
        cpu->wr32(s, o, uint32_t(q)); cpu->wr32(s, o + 4, uint32_t(q >> 32));
    }
}

F I387::load80(uint32_t s, uint32_t o) {
    uint64_t m = cpu->rd32(int(s), o) | (uint64_t(cpu->rd32(int(s), o + 4)) << 32);
    uint16_t se = cpu->rd16(int(s), o + 8);
    bool neg = se & 0x8000;
    int e = se & 0x7FFF;
    F v;
    if (e == 0x7FFF) {
        if ((m << 1) == 0) v = INFINITY; else v = std::nanl("");
    } else if (e == 0 && m == 0) v = 0;
    else v = std::ldexp(F(m), e - 16383 - 63);
    return neg ? -v : v;
}

void I387::store80(uint32_t s, uint32_t o, F v) {
    uint64_t m; uint16_t se;
    bool neg = std::signbit(v);
    if (std::isnan(v)) { m = 0xC000000000000000ull; se = 0x7FFF | (neg ? 0x8000 : 0); }
    else if (std::isinf(v)) { m = 0x8000000000000000ull; se = 0x7FFF | (neg ? 0x8000 : 0); }
    else if (v == 0) { m = 0; se = neg ? 0x8000 : 0; }
    else {
        int e;
        F fr = std::frexp(std::fabs(v), &e);      // [0.5, 1)
        int be = e - 1 + 16383;
        if (be <= 0) {                             // denormal
            m = uint64_t(std::ldexp(fr, 64 + be - 1));
            be = 0;
        } else {
            F sc = std::ldexp(fr, 64);
            F rr = std::nearbyintl(sc);
            if (rr >= 18446744073709551616.0L) { rr = std::ldexp(F(1), 63); be++; }
            m = uint64_t(rr);
        }
        se = uint16_t(be) | (neg ? 0x8000 : 0);
    }
    cpu->wr32(int(s), o, uint32_t(m)); cpu->wr32(int(s), o + 4, uint32_t(m >> 32));
    cpu->wr16(int(s), o + 8, se);
}

int I387::envSize() const { return cpu->os32 ? 28 : 14; }

void I387::storeEnv(bool andInit) {
    int s = cpu->eaSeg; uint32_t o = cpu->eaOff;
    bool pm = cpu->pmode() && !cpu->v86();
    uint16_t tw = tagWord();
    uint16_t sww = statusWord();
    if (cpu->os32) {
        cpu->wr32(s, o, 0xFFFF0000u | cw); cpu->wr32(s, o + 4, 0xFFFF0000u | sww); cpu->wr32(s, o + 8, 0xFFFF0000u | tw);
        if (pm) {
            cpu->wr32(s, o + 12, fip); cpu->wr32(s, o + 16, fcs | (uint32_t(fop & 0x7FF) << 16));
            cpu->wr32(s, o + 20, fdp); cpu->wr32(s, o + 24, 0xFFFF0000u | fds);
        } else {
            uint32_t ip = fip + (uint32_t(fcs) << 4), dp = fdp + (uint32_t(fds) << 4);
            cpu->wr32(s, o + 12, 0xFFFF0000u | (ip & 0xFFFF)); cpu->wr32(s, o + 16, ((ip >> 16) << 12) | (fop & 0x7FF));
            cpu->wr32(s, o + 20, 0xFFFF0000u | (dp & 0xFFFF)); cpu->wr32(s, o + 24, (dp >> 16) << 12);
        }
    } else {
        cpu->wr16(s, o, cw); cpu->wr16(s, o + 2, sww); cpu->wr16(s, o + 4, tw);
        if (pm) {
            cpu->wr16(s, o + 6, uint16_t(fip)); cpu->wr16(s, o + 8, fcs);
            cpu->wr16(s, o + 10, uint16_t(fdp)); cpu->wr16(s, o + 12, fds);
        } else {
            uint32_t ip = fip + (uint32_t(fcs) << 4), dp = fdp + (uint32_t(fds) << 4);
            cpu->wr16(s, o + 6, uint16_t(ip)); cpu->wr16(s, o + 8, uint16_t(((ip >> 16) << 12) | (fop & 0x7FF)));
            cpu->wr16(s, o + 10, uint16_t(dp)); cpu->wr16(s, o + 12, uint16_t((dp >> 16) << 12));
        }
    }
    if (andInit) cw |= 0x3F;   // FNSTENV masks all exceptions
}

void I387::loadEnv() {
    int s = cpu->eaSeg; uint32_t o = cpu->eaOff;
    uint16_t tw;
    if (cpu->os32) { cw = cpu->rd16(s, o); sw = cpu->rd16(s, o + 4); tw = cpu->rd16(s, o + 8); }
    else { cw = cpu->rd16(s, o); sw = cpu->rd16(s, o + 2); tw = cpu->rd16(s, o + 4); }
    top = (sw >> 11) & 7;
    setTagWord(tw);
    if (sw & ~cw & 0x3F) sw |= ES | BUSY; else sw &= ~(ES | BUSY);
}

void I387::fxam() {
    F v = ST(0);
    sw &= ~(C0 | C1 | C2 | C3);
    if (std::signbit(v)) sw |= C1;
    if (empty(0)) { sw |= C3 | C0; return; }
    if (std::isnan(v)) sw |= C0;
    else if (std::isinf(v)) sw |= C2 | C0;
    else if (v == 0) sw |= C3;
    else if (std::fpclassify(double(v)) == FP_SUBNORMAL) sw |= C3 | C2;
    else sw |= C2;
}

void I387::exec(uint8_t op, uint8_t modrm) {
    int mod = modrm >> 6, reg = (modrm >> 3) & 7, rm = modrm & 7;
    // Control instructions don't report pending exceptions (the FN- forms).
    bool control = (op == 0xD9 && mod != 3 && reg >= 4) || (op == 0xDB && modrm >= 0xE0 && modrm <= 0xE4)
                || (op == 0xDD && mod != 3 && (reg == 4 || reg == 6 || reg == 7)) || (op == 0xDF && modrm == 0xE0);
    if (!control) {
        checkPending();
        fop = uint16_t(((op & 7) << 8) | modrm);
        fcs = cpu->seg[CpuX86::CS].sel; fip = cpu->startEip;
        if (mod != 3) { fds = cpu->seg[cpu->eaSeg].sel; fdp = cpu->eaOff; }
    }
    int s = cpu->eaSeg; uint32_t o = cpu->eaOff;

    switch (op) {
    case 0xD8: case 0xDC: case 0xDA: case 0xDE: {
        F b;
        bool regForm = mod == 3;
        if (!regForm) {
            int kind = op == 0xD8 ? 0 : op == 0xDC ? 2 : op == 0xDA ? 1 : 3;
            if (op == 0xDA && mod == 3) break;
            if (underflowCheck(0)) { if (cw & IE) { if (reg != 2 && reg != 3) ST(0) = indefinite(); else sw |= C0 | C2 | C3; if (reg == 3) pop(); } break; }
            b = rdMem(kind);
            if (reg == 2 || reg == 3) { compare(ST(0), b, false); if (reg == 3) pop(); break; }
            arith(reg, ST(0), ST(0), b);
            setTag(top);
            break;
        }
        if (op == 0xDA) {   // FUCOMPP
            if (modrm == 0xE9) {
                if (underflowCheck(0) || underflowCheck(1)) { sw |= C0 | C2 | C3; pop(); pop(); break; }
                compare(ST(0), ST(1), true); pop(); pop();
            }
            break;
        }
        if (op == 0xDE && reg == 3) {   // FCOMPP (DE D9)
            if (modrm != 0xD9) break;
            if (underflowCheck(0) || underflowCheck(1)) { sw |= C0 | C2 | C3; pop(); pop(); break; }
            compare(ST(0), ST(1), false); pop(); pop();
            break;
        }
        if (underflowCheck(0) || underflowCheck(rm)) {
            if (cw & IE) {
                if (reg == 2 || reg == 3) sw |= C0 | C2 | C3;
                else if (op == 0xD8) { ST(0) = indefinite(); setTag(top); }
                else { ST(rm) = indefinite(); setTag((top + rm) & 7); }
            }
            if (op == 0xDE || reg == 3) pop();
            break;
        }
        if (reg == 2 || reg == 3) { compare(ST(0), ST(rm), false); if (reg == 3) pop(); break; }
        if (op == 0xD8) { arith(reg, ST(0), ST(0), ST(rm)); setTag(top); }
        else {
            int r2 = reg >= 4 ? reg ^ 1 : reg;
            arith(r2, ST(rm), ST(rm), ST(0));
            setTag((top + rm) & 7);
            if (op == 0xDE) pop();
        }
        break;
    }
    case 0xD9:
        if (mod != 3) {
            switch (reg) {
            case 0: { F v = rdMem(0); push(v); break; }
            case 2: case 3: {
                if (underflowCheck(0)) { if (cw & IE) { cpu->wr32(s, o, 0xFFC00000u); if (reg == 3) pop(); } break; }
                float f = float(ST(0)); uint32_t v; memcpy(&v, &f, 4); cpu->wr32(s, o, v);
                if (reg == 3) pop();
                break;
            }
            case 4: loadEnv(); break;
            case 5: cw = cpu->rd16(s, o) | 0x40; if (sw & ~cw & 0x3F) sw |= ES | BUSY; else sw &= ~(ES | BUSY); break;
            case 6: storeEnv(true); break;
            case 7: cpu->wr16(s, o, cw); break;
            }
            break;
        }
        switch (modrm) {
        case 0xC0: case 0xC1: case 0xC2: case 0xC3: case 0xC4: case 0xC5: case 0xC6: case 0xC7: {
            if (underflowCheck(rm)) { if (cw & IE) push(indefinite()); break; }
            F v = ST(rm); push(v); break;
        }
        case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xCC: case 0xCD: case 0xCE: case 0xCF: {
            if (empty(0) || empty(rm)) { raise(IE | SFLT); if (!(cw & IE)) break; }
            int a = top, b = (top + rm) & 7;
            F t = st[a]; st[a] = st[b]; st[b] = t;
            uint8_t tt = tag[a]; tag[a] = tag[b]; tag[b] = tt;
            if (tag[a] == 3) { st[a] = indefinite(); tag[a] = 2; }
            if (tag[b] == 3) { st[b] = indefinite(); tag[b] = 2; }
            sw &= ~C1;
            break;
        }
        case 0xD0: break;  // FNOP
        case 0xE0: if (!underflowCheck(0)) { ST(0) = -ST(0); setTag(top); } break;
        case 0xE1: if (!underflowCheck(0)) { ST(0) = std::fabs(ST(0)); setTag(top); } break;
        case 0xE4: if (underflowCheck(0)) { sw |= C0 | C2 | C3; break; } compare(ST(0), 0, false); break;
        case 0xE5: fxam(); break;
        case 0xE8: push(1); break;
        case 0xE9: push(L2T); break;
        case 0xEA: push(L2E); break;
        case 0xEB: push(PI_); break;
        case 0xEC: push(LG2); break;
        case 0xED: push(LN2); break;
        case 0xEE: push(0); break;
        case 0xF0: if (!underflowCheck(0)) { ST(0) = std::exp2(ST(0)) - 1; setTag(top); } break;
        case 0xF1:   // FYL2X
            if (underflowCheck(0) || underflowCheck(1)) break;
            if (ST(0) < 0) { raise(IE); if (cw & IE) { ST(1) = indefinite(); setTag((top + 1) & 7); } pop(); break; }
            if (ST(0) == 0) { raise(ZE); }
            ST(1) = ST(1) * std::log2(ST(0)); setTag((top + 1) & 7); pop();
            break;
        case 0xF2:   // FPTAN
            if (underflowCheck(0)) break;
            ST(0) = std::tan(ST(0)); setTag(top); sw &= ~C2; push(1);
            break;
        case 0xF3:   // FPATAN
            if (underflowCheck(0) || underflowCheck(1)) break;
            ST(1) = std::atan2(ST(1), ST(0)); setTag((top + 1) & 7); pop();
            break;
        case 0xF4: { // FXTRACT
            if (underflowCheck(0)) break;
            F v = ST(0);
            if (v == 0) { raise(ZE); ST(0) = -INFINITY; setTag(top); push(v); break; }
            int e; F fr = std::frexp(v, &e);
            ST(0) = F(e - 1); setTag(top);
            push(fr * 2);
            break;
        }
        case 0xF5: case 0xF8: {  // FPREM1 / FPREM
            if (underflowCheck(0) || underflowCheck(1)) break;
            F a = ST(0), b = ST(1);
            if (b == 0 || std::isinf(a) || std::isnan(a) || std::isnan(b)) { raise(IE); if (cw & IE) { ST(0) = indefinite(); setTag(top); } break; }
            F r; long long q;
            if (modrm == 0xF5) { int qi; r = std::remquo(a, b, &qi); q = qi; }
            else { r = std::fmod(a, b); F qq = std::trunc((a - r) / b); q = (long long)std::fmod(std::fabs(qq), 8.0L); }
            q = q < 0 ? -q : q;
            ST(0) = r; setTag(top);
            sw &= ~(C0 | C1 | C2 | C3);
            if (q & 1) sw |= C1;
            if (q & 2) sw |= C3;
            if (q & 4) sw |= C0;
            break;
        }
        case 0xF6: top = (top - 1) & 7; sw &= ~C1; break;
        case 0xF7: top = (top + 1) & 7; sw &= ~C1; break;
        case 0xF9:   // FYL2XP1
            if (underflowCheck(0) || underflowCheck(1)) break;
            ST(1) = ST(1) * std::log1p(ST(0)) / LN2; setTag((top + 1) & 7); pop();
            break;
        case 0xFA:
            if (underflowCheck(0)) break;
            if (ST(0) < 0) { raise(IE); if (cw & IE) { ST(0) = indefinite(); setTag(top); } break; }
            ST(0) = std::sqrt(ST(0)); setTag(top);
            break;
        case 0xFB: { // FSINCOS
            if (underflowCheck(0)) break;
            F v = ST(0);
            ST(0) = std::sin(v); setTag(top); sw &= ~C2;
            push(std::cos(v));
            break;
        }
        case 0xFC: if (!underflowCheck(0)) { F r = roundToInt(ST(0)); if (r != ST(0)) raise(PE); ST(0) = r; setTag(top); } break;
        case 0xFD:   // FSCALE
            if (underflowCheck(0) || underflowCheck(1)) break;
            { F sc = std::trunc(ST(1)); if (sc > 32767) sc = 32767; if (sc < -32768) sc = -32768;
              ST(0) = std::ldexp(ST(0), int(sc)); setTag(top); }
            break;
        case 0xFE: if (!underflowCheck(0)) { ST(0) = std::sin(ST(0)); setTag(top); sw &= ~C2; } break;
        case 0xFF: if (!underflowCheck(0)) { ST(0) = std::cos(ST(0)); setTag(top); sw &= ~C2; } break;
        default: break;
        }
        break;
    case 0xDB:
        if (mod != 3) {
            switch (reg) {
            case 0: push(F(int32_t(cpu->rd32(s, o)))); break;
            case 2: case 3:
                if (underflowCheck(0)) { if (cw & IE) { cpu->wr32(s, o, 0x80000000u); if (reg == 3) pop(); } break; }
                storeInt(4, ST(0)); if (reg == 3) pop(); break;
            case 5: { F v = load80(uint32_t(s), o); push(v); break; }
            case 7:
                if (underflowCheck(0)) { if (cw & IE) { store80(uint32_t(s), o, indefinite()); pop(); } break; }
                store80(uint32_t(s), o, ST(0)); pop(); break;
            default: break;
            }
            break;
        }
        switch (modrm) {
        case 0xE2: sw &= ~(0x80FF); errorSignalled = false; break;   // FNCLEX
        case 0xE3: reset(); break;                                   // FNINIT
        default: break;                                              // FENI/FDISI/FSETPM
        }
        break;
    case 0xDD:
        if (mod != 3) {
            switch (reg) {
            case 0: push(rdMem(2)); break;
            case 2: case 3: {
                if (underflowCheck(0)) { if (cw & IE) { cpu->wr32(s, o, 0); cpu->wr32(s, o + 4, 0xFFF80000u); if (reg == 3) pop(); } break; }
                double d = double(ST(0)); uint64_t v; memcpy(&v, &d, 8);
                cpu->wr32(s, o, uint32_t(v)); cpu->wr32(s, o + 4, uint32_t(v >> 32));
                if (reg == 3) pop();
                break;
            }
            case 4: {   // FRSTOR
                loadEnv();
                int base = envSize();
                for (int i = 0; i < 8; i++) {
                    int p = (top + i) & 7;
                    uint8_t t = tag[p];
                    cpu->eaOff = o + base + i * 10;
                    st[p] = load80(uint32_t(s), cpu->eaOff);
                    if (t != 3) setTag(p);
                }
                cpu->eaOff = o;
                break;
            }
            case 6: {   // FNSAVE
                storeEnv(false);
                int base = envSize();
                for (int i = 0; i < 8; i++) store80(uint32_t(s), o + base + i * 10, ST(i));
                reset();
                break;
            }
            case 7: cpu->wr16(s, o, statusWord()); break;
            default: break;
            }
            break;
        }
        switch (reg) {
        case 0: tag[(top + rm) & 7] = 3; break;   // FFREE
        case 2: case 3:
            if (underflowCheck(0)) { if (reg == 3) pop(); break; }
            ST(rm) = ST(0); setTag((top + rm) & 7);
            if (reg == 3) pop();
            break;
        case 4: case 5:
            if (underflowCheck(0) || underflowCheck(rm)) { sw |= C0 | C2 | C3; if (reg == 5) pop(); break; }
            compare(ST(0), ST(rm), true); if (reg == 5) pop();
            break;
        default: break;
        }
        break;
    case 0xDF:
        if (mod != 3) {
            switch (reg) {
            case 0: push(F(int16_t(cpu->rd16(s, o)))); break;
            case 2: case 3:
                if (underflowCheck(0)) { if (cw & IE) { cpu->wr16(s, o, 0x8000); if (reg == 3) pop(); } break; }
                storeInt(2, ST(0)); if (reg == 3) pop(); break;
            case 4: {   // FBLD
                F v = 0;
                for (int i = 8; i >= 0; i--) { uint8_t b = cpu->rd8(s, o + i); v = v * 100 + (b >> 4) * 10 + (b & 15); }
                if (cpu->rd8(s, o + 9) & 0x80) v = -v;
                push(v);
                break;
            }
            case 5: { uint64_t q = cpu->rd32(s, o) | (uint64_t(cpu->rd32(s, o + 4)) << 32); push(F(int64_t(q))); break; }
            case 6: {   // FBSTP
                if (underflowCheck(0)) break;
                F v = roundToInt(ST(0));
                bool neg = v < 0; if (neg) v = -v;
                uint64_t n = (v >= 1e18L) ? 0 : uint64_t(v);
                for (int i = 0; i < 9; i++) { uint8_t lo = n % 10; n /= 10; uint8_t hi = n % 10; n /= 10; cpu->wr8(s, o + i, uint8_t(hi << 4 | lo)); }
                cpu->wr8(s, o + 9, neg ? 0x80 : 0);
                pop();
                break;
            }
            case 7:
                if (underflowCheck(0)) { if (cw & IE) { cpu->wr32(s, o, 0); cpu->wr32(s, o + 4, 0x80000000u); pop(); } break; }
                storeInt(8, ST(0)); pop(); break;
            default: break;
            }
            break;
        }
        if (modrm == 0xE0) cpu->r[CpuX86::EAX] = (cpu->r[CpuX86::EAX] & 0xFFFF0000u) | statusWord();
        else if (reg == 0) { tag[(top + rm) & 7] = 3; pop(); }   // FFREEP
        break;
    }
}
