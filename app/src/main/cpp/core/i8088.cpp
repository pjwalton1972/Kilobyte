// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "i8088.h"
#include <initializer_list>

namespace {
bool parity(uint8_t v) {
    v ^= v >> 4; v ^= v >> 2; v ^= v >> 1;
    return !(v & 1);
}
}

void I8088::reset() {
    for (auto& x : r) x = 0;
    for (auto& s : sr) s = 0;
    sr[CS] = 0xFFFF;
    ip = 0;
    flags = 0xF002;
    halted = false;
    nmiPending = false;
    inhibitIrq = false;
}

// ------------------------------------------------------------------ flags

void I8088::szp8(uint8_t v) {
    setF(SF, v & 0x80); setF(ZF, v == 0); setF(PF, parity(v));
}

void I8088::szp16(uint16_t v) {
    setF(SF, v & 0x8000); setF(ZF, v == 0); setF(PF, parity(uint8_t(v)));
}

uint8_t I8088::alu8(int op, uint8_t a, uint8_t b) {
    unsigned res = 0;
    switch (op) {
        case 0: case 2: {                                   // ADD, ADC
            unsigned c = (op == 2 && getF(CF)) ? 1 : 0;
            res = unsigned(a) + b + c;
            setF(CF, res > 0xFF);
            setF(AF, ((a ^ b ^ res) & 0x10) != 0);
            setF(OF, ((res ^ a) & (res ^ b) & 0x80) != 0);
            break;
        }
        case 3: case 5: case 7: {                           // SBB, SUB, CMP
            unsigned c = (op == 3 && getF(CF)) ? 1 : 0;
            res = unsigned(a) - b - c;
            setF(CF, (res & 0x100) != 0);
            setF(AF, ((a ^ b ^ res) & 0x10) != 0);
            setF(OF, ((a ^ b) & (a ^ res) & 0x80) != 0);
            break;
        }
        case 1: res = a | b; setF(CF, false); setF(OF, false); setF(AF, false); break;
        case 4: res = a & b; setF(CF, false); setF(OF, false); setF(AF, false); break;
        case 6: res = a ^ b; setF(CF, false); setF(OF, false); setF(AF, false); break;
    }
    szp8(uint8_t(res));
    return uint8_t(res);
}

uint16_t I8088::alu16(int op, uint16_t a, uint16_t b) {
    uint32_t res = 0;
    switch (op) {
        case 0: case 2: {
            uint32_t c = (op == 2 && getF(CF)) ? 1 : 0;
            res = uint32_t(a) + b + c;
            setF(CF, res > 0xFFFF);
            setF(AF, ((a ^ b ^ res) & 0x10) != 0);
            setF(OF, ((res ^ a) & (res ^ b) & 0x8000) != 0);
            break;
        }
        case 3: case 5: case 7: {
            uint32_t c = (op == 3 && getF(CF)) ? 1 : 0;
            res = uint32_t(a) - b - c;
            setF(CF, (res & 0x10000) != 0);
            setF(AF, ((a ^ b ^ res) & 0x10) != 0);
            setF(OF, ((a ^ b) & (a ^ res) & 0x8000) != 0);
            break;
        }
        case 1: res = a | b; setF(CF, false); setF(OF, false); setF(AF, false); break;
        case 4: res = a & b; setF(CF, false); setF(OF, false); setF(AF, false); break;
        case 6: res = a ^ b; setF(CF, false); setF(OF, false); setF(AF, false); break;
    }
    szp16(uint16_t(res));
    return uint16_t(res);
}

uint8_t I8088::inc8(uint8_t v) {
    uint8_t res = uint8_t(v + 1);
    setF(OF, v == 0x7F); setF(AF, (v & 0x0F) == 0x0F); szp8(res);
    return res;
}
uint8_t I8088::dec8(uint8_t v) {
    uint8_t res = uint8_t(v - 1);
    setF(OF, v == 0x80); setF(AF, (v & 0x0F) == 0x00); szp8(res);
    return res;
}
uint16_t I8088::inc16(uint16_t v) {
    uint16_t res = uint16_t(v + 1);
    setF(OF, v == 0x7FFF); setF(AF, (v & 0x0F) == 0x0F); szp16(res);
    return res;
}
uint16_t I8088::dec16(uint16_t v) {
    uint16_t res = uint16_t(v - 1);
    setF(OF, v == 0x8000); setF(AF, (v & 0x0F) == 0x00); szp16(res);
    return res;
}

// ROL ROR RCL RCR SHL SHR SETMO SAR, one bit at a time like the real chip.
uint8_t I8088::shift8(int op, uint8_t v, int count) {
    if (count == 0) return v;
    cyc += 4 * count;
    for (int i = 0; i < count; i++) {
        uint8_t before = v;
        switch (op) {
            case 0: { bool c = v & 0x80; v = uint8_t((v << 1) | c); setF(CF, c); setF(OF, ((v >> 7) & 1) != (c ? 1 : 0)); break; }
            case 1: { bool c = v & 1; v = uint8_t((v >> 1) | (c ? 0x80 : 0)); setF(CF, c); setF(OF, ((v ^ (v << 1)) & 0x80) != 0); break; }
            case 2: { bool c = v & 0x80; v = uint8_t((v << 1) | (getF(CF) ? 1 : 0)); setF(CF, c); setF(OF, ((v >> 7) & 1) != (c ? 1 : 0)); break; }
            case 3: { bool c = v & 1; v = uint8_t((v >> 1) | (getF(CF) ? 0x80 : 0)); setF(CF, c); setF(OF, ((v ^ (v << 1)) & 0x80) != 0); break; }
            case 4: { bool c = v & 0x80; v = uint8_t(v << 1); setF(CF, c); setF(OF, ((v >> 7) & 1) != (c ? 1 : 0)); setF(AF, (v & 0x10) != 0); szp8(v); break; }
            case 5: { bool c = v & 1; v = uint8_t(v >> 1); setF(CF, c); setF(OF, (before & 0x80) != 0); setF(AF, false); szp8(v); break; }
            case 6: { v = 0xFF; setF(CF, false); setF(OF, false); setF(AF, false); szp8(v); break; }
            case 7: { bool c = v & 1; v = uint8_t((v >> 1) | (v & 0x80)); setF(CF, c); setF(OF, false); setF(AF, false); szp8(v); break; }
        }
    }
    return v;
}

uint16_t I8088::shift16(int op, uint16_t v, int count) {
    if (count == 0) return v;
    cyc += 4 * count;
    for (int i = 0; i < count; i++) {
        uint16_t before = v;
        switch (op) {
            case 0: { bool c = v & 0x8000; v = uint16_t((v << 1) | c); setF(CF, c); setF(OF, ((v >> 15) & 1) != (c ? 1 : 0)); break; }
            case 1: { bool c = v & 1; v = uint16_t((v >> 1) | (c ? 0x8000 : 0)); setF(CF, c); setF(OF, ((v ^ (v << 1)) & 0x8000) != 0); break; }
            case 2: { bool c = v & 0x8000; v = uint16_t((v << 1) | (getF(CF) ? 1 : 0)); setF(CF, c); setF(OF, ((v >> 15) & 1) != (c ? 1 : 0)); break; }
            case 3: { bool c = v & 1; v = uint16_t((v >> 1) | (getF(CF) ? 0x8000 : 0)); setF(CF, c); setF(OF, ((v ^ (v << 1)) & 0x8000) != 0); break; }
            case 4: { bool c = v & 0x8000; v = uint16_t(v << 1); setF(CF, c); setF(OF, ((v >> 15) & 1) != (c ? 1 : 0)); setF(AF, (v & 0x10) != 0); szp16(v); break; }
            case 5: { bool c = v & 1; v = uint16_t(v >> 1); setF(CF, c); setF(OF, (before & 0x8000) != 0); setF(AF, false); szp16(v); break; }
            case 6: { v = 0xFFFF; setF(CF, false); setF(OF, false); setF(AF, false); szp16(v); break; }
            case 7: { bool c = v & 1; v = uint16_t((v >> 1) | (v & 0x8000)); setF(CF, c); setF(OF, false); setF(AF, false); szp16(v); break; }
        }
    }
    return v;
}

bool I8088::cond(int c) const {
    bool res;
    switch (c >> 1) {
        case 0: res = getF(OF); break;
        case 1: res = getF(CF); break;
        case 2: res = getF(ZF); break;
        case 3: res = getF(CF) || getF(ZF); break;
        case 4: res = getF(SF); break;
        case 5: res = getF(PF); break;
        case 6: res = getF(SF) != getF(OF); break;
        default: res = getF(ZF) || (getF(SF) != getF(OF)); break;
    }
    return (c & 1) ? !res : res;
}

// ------------------------------------------------------------------ addressing

void I8088::modrm() {
    uint8_t b = fetch();
    mod = b >> 6; reg = (b >> 3) & 7; rm = b & 7;
    if (mod == 3) return;
    int def = DS;
    uint16_t off = 0;
    int ea;
    switch (rm) {
        case 0: off = uint16_t(r[BX] + r[SI]); ea = 7; break;
        case 1: off = uint16_t(r[BX] + r[DI]); ea = 8; break;
        case 2: off = uint16_t(r[BP] + r[SI]); def = SS; ea = 8; break;
        case 3: off = uint16_t(r[BP] + r[DI]); def = SS; ea = 7; break;
        case 4: off = r[SI]; ea = 5; break;
        case 5: off = r[DI]; ea = 5; break;
        case 6:
            if (mod == 0) { off = fetch16(); ea = 6; }
            else { off = r[BP]; def = SS; ea = 5; }
            break;
        default: off = r[BX]; ea = 5; break;
    }
    if (mod == 1) { off = uint16_t(off + int8_t(fetch())); ea += 4; }
    else if (mod == 2) { off = uint16_t(off + fetch16()); ea += 4; }
    if (segOverride >= 0) ea += 2;
    eaSeg = seg(def);
    eaOff = off;
    cyc += ea;
}

// ------------------------------------------------------------------ interrupts

void I8088::doInterrupt(uint8_t vector) {
    push(flags);
    setF(IF, false); setF(TF, false);
    push(sr[CS]);
    push(ip);
    ip = uint16_t(bus->read(vector * 4) | (bus->read(vector * 4 + 1) << 8));
    sr[CS] = uint16_t(bus->read(vector * 4 + 2) | (bus->read(vector * 4 + 3) << 8));
    cyc += 39;
}

void I8088::interrupt(uint8_t vector) { doInterrupt(vector); }

void I8088::divideError() {
    doInterrupt(0);
}

// ------------------------------------------------------------------ main loop

int I8088::step() {
    cyc = 0;
    if (nmiPending) {
        nmiPending = false;
        halted = false;
        doInterrupt(2);
        return cyc;
    }
    if (!inhibitIrq && getF(IF) && bus->intr()) {
        halted = false;
        uint8_t v = bus->inta();
        doInterrupt(v);
        cyc += 10;
        return cyc;
    }
    inhibitIrq = false;
    if (halted) return 4;

    bool trap = getF(TF);
    startIp = ip;
    segOverride = -1;
    rep = 0;
    locked = false;
    uint8_t op;
    for (;;) {
        op = fetch();
        if (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E) { segOverride = (op >> 3) & 3; cyc += 2; continue; }
        if (op == 0xF2 || op == 0xF3) { rep = op == 0xF2 ? 1 : 2; cyc += 2; continue; }
        if (op == 0xF0 || op == 0xF1) { locked = op == 0xF0; cyc += 2; continue; }
        break;
    }
    int c = execute(op);
    locked = false;
    cyc += c;
    if (trap && getF(TF) && !inhibitIrq) doInterrupt(1);
    return cyc;
}

bool I8088::stringOp(uint8_t op) {
    // Returns true if the instruction should repeat (REP still running).
    if (rep && r[CX] == 0) return false;
    int d = getF(DF) ? -1 : 1;
    int src = seg(DS);
    bool word = op & 1;
    int sz = word ? 2 : 1;
    switch (op) {
        case 0xA4: case 0xA5:                                   // MOVS
            if (word) wr16(ES, r[DI], rd16(src, r[SI])); else wr8(ES, r[DI], rd8(src, r[SI]));
            r[SI] += d * sz; r[DI] += d * sz;
            cyc += word ? 26 : 18;
            break;
        case 0xA6: case 0xA7:                                   // CMPS
            if (word) alu16(7, rd16(src, r[SI]), rd16(ES, r[DI])); else alu8(7, rd8(src, r[SI]), rd8(ES, r[DI]));
            r[SI] += d * sz; r[DI] += d * sz;
            cyc += word ? 30 : 22;
            break;
        case 0xAA: case 0xAB:                                   // STOS
            if (word) wr16(ES, r[DI], r[AX]); else wr8(ES, r[DI], uint8_t(r[AX]));
            r[DI] += d * sz;
            cyc += word ? 15 : 11;
            break;
        case 0xAC: case 0xAD:                                   // LODS
            if (word) r[AX] = rd16(src, r[SI]); else setR8(0, rd8(src, r[SI]));
            r[SI] += d * sz;
            cyc += word ? 16 : 12;
            break;
        case 0x6C: case 0x6D:                                   // INS (80186)
            if (word) { uint16_t v = inWord(r[DX]); wr16(ES, r[DI], v); }
            else wr8(ES, r[DI], bus->in(r[DX]));
            r[DI] += d * sz;
            cyc += 8;
            break;
        case 0x6E: case 0x6F: {                                 // OUTS (80186)
            if (word) { uint16_t v = rd16(src, r[SI]); outWord(r[DX], v); }
            else bus->out(r[DX], rd8(src, r[SI]));
            r[SI] += d * sz;
            cyc += 8;
            break;
        }
        case 0xAE: case 0xAF:                                   // SCAS
            if (word) alu16(7, r[AX], rd16(ES, r[DI])); else alu8(7, uint8_t(r[AX]), rd8(ES, r[DI]));
            r[DI] += d * sz;
            cyc += word ? 19 : 15;
            break;
    }
    if (!rep) return false;
    r[CX]--;
    if (r[CX] == 0) return false;
    if (op == 0xA6 || op == 0xA7 || op == 0xAE || op == 0xAF) {
        if (rep == 2 && !getF(ZF)) return false;
        if (rep == 1 && getF(ZF)) return false;
    }
    return true;
}

void I8088::group3_8() {
    uint8_t v = getRM8();
    switch (reg) {
        case 0: case 1: alu8(4, v, fetch()); cyc += mod == 3 ? 5 : 11; break;     // TEST
        case 2: setRM8(uint8_t(~v)); cyc += mod == 3 ? 3 : 16; break;              // NOT
        case 3: setRM8(alu8(5, 0, v)); cyc += mod == 3 ? 3 : 16; break;            // NEG
        case 4: {                                                                  // MUL
            uint16_t res = uint16_t(uint8_t(r[AX]) * v);
            r[AX] = res;
            bool hi = (res & 0xFF00) != 0;
            setF(CF, hi); setF(OF, hi); szp8(uint8_t(res >> 8));
            cyc += 70;
            break;
        }
        case 5: {                                                                  // IMUL
            int16_t res = int16_t(int8_t(r[AX]) * int8_t(v));
            r[AX] = uint16_t(res);
            bool ext = res != int8_t(res);
            setF(CF, ext); setF(OF, ext); szp8(uint8_t(res >> 8));
            cyc += 80;
            break;
        }
        case 6: {                                                                  // DIV
            cyc += 80;
            if (v == 0) { divideError(); return; }
            unsigned q = r[AX] / v, m = r[AX] % v;
            if (q > 0xFF) { divideError(); return; }
            r[AX] = uint16_t((m << 8) | q);
            break;
        }
        case 7: {                                                                  // IDIV
            cyc += 100;
            if (v == 0) { divideError(); return; }
            int a = int16_t(r[AX]), b = int8_t(v);
            int q = a / b, m = a % b;
            if (q > 127 || q < -127) { divideError(); return; }
            if (rep) q = -q;                       // microcode quirk: a REP prefix negates the quotient
            r[AX] = uint16_t(((m & 0xFF) << 8) | (q & 0xFF));
            break;
        }
    }
}

void I8088::group3_16() {
    uint16_t v = getRM16();
    switch (reg) {
        case 0: case 1: alu16(4, v, fetch16()); cyc += mod == 3 ? 5 : 11; break;
        case 2: setRM16(uint16_t(~v)); cyc += mod == 3 ? 3 : 16; break;
        case 3: setRM16(alu16(5, 0, v)); cyc += mod == 3 ? 3 : 16; break;
        case 4: {
            uint32_t res = uint32_t(r[AX]) * v;
            r[AX] = uint16_t(res); r[DX] = uint16_t(res >> 16);
            bool hi = r[DX] != 0;
            setF(CF, hi); setF(OF, hi); szp16(r[DX]);
            cyc += 118;
            break;
        }
        case 5: {
            int32_t res = int32_t(int16_t(r[AX])) * int16_t(v);
            r[AX] = uint16_t(res); r[DX] = uint16_t(uint32_t(res) >> 16);
            bool ext = res != int16_t(res);
            setF(CF, ext); setF(OF, ext); szp16(r[DX]);
            cyc += 128;
            break;
        }
        case 6: {
            cyc += 144;
            if (v == 0) { divideError(); return; }
            uint32_t a = (uint32_t(r[DX]) << 16) | r[AX];
            uint32_t q = a / v, m = a % v;
            if (q > 0xFFFF) { divideError(); return; }
            r[AX] = uint16_t(q); r[DX] = uint16_t(m);
            break;
        }
        case 7: {
            cyc += 165;
            if (v == 0) { divideError(); return; }
            int32_t a = int32_t((uint32_t(r[DX]) << 16) | r[AX]);
            int32_t b = int16_t(v);
            int64_t q = int64_t(a) / b, m = int64_t(a) % b;
            if (q > 32767 || q < -32767) { divideError(); return; }
            if (rep) q = -q;
            r[AX] = uint16_t(q); r[DX] = uint16_t(m);
            break;
        }
    }
}

// The 80186's additions (only when i186 is set); -1 for an opcode it shares with the 8086.
int I8088::execute186(uint8_t op) {
    auto invalid = [&]() { ip = startIp; doInterrupt(6); return 2; };
    switch (op) {
        case 0x0F: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67: case 0xD6: return invalid();
        case 0x60: {                                                   // PUSHA
            uint16_t sp = r[SP];
            for (int i : {AX, CX, DX, BX}) push(r[i]);
            push(sp);
            for (int i : {BP, SI, DI}) push(r[i]);
            return 36;
        }
        case 0x61: {                                                   // POPA
            for (int i : {DI, SI, BP}) r[i] = pop();
            pop();
            for (int i : {BX, DX, CX, AX}) r[i] = pop();
            return 51;
        }
        case 0x62: {                                                   // BOUND
            modrm();
            if (mod == 3) return invalid();
            int16_t lo = int16_t(rd16(eaSeg, eaOff)), hi = int16_t(rd16(eaSeg, uint16_t(eaOff + 2)));
            int16_t v = int16_t(r[reg]);
            if (v < lo || v > hi) { ip = startIp; doInterrupt(5); }
            return 35;
        }
        case 0x68: push(fetch16()); return 10;
        case 0x6A: push(uint16_t(int8_t(fetch()))); return 10;
        case 0x69: case 0x6B: {                                        // IMUL r16, r/m16, imm
            modrm();
            int32_t a = int16_t(getRM16());
            int32_t b = op == 0x69 ? int16_t(fetch16()) : int8_t(fetch());
            int32_t p = a * b;
            r[reg] = uint16_t(p);
            bool over = p != int16_t(p);
            setF(CF, over); setF(OF, over);
            return 25;
        }
        case 0x6C: case 0x6D: case 0x6E: case 0x6F:                   // INS, OUTS
            if (stringOp(op)) ip = startIp;
            return 8;
        case 0xC0: { modrm(); uint8_t v = getRM8(); setRM8(shift8(reg, v, fetch() & 31)); return 5; }
        case 0xC1: { modrm(); uint16_t v = getRM16(); setRM16(shift16(reg, v, fetch() & 31)); return 5; }
        case 0xD2: modrm(); setRM8(shift8(reg, getRM8(), r[CX] & 31)); return 5;
        case 0xD3: modrm(); setRM16(shift16(reg, getRM16(), r[CX] & 31)); return 5;
        case 0xC8: {                                                   // ENTER size, level
            uint16_t size = fetch16();
            int level = fetch() & 31;
            push(r[BP]);
            uint16_t frame = r[SP];
            for (int i = 1; i < level; i++) { r[BP] = uint16_t(r[BP] - 2); push(rd16(SS, r[BP])); }
            if (level) push(frame);
            r[BP] = frame;
            r[SP] = uint16_t(r[SP] - size);
            return 15 + 16 * level;
        }
        case 0xC9: r[SP] = r[BP]; r[BP] = pop(); return 8;           // LEAVE
        default: return -1;
    }
}

int I8088::execute(uint8_t op) {
    if (i186) { int c = execute186(op); if (c >= 0) return c; }
    switch (op) {
        // ---- ALU r/m and immediate forms: 00-3F (except segment/BCD opcodes)
        case 0x00: case 0x08: case 0x10: case 0x18: case 0x20: case 0x28: case 0x30: case 0x38: {
            modrm(); int o = op >> 3;
            uint8_t res = alu8(o, getRM8(), r8(reg));
            if (o != 7) setRM8(res);
            return mod == 3 ? 3 : (o == 7 ? 9 : 16);
        }
        case 0x01: case 0x09: case 0x11: case 0x19: case 0x21: case 0x29: case 0x31: case 0x39: {
            modrm(); int o = op >> 3;
            uint16_t res = alu16(o, getRM16(), r[reg]);
            if (o != 7) setRM16(res);
            return mod == 3 ? 3 : (o == 7 ? 9 : 16);
        }
        case 0x02: case 0x0A: case 0x12: case 0x1A: case 0x22: case 0x2A: case 0x32: case 0x3A: {
            modrm(); int o = op >> 3;
            uint8_t res = alu8(o, r8(reg), getRM8());
            if (o != 7) setR8(reg, res);
            return mod == 3 ? 3 : 9;
        }
        case 0x03: case 0x0B: case 0x13: case 0x1B: case 0x23: case 0x2B: case 0x33: case 0x3B: {
            modrm(); int o = op >> 3;
            uint16_t res = alu16(o, r[reg], getRM16());
            if (o != 7) r[reg] = res;
            return mod == 3 ? 3 : 9;
        }
        case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C: {
            int o = op >> 3;
            uint8_t res = alu8(o, uint8_t(r[AX]), fetch());
            if (o != 7) setR8(0, res);
            return 4;
        }
        case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D: {
            int o = op >> 3;
            uint16_t res = alu16(o, r[AX], fetch16());
            if (o != 7) r[AX] = res;
            return 4;
        }
        case 0x06: case 0x0E: case 0x16: case 0x1E: push(sr[(op >> 3) & 3]); return 10;
        case 0x07: case 0x0F: case 0x17: case 0x1F:
            sr[(op >> 3) & 3] = pop();
            if (op == 0x17) inhibitIrq = true;
            return 8;
        case 0x27: {                                                   // DAA
            uint8_t al = uint8_t(r[AX]), old = al;
            bool oldCf = getF(CF), oldAf = getF(AF);
            if ((al & 0x0F) > 9 || getF(AF)) { al = uint8_t(al + 6); setF(AF, true); } else setF(AF, false);
            if (old > (oldAf ? 0x9F : 0x99) || oldCf) { al = uint8_t(al + 0x60); setF(CF, true); } else setF(CF, false);
            setR8(0, al); szp8(al);
            return 4;
        }
        case 0x2F: {                                                   // DAS
            uint8_t al = uint8_t(r[AX]), old = al;
            bool oldCf = getF(CF), oldAf = getF(AF);
            if ((al & 0x0F) > 9 || getF(AF)) { al = uint8_t(al - 6); setF(AF, true); } else setF(AF, false);
            if (old > (oldAf ? 0x9F : 0x99) || oldCf) { al = uint8_t(al - 0x60); setF(CF, true); } else setF(CF, false);
            setR8(0, al); szp8(al);
            return 4;
        }
        case 0x37: {                                                   // AAA
            if ((r[AX] & 0x0F) > 9 || getF(AF)) {
                setR8(0, uint8_t(r[AX] + 6));
                setR8(4, uint8_t((r[AX] >> 8) + 1));
                setF(AF, true); setF(CF, true);
            } else { setF(AF, false); setF(CF, false); }
            setR8(0, uint8_t(r[AX] & 0x0F));
            return 8;
        }
        case 0x3F: {                                                   // AAS
            if ((r[AX] & 0x0F) > 9 || getF(AF)) {
                setR8(0, uint8_t(r[AX] - 6));
                setR8(4, uint8_t((r[AX] >> 8) - 1));
                setF(AF, true); setF(CF, true);
            } else { setF(AF, false); setF(CF, false); }
            setR8(0, uint8_t(r[AX] & 0x0F));
            return 8;
        }
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
            r[op & 7] = inc16(r[op & 7]); return 3;
        case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
            r[op & 7] = dec16(r[op & 7]); return 3;
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
            if ((op & 7) == SP) { r[SP] -= 2; wr16(SS, r[SP], r[SP]); cyc += 4; }
            else push(r[op & 7]);
            return 11;
        case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
            r[op & 7] = pop(); return 8;
        // 0x60-0x6F behave as the conditional jumps on the 8086/8088.
        case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67:
        case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E: case 0x6F:
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
        case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
            int8_t d = int8_t(fetch());
            if (cond(op & 15)) { ip = uint16_t(ip + d); return 16; }
            return 4;
        }
        case 0x80: case 0x82: {
            modrm(); uint8_t v = getRM8(); uint8_t b = fetch();
            uint8_t res = alu8(reg, v, b);
            if (reg != 7) setRM8(res);
            return mod == 3 ? 4 : 17;
        }
        case 0x81: {
            modrm(); uint16_t v = getRM16(); uint16_t b = fetch16();
            uint16_t res = alu16(reg, v, b);
            if (reg != 7) setRM16(res);
            return mod == 3 ? 4 : 17;
        }
        case 0x83: {
            modrm(); uint16_t v = getRM16(); uint16_t b = uint16_t(int8_t(fetch()));
            uint16_t res = alu16(reg, v, b);
            if (reg != 7) setRM16(res);
            return mod == 3 ? 4 : 17;
        }
        case 0x84: modrm(); alu8(4, getRM8(), r8(reg)); return mod == 3 ? 3 : 9;
        case 0x85: modrm(); alu16(4, getRM16(), r[reg]); return mod == 3 ? 3 : 9;
        case 0x86: { modrm(); uint8_t v = getRM8(); setRM8(r8(reg)); setR8(reg, v); return mod == 3 ? 4 : 17; }
        case 0x87: { modrm(); uint16_t v = getRM16(); setRM16(r[reg]); r[reg] = v; return mod == 3 ? 4 : 17; }
        case 0x88: modrm(); setRM8(r8(reg)); return mod == 3 ? 2 : 9;
        case 0x89: modrm(); setRM16(r[reg]); return mod == 3 ? 2 : 9;
        case 0x8A: modrm(); setR8(reg, getRM8()); return mod == 3 ? 2 : 8;
        case 0x8B: modrm(); r[reg] = getRM16(); return mod == 3 ? 2 : 8;
        case 0x8C: modrm(); setRM16(sr[reg & 3]); return mod == 3 ? 2 : 9;
        case 0x8D: modrm(); if (mod != 3) r[reg] = eaOff; return 2;
        case 0x8E:
            modrm(); sr[reg & 3] = getRM16();
            if ((reg & 3) == SS) inhibitIrq = true;
            return mod == 3 ? 2 : 8;
        case 0x8F: { modrm(); uint16_t v = pop(); setRM16(v); return mod == 3 ? 8 : 17; }
        case 0x90: return 3;
        case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
            uint16_t t = r[AX]; r[AX] = r[op & 7]; r[op & 7] = t; return 3;
        }
        case 0x98: r[AX] = uint16_t(int8_t(r[AX])); return 2;
        case 0x99: r[DX] = (r[AX] & 0x8000) ? 0xFFFF : 0; return 5;
        case 0x9A: {
            uint16_t o = fetch16(), s = fetch16();
            push(sr[CS]); push(ip);
            sr[CS] = s; ip = o;
            return 28;
        }
        case 0x9B: if (!testAsserted) { ip = startIp; return 3; } return 4;   // WAIT (for the TEST pin)
        case 0x9C: push(uint16_t(flags | 0xF002)); return 10;
        case 0x9D: flags = uint16_t((pop() & 0x0FD5) | 0xF002); return 8;
        case 0x9E: flags = uint16_t((flags & 0xFF00) | ((r[AX] >> 8) & 0xD5) | 0x02); return 4;
        case 0x9F: setR8(4, uint8_t(flags)); return 4;
        case 0xA0: { uint16_t o = fetch16(); setR8(0, rd8(seg(DS), o)); return 10; }
        case 0xA1: { uint16_t o = fetch16(); r[AX] = rd16(seg(DS), o); return 14; }
        case 0xA2: { uint16_t o = fetch16(); wr8(seg(DS), o, uint8_t(r[AX])); return 10; }
        case 0xA3: { uint16_t o = fetch16(); wr16(seg(DS), o, r[AX]); return 14; }
        case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
            if (stringOp(op)) ip = startIp;
            return rep ? 2 : 0;
        case 0xA8: alu8(4, uint8_t(r[AX]), fetch()); return 4;
        case 0xA9: alu16(4, r[AX], fetch16()); return 4;
        case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
            setR8(op & 7, fetch()); return 4;
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
            r[op & 7] = fetch16(); return 4;
        case 0xC0: case 0xC2: { uint16_t n = fetch16(); ip = pop(); r[SP] += n; return 20; }
        case 0xC1: case 0xC3: ip = pop(); return 16;
        case 0xC4: case 0xC5: {
            modrm();
            uint16_t o = rd16(eaSeg, eaOff), s = rd16(eaSeg, uint16_t(eaOff + 2));
            r[reg] = o; sr[op == 0xC4 ? ES : DS] = s;
            return 24;
        }
        case 0xC6: modrm(); setRM8(fetch()); return mod == 3 ? 4 : 10;
        case 0xC7: modrm(); setRM16(fetch16()); return mod == 3 ? 4 : 10;
        case 0xC8: case 0xCA: { uint16_t n = fetch16(); ip = pop(); sr[CS] = pop(); r[SP] += n; return 25; }
        case 0xC9: case 0xCB: ip = pop(); sr[CS] = pop(); return 26;
        case 0xCC: doInterrupt(3); return 13;
        case 0xCD: { uint8_t v = fetch(); doInterrupt(v); return 12; }
        case 0xCE: if (getF(OF)) { doInterrupt(4); return 14; } return 4;
        case 0xCF:
            ip = pop(); sr[CS] = pop();
            flags = uint16_t((pop() & 0x0FD5) | 0xF002);
            inhibitIrq = true;   // the 8086 runs one instruction after IRET before a trap
            return 20;
        case 0xD0: modrm(); setRM8(shift8(reg, getRM8(), 1)); return mod == 3 ? 2 : 15;
        case 0xD1: modrm(); setRM16(shift16(reg, getRM16(), 1)); return mod == 3 ? 2 : 15;
        case 0xD2: modrm(); setRM8(shift8(reg, getRM8(), r[CX] & 0xFF)); return mod == 3 ? 8 : 20;
        case 0xD3: modrm(); setRM16(shift16(reg, getRM16(), r[CX] & 0xFF)); return mod == 3 ? 8 : 20;
        case 0xD4: {                                                   // AAM
            uint8_t b = fetch();
            if (b == 0) { szp8(0); divideError(); return 83; }
            uint8_t al = uint8_t(r[AX]);
            setR8(4, uint8_t(al / b)); setR8(0, uint8_t(al % b));
            szp8(uint8_t(r[AX]));
            return 83;
        }
        case 0xD5: {                                                   // AAD
            uint8_t b = fetch();
            uint8_t al = alu8(0, uint8_t(r[AX]), uint8_t((r[AX] >> 8) * b));
            r[AX] = al;
            return 60;
        }
        case 0xD6: setR8(0, getF(CF) ? 0xFF : 0x00); return 4;        // SALC
        case 0xD7: setR8(0, rd8(seg(DS), uint16_t(r[BX] + (r[AX] & 0xFF)))); return 11;
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
            modrm(); if (mod != 3) rd8(eaSeg, eaOff); return 2;       // ESC: no coprocessor
        case 0xE0: case 0xE1: case 0xE2: case 0xE3: {
            int8_t d = int8_t(fetch());
            bool jump;
            if (op == 0xE3) jump = r[CX] == 0;
            else {
                r[CX]--;
                jump = r[CX] != 0;
                if (op == 0xE0) jump = jump && !getF(ZF);
                if (op == 0xE1) jump = jump && getF(ZF);
            }
            if (jump) { ip = uint16_t(ip + d); return 17; }
            return 5;
        }
        case 0xE4: setR8(0, bus->in(fetch())); return 10;
        case 0xE5: { uint8_t p = fetch(); r[AX] = inWord(p); return 14; }
        case 0xE6: bus->out(fetch(), uint8_t(r[AX])); return 10;
        case 0xE7: { uint8_t p = fetch(); outWord(p, r[AX]); return 14; }
        case 0xE8: { int16_t d = int16_t(fetch16()); push(ip); ip = uint16_t(ip + d); return 19; }
        case 0xE9: { int16_t d = int16_t(fetch16()); ip = uint16_t(ip + d); return 15; }
        case 0xEA: { uint16_t o = fetch16(), s = fetch16(); ip = o; sr[CS] = s; return 15; }
        case 0xEB: { int8_t d = int8_t(fetch()); ip = uint16_t(ip + d); return 15; }
        case 0xEC: setR8(0, bus->in(r[DX])); return 8;
        case 0xED: r[AX] = inWord(r[DX]); return 12;
        case 0xEE: bus->out(r[DX], uint8_t(r[AX])); return 8;
        case 0xEF: outWord(r[DX], r[AX]); return 12;
        case 0xF4: halted = true; return 2;
        case 0xF5: flags ^= CF; return 2;
        case 0xF6: modrm(); group3_8(); return 2;
        case 0xF7: modrm(); group3_16(); return 2;
        case 0xF8: setF(CF, false); return 2;
        case 0xF9: setF(CF, true); return 2;
        case 0xFA: setF(IF, false); return 2;
        case 0xFB: if (!getF(IF)) inhibitIrq = true; setF(IF, true); return 2;
        case 0xFC: setF(DF, false); return 2;
        case 0xFD: setF(DF, true); return 2;
        case 0xFE: {
            modrm();
            uint8_t v = getRM8();
            if (reg == 0) setRM8(inc8(v));
            else if (reg == 1) setRM8(dec8(v));
            else if (reg == 7) { push(uint16_t(0xFF00 | v)); }
            return mod == 3 ? 3 : 15;
        }
        case 0xFF: {
            modrm();
            switch (reg) {
                case 0: setRM16(inc16(getRM16())); return mod == 3 ? 3 : 15;
                case 1: setRM16(dec16(getRM16())); return mod == 3 ? 3 : 15;
                case 2: { uint16_t t = getRM16(); push(ip); ip = t; return 21; }
                case 3: {
                    uint16_t o = rd16(eaSeg, eaOff), s = rd16(eaSeg, uint16_t(eaOff + 2));
                    push(sr[CS]); push(ip);
                    sr[CS] = s; ip = o;
                    return 37;
                }
                case 4: ip = getRM16(); return 18;
                case 5: {
                    uint16_t o = rd16(eaSeg, eaOff), s = rd16(eaSeg, uint16_t(eaOff + 2));
                    sr[CS] = s; ip = o;
                    return 24;
                }
                default: {
                    uint16_t v = getRM16();
                    if (mod == 3 && rm == SP) v = uint16_t(v - 2);
                    push(v);
                    return 16;
                }
            }
        }
    }
    return 2;
}
