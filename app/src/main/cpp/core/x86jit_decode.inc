// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Part of class JitCore (x86jit.cpp): decoding, and what each instruction does
// to the flags.

    struct Bytes { const uint8_t* q; int n, at = 0; bool bad = false;
        uint8_t u8() { if (at >= n) { bad = true; return 0; } return q[at++]; }
        uint32_t u16() { uint32_t v = u8(); return v | (uint32_t(u8()) << 8); }
        uint32_t u32() { uint32_t v = u16(); return v | (u16() << 16); }
        uint32_t s8() { return uint32_t(int32_t(int8_t(u8()))); }
    };
    struct ModRM { int mod, reg, rm; };
    uint32_t dMode = 0;

    ModRM modrm(Insn& i, Bytes& f, bool as32, int ov) {
        uint8_t b = f.u8();
        ModRM m{ b >> 6, (b >> 3) & 7, b & 7 };
        if (m.mod == 3) return m;
        int ds = CpuX86::DS;
        const uint8_t* q0 = f.q;
        i.as16 = !as32; i.base = i.index = -1; i.scale = 0; i.disp = 0;
        if (!as32) {
            static const int8_t B[8] = { 3, 3, 5, 5, 6, 7, 5, 3 }, X[8] = { 6, 7, 6, 7, -1, -1, -1, -1 };
            i.base = B[m.rm]; i.index = X[m.rm];
            if (m.rm == 2 || m.rm == 3 || m.rm == 6) ds = CpuX86::SS;
            if (m.mod == 0 && m.rm == 6) { i.base = -1; i.disp = f.u16(); ds = CpuX86::DS; }
            else if (m.mod == 1) i.disp = f.s8();
            else if (m.mod == 2) i.disp = f.u16();
        } else {
            if (m.rm == 4) {
                uint8_t s = f.u8();
                int sc = s >> 6, x = (s >> 3) & 7, ba = s & 7;
                if (ba == 5 && m.mod == 0) { i.dispAt = uint8_t(f.at); i.disp = f.u32(); if (x != 4) { i.index = int8_t(x); i.scale = uint8_t(sc); } }
                else {
                    if (ba == 4 || ba == 5) ds = CpuX86::SS;
                    if (x != 4) { i.base = int8_t(ba); i.index = int8_t(x); i.scale = uint8_t(sc); }
                    else if (sc) { i.index = int8_t(ba); i.scale = uint8_t(sc); }      // as the interpreter: the base is scaled
                    else i.base = int8_t(ba);
                }
            } else if (m.rm == 5 && m.mod == 0) { i.dispAt = uint8_t(f.at); i.disp = f.u32(); }
            else { i.base = int8_t(m.rm); if (m.rm == 5) ds = CpuX86::SS; }
            if (m.mod == 1) i.disp += f.s8();
            else if (m.mod == 2) { i.dispAt = uint8_t(f.at); i.disp += f.u32(); }
        }
        (void)q0;
        i.seg = int8_t(ov >= 0 ? ov : ds);
        return m;
    }
    static void setRM(Insn& i, const ModRM& m, bool dst) {
        Opnd k = m.mod == 3 ? O_REG : O_MEM;
        if (dst) { i.dst = k; i.dreg = uint8_t(m.rm); } else { i.src = k; i.sreg = uint8_t(m.rm); }
    }

    static uint32_t condUse(int cc) {
        switch (cc >> 1) { case 0: return F_O; case 1: return F_C; case 2: return F_Z; case 3: return F_C | F_Z; case 4: return F_S; case 5: return F_P; case 6: return F_S | F_O; default: return F_S | F_O | F_Z; }
    }

    // Decode one instruction at eip. False: it runs off the page, or isn't one
    // whose length is known (the block stops before it).
    bool decode(Insn& i, uint32_t eip, const uint8_t* q, int n, uint32_t mode) {
        i = Insn();
        i.eip = eip; dMode = mode;
        bool big = (mode & M_CS32) != 0;
        bool os = big, as = big;
        int ov = -1, rep = 0;
        Bytes f{ q, std::min(n, 15) };
        uint8_t op;
        for (;;) {
            op = f.u8();
            if (f.bad) return false;
            switch (op) {
            case 0x26: ov = 0; continue; case 0x2E: ov = 1; continue; case 0x36: ov = 2; continue; case 0x3E: ov = 3; continue;
            case 0x64: ov = 4; continue; case 0x65: ov = 5; continue;
            case 0x66: os = !big; continue; case 0x67: as = !big; continue;
            case 0xF2: case 0xF3: rep = op; continue;
            case 0xF0: return fallTail(i, f, big, os, as, true);
            }
            break;
        }
        const uint8_t osz = os ? 4 : 2;
        auto w = [&](bool wide) -> uint8_t { return wide ? osz : 1; };
        auto immz = [&](int sz) { return sz == 1 ? uint32_t(f.u8()) : sz == 2 ? f.u16() : (i.immAt = uint8_t(f.at), f.u32()); };
        bool ok = true;
        auto fall = [&](bool modeCh = false, bool ends = false) { i.kind = ends ? K_ENDFALL : K_FALL; i.ends = ends; i.modeChange = modeCh; i.use = F_ALL; i.def = 0; i.cost = 0; };

        if (op < 0x40 && (op & 7) < 6) {
            int k = op & 7;
            i.kind = K_ALU; i.op = op >> 3;
            i.sz = w(op & 1);
            if (k < 4) {
                ModRM m = modrm(i, f, as, ov);
                if (k < 2) { setRM(i, m, true); i.src = O_REG; i.sreg = uint8_t(m.reg); i.cost = m.mod == 3 ? 1 : i.op == 7 ? 2 : 3; }
                else { i.dst = O_REG; i.dreg = uint8_t(m.reg); setRM(i, m, false); i.cost = m.mod == 3 ? 1 : 2; }
            } else { i.dst = O_REG; i.dreg = 0; i.src = O_IMM; i.imm = immz(i.sz); }
            i.def = F_ALL; i.use = (i.op == 2 || i.op == 3) ? F_C : 0;
        } else switch (op) {
        case 0x06: case 0x0E: case 0x16: case 0x1E: i.kind = K_PUSHSEG; i.op = op >> 3; i.sz = osz; break;
        case 0x17: fall(true); break;
        case 0x07: case 0x1F: i.kind = K_POPSEG; i.op = op >> 3; i.sz = osz; i.cost = 4; break;
        case 0x27: case 0x2F: case 0x37: case 0x3F: fall(); break;
        case 0x0F: ok = decode0F(i, f, os, as, ov, rep); break;
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
            i.kind = op < 0x48 ? K_INC : K_DEC; i.sz = osz; i.dst = O_REG; i.dreg = op & 7; i.def = F_ALL & ~F_C; break;
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
            i.kind = K_PUSH; i.sz = osz; i.src = O_REG; i.sreg = op & 7; break;
        case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
            i.kind = K_POP; i.sz = osz; i.dst = O_REG; i.dreg = op & 7; break;
        case 0x61: if (os && !(mode & M_SS32)) { fall(); break; }            // (it loads the top of ESP too)
            [[fallthrough]];
        case 0x60: i.kind = op == 0x60 ? K_PUSHA : K_POPA; i.sz = osz; i.cost = 5; break;
        case 0x62: case 0x63: modrm(i, f, as, ov); fall(); break;
        case 0x68: i.kind = K_PUSH; i.sz = osz; i.src = O_IMM; i.imm = immz(osz); break;
        case 0x6A: i.kind = K_PUSH; i.sz = osz; i.src = O_IMM; i.imm = f.s8(); break;
        case 0x69: case 0x6B: {
            ModRM m = modrm(i, f, as, ov);
            i.kind = K_IMUL; i.sz = osz; i.dst = O_REG; i.dreg = uint8_t(m.reg); setRM(i, m, false);
            i.imm = op == 0x69 ? immz(osz) : f.s8(); i.op = 1; i.def = F_ALL; i.cost = 9; break;
        }
        case 0x6C: case 0x6D: case 0x6E: case 0x6F: fall(); break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
        case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F:
            i.kind = K_JCC; i.op = op & 15; i.sz = osz; i.imm = f.s8(); i.ends = true; i.use = condUse(i.op); break;
        case 0xA4: case 0xA5: case 0xAA: case 0xAB: case 0xAC: case 0xAD:
            if (rep) { fall(); i.rep = true; if (op < 0xA6 || op == 0xAA || op == 0xAB) { i.keep = true; i.use = 0; i.imm = uint32_t(op) | (uint32_t(w(op & 1)) << 8) | (as ? 0u : 1u << 16) | (uint32_t(ov >= 0 ? ov : 3) << 24); } break; }
            i.kind = K_STR; i.op = op; i.sz = w(op & 1); i.as16 = !as; i.seg = int8_t(ov >= 0 ? ov : 3); i.cost = op < 0xA6 ? 4 : op < 0xAC ? 3 : 2; break;
        case 0xA6: case 0xA7: case 0xAE: case 0xAF: fall(); i.rep = rep != 0; break;
        case 0x80: case 0x81: case 0x82: case 0x83: {
            i.sz = w(op & 1);
            ModRM m = modrm(i, f, as, ov);
            i.kind = K_ALU; i.op = uint8_t(m.reg); setRM(i, m, true); i.src = O_IMM;
            i.imm = op == 0x81 ? immz(i.sz) : op == 0x83 ? f.s8() : f.u8();
            i.cost = m.mod == 3 ? 1 : i.op == 7 ? 2 : 3;
            i.def = F_ALL; i.use = (i.op == 2 || i.op == 3) ? F_C : 0; break;
        }
        case 0x84: case 0x85: { i.sz = w(op & 1); ModRM m = modrm(i, f, as, ov); i.kind = K_TEST; setRM(i, m, true); i.src = O_REG; i.sreg = uint8_t(m.reg); i.def = F_ALL; i.cost = m.mod == 3 ? 1 : 2; break; }
        case 0x86: case 0x87: { i.sz = w(op & 1); ModRM m = modrm(i, f, as, ov); i.kind = K_XCHG; setRM(i, m, true); i.src = O_REG; i.sreg = uint8_t(m.reg); i.cost = 3; break; }
        case 0x88: case 0x89: { i.sz = w(op & 1); ModRM m = modrm(i, f, as, ov); i.kind = K_MOV; setRM(i, m, true); i.src = O_REG; i.sreg = uint8_t(m.reg); break; }
        case 0x8A: case 0x8B: { i.sz = w(op & 1); ModRM m = modrm(i, f, as, ov); i.kind = K_MOV; i.dst = O_REG; i.dreg = uint8_t(m.reg); setRM(i, m, false); break; }
        case 0x8C: { ModRM m = modrm(i, f, as, ov); if (m.reg > 5) { fall(false, true); break; } i.kind = K_MOVSEG; i.op = uint8_t(m.reg); setRM(i, m, true); i.sz = m.mod == 3 ? osz : 2; break; }
        case 0x8D: { ModRM m = modrm(i, f, as, ov); if (m.mod == 3) { fall(false, true); break; } i.kind = K_LEA; i.sz = osz; i.dst = O_REG; i.dreg = uint8_t(m.reg); break; }
        case 0x8E: { ModRM m = modrm(i, f, as, ov); if (m.reg == 1 || m.reg == 2 || m.reg > 5) { fall(true); break; } i.kind = K_LOADSEG; i.op = uint8_t(m.reg); i.sz = 2; setRM(i, m, false); i.cost = 3; break; }
        case 0x8F: modrm(i, f, as, ov); fall(); break;
        case 0x90: i.kind = K_NOP; break;
        case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
            i.kind = K_XCHG; i.sz = osz; i.dst = O_REG; i.dreg = 0; i.src = O_REG; i.sreg = op & 7; i.cost = 2; break;
        case 0x98: i.kind = K_CWDE; i.sz = osz; i.cost = 3; break;
        case 0x99: i.kind = K_CDQ; i.sz = osz; i.cost = 2; break;
        case 0x9A: immz(osz); f.u16(); fall(true, true); break;
        case 0x9B: fall(); break;
        case 0x9C: if (mode & M_USER) fall(); else { i.kind = K_PUSHF; i.sz = osz; i.use = F_ALL; i.cost = 9; } break;
        case 0x9D: fall(true, true); break;
        case 0x9E: i.kind = K_SAHF; i.def = F_ALL & ~F_O; i.cost = 2; break;
        case 0x9F: fall(); break;
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: {
            i.sz = w(op & 1); i.kind = K_MOV; i.as16 = !as; i.disp = as ? f.u32() : f.u16(); i.seg = int8_t(ov >= 0 ? ov : 3);
            if (op < 0xA2) { i.dst = O_REG; i.dreg = 0; i.src = O_MEM; } else { i.dst = O_MEM; i.src = O_REG; i.sreg = 0; }
            break;
        }
        case 0xA8: case 0xA9: i.sz = w(op & 1); i.kind = K_TEST; i.dst = O_REG; i.dreg = 0; i.src = O_IMM; i.imm = immz(i.sz); i.def = F_ALL; break;
        case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
            i.kind = K_MOV; i.sz = 1; i.dst = O_REG; i.dreg = op & 7; i.src = O_IMM; i.imm = f.u8(); break;
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
            i.kind = K_MOV; i.sz = osz; i.dst = O_REG; i.dreg = op & 7; i.src = O_IMM; i.imm = immz(osz); break;
        case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
            i.sz = w(op & 1);
            ModRM m = modrm(i, f, as, ov);
            setRM(i, m, true);
            i.kind = K_SHIFT; i.op = uint8_t(m.reg == 6 ? 4 : m.reg);
            uint32_t cnt = op < 0xC2 ? f.u8() & 31u : 1;
            if (op >= 0xD2) { i.src = O_REG; i.cost = 4; if (i.op == 2 || i.op == 3) { fall(); break; } i.def = 0; i.use = 0; break; }
            i.src = O_IMM; i.imm = cnt; i.cost = m.mod == 3 ? 1 : 3;
            if (!cnt) { if (m.mod == 3) { i.kind = K_NOP; } else fall(); break; }
            if (i.op == 2 || i.op == 3) { if (cnt != 1) { fall(); break; } i.def = F_C | F_O; i.use = F_C; break; }
            if (i.op < 2) { i.def = F_C | F_O; break; }
            if (int(cnt) >= i.sz * 8) { fall(); break; }
            i.def = F_ALL; break;
        }
        case 0xC2: case 0xC3: i.kind = K_RET; i.sz = osz; i.imm = op == 0xC2 ? f.u16() : 0; i.ends = true; i.cost = 2; break;
        case 0xC4: case 0xC5: { ModRM m = modrm(i, f, as, ov); if (m.mod == 3) { fall(false, true); break; } i.kind = K_LXS; i.op = op == 0xC4 ? 0 : 3; i.sz = osz; i.dst = O_REG; i.dreg = uint8_t(m.reg); i.src = O_MEM; i.cost = 4; break; }
        case 0xC6: case 0xC7: {
            i.sz = w(op & 1); ModRM m = modrm(i, f, as, ov);
            uint32_t v = immz(i.sz);
            if (m.reg) { fall(false, true); break; }
            i.kind = K_MOV; setRM(i, m, true); i.src = O_IMM; i.imm = v; break;
        }
        case 0xC8: f.u16(); f.u8(); fall(); break;
        case 0xC9: i.kind = K_LEAVE; i.sz = osz; i.cost = 3; break;
        case 0xCA: f.u16(); fall(true, true); break;
        case 0xCB: case 0xCC: case 0xCE: case 0xCF: fall(true, true); break;
        case 0xCD: f.u8(); fall(true, true); break;
        case 0xD4: case 0xD5: f.u8(); fall(); break;
        case 0xD6: case 0xD7: fall(); break;
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
            ok = decodeFpu(i, f, op, as, ov); break;
        case 0xE0: case 0xE1: case 0xE2: case 0xE3:
            i.kind = K_LOOP; i.op = op & 3; i.as16 = !as; i.sz = osz; i.imm = f.s8(); i.ends = true; i.cost = 6; i.use = op < 0xE2 ? F_Z : 0; break;
        case 0xE4: case 0xE5: case 0xE6: case 0xE7: f.u8(); fall(); break;
        case 0xE8: i.kind = K_CALL; i.sz = osz; i.imm = os ? f.u32() : uint32_t(int32_t(int16_t(f.u16()))); i.ends = true; break;
        case 0xE9: i.kind = K_JMP; i.sz = osz; i.imm = os ? f.u32() : uint32_t(int32_t(int16_t(f.u16()))); i.ends = true; break;
        case 0xEB: i.kind = K_JMP; i.sz = osz; i.imm = f.s8(); i.ends = true; break;
        case 0xEA: immz(osz); f.u16(); fall(true, true); break;
        case 0xEC: case 0xED: case 0xEE: case 0xEF: i.kind = op < 0xEE ? K_IN : K_OUT; i.sz = w(op & 1); i.cost = 20; break;
        case 0xF1: case 0xF4: fall(true, true); break;
        case 0xF5: i.kind = K_CF; i.op = 2; i.use = F_C; i.def = F_C; break;
        case 0xF8: i.kind = K_CF; i.op = 0; i.def = F_C; break;
        case 0xF9: i.kind = K_CF; i.op = 1; i.def = F_C; break;
        case 0xFA: if (mode & M_USER) { fall(); i.use = 0; } else { i.kind = K_CLI; i.cost = 7; } break;
        case 0xFB: fall(false, true); break;
        case 0xFC: i.kind = K_DF; i.op = 0; i.cost = 2; break;
        case 0xFD: i.kind = K_DF; i.op = 1; i.cost = 2; break;
        case 0xF6: case 0xF7: {
            i.sz = w(op & 1); ModRM m = modrm(i, f, as, ov); setRM(i, m, true);
            switch (m.reg) {
            case 0: case 1: i.kind = K_TEST; i.src = O_IMM; i.imm = immz(i.sz); i.def = F_ALL; i.cost = m.mod == 3 ? 1 : 2; break;
            case 2: i.kind = K_NOT; i.cost = m.mod == 3 ? 1 : 3; break;
            case 3: i.kind = K_NEG; i.def = F_ALL; i.cost = m.mod == 3 ? 1 : 3; break;
            case 4: case 5: i.kind = K_MUL; i.op = uint8_t(m.reg == 5); i.def = F_ALL; i.cost = i.sz == 4 ? 10 : 11; break;
            default: i.kind = K_DIV; i.op = uint8_t(m.reg == 7); i.cost = i.sz == 4 ? 41 : i.sz == 2 ? 25 : 17; break;
            }
            break;
        }
        case 0xFE: case 0xFF: {
            i.sz = w(op & 1); ModRM m = modrm(i, f, as, ov);
            setRM(i, m, true);
            if (m.reg < 2) { i.kind = m.reg ? K_DEC : K_INC; i.def = F_ALL & ~F_C; i.cost = m.mod == 3 ? 1 : 3; break; }
            if (op == 0xFE) { fall(false, true); break; }
            setRM(i, m, false); i.dst = O_NONE;
            if (m.reg == 2) { i.kind = K_CALLI; i.ends = true; i.cost = 2; }
            else if (m.reg == 4) { i.kind = K_JMPI; i.ends = true; i.cost = 2; }
            else if (m.reg == 6) { i.kind = K_PUSH; i.cost = 2; }
            else fall(true, true);
            break;
        }
        default: ok = false;
        }
        if (!ok || f.bad) return false;
        i.next = big ? eip + uint32_t(f.at) : (eip + uint32_t(f.at));
        if (!big && i.next > 0xFFFF) return false;
        checkSegs(i, mode);
        i.decoded = true;
        return true;
    }

    // LOCK prefix: the interpreter takes it; only the length matters.
    bool fallTail(Insn& i, Bytes& f, bool big, bool os, bool as, bool) {
        (void)big;
        uint8_t op = f.u8();
        while (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E || op == 0x64 || op == 0x65 || op == 0x66 || op == 0x67) {
            if (op == 0x66) os = !os; else if (op == 0x67) as = !as;
            op = f.u8();
        }
        int imm = 0;
        if (op == 0x0F) { op = f.u8(); if (op == 0xBA) imm = 1; else if (!((op >= 0xA3 && op <= 0xBB) || (op >= 0xB0 && op <= 0xB1) || op == 0xC0 || op == 0xC1 || op == 0xC7)) return false; }
        else if (op == 0x81) imm = os ? 4 : 2;
        else if (op == 0x80 || op == 0x82 || op == 0x83) imm = 1;
        else if (!((op < 0x40 && (op & 7) < 2) || op == 0x86 || op == 0x87 || op == 0xFE || op == 0xFF || op == 0xF6 || op == 0xF7)) return false;
        ModRM m = modrm(i, f, as, -1);
        if ((op == 0xF6 || op == 0xF7) && m.reg < 2) return false;
        while (imm--) f.u8();
        if (f.bad) return false;
        i = [&] { Insn n; n.eip = i.eip; return n; }();
        i.kind = K_FALL; i.use = F_ALL; i.cost = 0; i.next = i.eip + uint32_t(f.at); i.decoded = true;
        return true;
    }

    bool decode0F(Insn& i, Bytes& f, bool os, bool as, int ov, int rep) {
        (void)rep;
        uint8_t op = f.u8();
        const uint8_t osz = os ? 4 : 2;
        auto fall = [&](bool modeCh = false, bool ends = false) { i.kind = ends ? K_ENDFALL : K_FALL; i.ends = ends; i.modeChange = modeCh; i.use = F_ALL; i.def = 0; i.cost = 0; return true; };
        if (op >= 0x80 && op < 0x90) { i.kind = K_JCC; i.op = op & 15; i.sz = osz; i.imm = os ? f.u32() : uint32_t(int32_t(int16_t(f.u16()))); i.ends = true; i.use = condUse(i.op); return true; }
        if (op >= 0x90 && op < 0xA0) { ModRM m = modrm(i, f, as, ov); i.kind = K_SETCC; i.op = op & 15; i.sz = 1; setRM(i, m, true); i.use = condUse(i.op); return true; }
        if (op >= 0xC8 && op < 0xD0) { if (osz == 2) return fall(); i.kind = K_BSWAP; i.dst = O_REG; i.dreg = op & 7; return true; }
        switch (op) {
        case 0x00: case 0x01: modrm(i, f, as, ov); return fall(true, true);
        case 0x02: case 0x03: modrm(i, f, as, ov); return fall();
        case 0x06: case 0x08: case 0x09: return fall(true, true);
        case 0x20: case 0x21: f.u8(); return fall();
        case 0x22: case 0x23: f.u8(); return fall(true, true);
        case 0x30: return fall(true, true);
        case 0x31: i.kind = K_RDTSC; i.cost = 12; return true;
        case 0x32: case 0x33: case 0xA2: fall(); i.use = 0; return true;
        case 0xA0: case 0xA8: i.kind = K_PUSHSEG; i.op = op == 0xA0 ? 4 : 5; i.sz = osz; return true;
        case 0xA1: case 0xA9: i.kind = K_POPSEG; i.op = op == 0xA1 ? 4 : 5; i.sz = osz; i.cost = 4; return true;
        case 0xA3: case 0xAB: case 0xB3: case 0xBB: {
            ModRM m = modrm(i, f, as, ov);
            if (m.mod != 3 && osz == 2) return fall();
            i.kind = m.mod == 3 ? K_BT : K_BTMEM; i.op = uint8_t((op >> 3) & 3); i.sz = osz; setRM(i, m, true); i.src = O_REG; i.sreg = uint8_t(m.reg); i.def = F_C; i.cost = 4; return true;
        }
        case 0xBA: {
            ModRM m = modrm(i, f, as, ov); uint8_t b = f.u8();
            if (m.reg < 4) return fall(false, true);
            i.kind = K_BT; i.op = uint8_t(m.reg & 3); i.sz = osz; setRM(i, m, true); i.src = O_IMM; i.imm = b & (osz * 8 - 1); i.def = F_C; i.cost = 4; return true;
        }
        case 0xA4: case 0xA5: case 0xAC: case 0xAD: {
            ModRM m = modrm(i, f, as, ov);
            uint32_t cnt = (op & 1) ? 0 : f.u8() & 31u;
            if (osz == 2 || (!(op & 1) && !cnt)) return fall();
            i.kind = K_SHXD; i.op = op >= 0xAC; i.sz = 4; setRM(i, m, true); i.sreg = uint8_t(m.reg); i.src = (op & 1) ? O_REG : O_IMM; i.imm = cnt; i.cost = 4;
            i.def = (op & 1) ? 0 : F_ALL; return true;
        }
        case 0xAF: { ModRM m = modrm(i, f, as, ov); i.kind = K_IMUL; i.op = 0; i.sz = osz; i.dst = O_REG; i.dreg = uint8_t(m.reg); setRM(i, m, false); i.def = F_ALL; i.cost = 9; return true; }
        case 0xB1: case 0xC1: {
            ModRM m = modrm(i, f, as, ov);
            if (osz == 2) return fall();
            i.kind = op == 0xB1 ? K_CMPXCHG : K_XADD; i.sz = 4; setRM(i, m, true); i.src = O_REG; i.sreg = uint8_t(m.reg); i.def = F_ALL; i.cost = op == 0xB1 ? 6 : 4; return true;
        }
        case 0xB0: case 0xC0: case 0xC7: modrm(i, f, as, ov); return fall();
        case 0xB2: modrm(i, f, as, ov); return fall(true);
        case 0xB4: case 0xB5: { ModRM m = modrm(i, f, as, ov); if (m.mod == 3) return fall(false, true); i.kind = K_LXS; i.op = op == 0xB4 ? 4 : 5; i.sz = osz; i.dst = O_REG; i.dreg = uint8_t(m.reg); i.src = O_MEM; i.cost = 4; return true; }
        case 0xB6: case 0xB7: case 0xBE: case 0xBF: {
            ModRM m = modrm(i, f, as, ov); i.kind = op < 0xB8 ? K_MOVZX : K_MOVSX; i.sz = osz; i.srcSz = (op & 1) ? 2 : 1;
            i.dst = O_REG; i.dreg = uint8_t(m.reg); setRM(i, m, false); i.cost = m.mod == 3 ? 3 : 3; return true;
        }
        case 0xBC: case 0xBD: { ModRM m = modrm(i, f, as, ov); if (osz == 2) return fall(); i.kind = op == 0xBC ? K_BSF : K_BSR; i.dst = O_REG; i.dreg = uint8_t(m.reg); setRM(i, m, false); i.use = 0; i.def = F_ALL; i.cost = 7; return true; }
        case 0x77: return decodeMmx(i, f, op, as, ov);
        }
        if ((op >= 0x60 && op <= 0x7F) || (op >= 0xD1 && op <= 0xFE)) return decodeMmx(i, f, op, as, ov);
        return false;
    }
#ifdef JIT_THREADED
    static constexpr bool MMX_SHIFTS = true;
#else
    static constexpr bool MMX_SHIFTS = AsmHost::MMX_SHIFTS;
#endif
    bool decodeMmx(Insn& i, Bytes& f, uint8_t op, bool as, int ov) {
        i.use = 0; i.fp = true;
        ModRM m{ 3, 0, 0 };
        if (op != 0x77) { m = modrm(i, f, as, ov); if (op >= 0x71 && op <= 0x73) i.imm = f.u8(); }
        i.fop = op; i.freg = uint8_t(m.reg); i.frm = uint8_t(m.rm); i.fmem = m.mod != 3;
        bool in = (dMode & M_FPU) && (dMode & M_MMX);
        if (op == 0x6E || op == 0x7E) i.sz = 4; else i.sz = 8;
        if (op == 0x77 || (op > 0x77 && op < 0x7E && op != 0x7E)) in = false;
        else if (op >= 0x71 && op <= 0x73) in = in && !i.fmem && (m.reg == 2 || m.reg == 6 || (m.reg == 4 && op != 0x73));
        else if (op != 0x6E && op != 0x7E && op != 0x6F && op != 0x7F) in = in && mmxFn[op] && (MMX_SHIFTS || !((op >= 0xD1 && op <= 0xD3) || op == 0xE1 || op == 0xE2 || (op >= 0xF1 && op <= 0xF3)));
        if (in) {
            i.kind = K_MMX; i.cost = 1;
            if (i.fmem) { if (op == 0x7E || op == 0x7F) { i.dst = O_MEM; i.cost = 2; } else i.src = O_MEM; }
        } else { i.kind = K_FALL; i.cost = 0; i.modeChange = true; }
        return true;
    }
    bool decodeFpu(Insn& i, Bytes& f, uint8_t op, bool as, int ov) {
        ModRM m = modrm(i, f, as, ov);
        i.use = 0; i.fp = true;
        i.fop = op; i.freg = uint8_t(m.reg); i.frm = uint8_t(m.rm);
        const bool mem = m.mod != 3;
        const int r = m.reg;
        const uint32_t state = fpState();
        i.fdelta = 0;
        // What it does to the stack top
        int dl = 0;
        if (mem) switch (op) {
            case 0xD8: case 0xDA: case 0xDC: case 0xDE: dl = r == 3 ? 1 : 0; break;
            case 0xD9: dl = r == 0 ? -1 : r == 3 ? 1 : 0; break;
            case 0xDB: dl = r == 0 || r == 5 ? -1 : r == 3 || r == 7 ? 1 : 0; break;
            case 0xDD: dl = r == 0 ? -1 : r == 3 ? 1 : 0; break;
            default: dl = r == 0 || r == 4 || r == 5 ? -1 : r == 3 || r >= 6 ? 1 : 0; break;
        } else switch (op) {
            case 0xD8: case 0xDC: dl = r == 3 ? 1 : 0; break;
            case 0xD9: {
                static const int8_t F[8] = { 0, 1, -1, 1, -1, 0, -1, 1 }, H[8] = { 0, 1, 0, -1, 0, 0, 0, 0 };
                dl = r == 0 ? -1 : r == 3 ? 1 : r == 5 ? (m.rm < 7 ? -1 : 0) : r == 6 ? F[m.rm] : r == 7 ? H[m.rm] : 0; break;
            }
            case 0xDA: dl = r == 5 && m.rm == 1 ? 2 : 0; break;
            case 0xDB: dl = 0; break;
            case 0xDD: dl = r == 3 || r == 5 ? 1 : 0; break;
            case 0xDE: dl = r == 3 ? 2 : 1; break;
            default: dl = 0; break;
        }
        i.fdelta = int8_t(dl);
        // Which ones are done inline
        const bool ar = state == 1 || state == 2, any = state != 0;
        bool in = false; int cost = 1;
        if (mem) switch (op) {
            case 0xD8: case 0xDC: in = ar; i.sz = op == 0xD8 ? 4 : 8; i.src = O_MEM; cost = r >= 6 ? 39 : 1; break;
            case 0xDA: case 0xDE: in = ar; i.sz = op == 0xDA ? 4 : 2; i.src = O_MEM; cost = r >= 6 ? 42 : 4; break;
            case 0xD9: if (r == 0) { in = any; i.sz = 4; i.src = O_MEM; } else if (r == 2 || r == 3) { in = ar; i.sz = 4; i.dst = O_MEM; cost = 2; } else if (r == 7) { in = any; i.sz = 2; i.dst = O_MEM; cost = 2; } break;
            case 0xDB: if (r == 0) { in = any; i.sz = 4; i.src = O_MEM; cost = 3; } else if (r == 2 || r == 3) { in = any; i.sz = 4; i.dst = O_MEM; cost = 6; } break;
            case 0xDD: if (r == 0) { in = any; i.sz = 8; i.src = O_MEM; } else if (r == 2 || r == 3) { in = any; i.sz = 8; i.dst = O_MEM; cost = 2; } else if (r == 7) { in = any; i.sz = 2; i.dst = O_MEM; cost = 2; } break;
            default: if (r == 0) { in = any; i.sz = 2; i.src = O_MEM; cost = 3; } else if (r == 2 || r == 3) { in = any; i.sz = 2; i.dst = O_MEM; cost = 6; } break;
        } else switch (op) {
            case 0xD8: case 0xDC: in = ar; if (op == 0xDC && (r == 2 || r == 3)) in = false; cost = r >= 6 ? 39 : 1; break;
            case 0xDE: in = ar && (r != 2) && (r != 3 || m.rm == 1); cost = r >= 6 ? 39 : 1; break;
            case 0xD9: in = any && (r == 0 || r == 1 || (r == 4 && (m.rm < 2 || m.rm == 4)) || (r == 5 && (m.rm == 0 || m.rm == 6)) || (r == 7 && m.rm == 2 && ar)); cost = r == 7 ? 70 : r == 1 ? 0 : 1; break;
            case 0xDA: in = any && r == 5 && m.rm == 1; break;
            case 0xDD: in = any && (r >= 2 && r <= 5); break;
            case 0xDF: in = any && r == 4 && m.rm == 0; cost = 2; break;
            default: break;
        }
        if (in) { i.kind = K_FPU; i.cost = uint8_t(cost); i.fmem = mem; }
        else { i.kind = K_FALL; i.cost = 0; i.modeChange = true; i.src = i.dst = O_NONE; }
        return true;
    }
    uint32_t fpState() const { return (dMode & M_FPU) && !(dMode & M_MMX) ? (dMode >> M_FAST) & 3 : 0; }

    // Segments the inline code can't use send the instruction to the interpreter.
    void checkSegs(Insn& i, uint32_t mode) {
        if (i.kind == K_FALL || i.kind == K_ENDFALL) return;
        // A 32-bit jump in 16-bit code can leave the segment: let the interpreter check.
        if (!(mode & M_CS32) && i.sz == 4 && (i.kind == K_CALL || i.kind == K_JMP || i.kind == K_JCC || i.kind == K_RET || i.kind == K_CALLI || i.kind == K_JMPI || i.kind == K_LOOP)) {
            i.kind = K_ENDFALL; i.use = F_ALL; i.def = 0; i.cost = 0; i.modeChange = true; return;
        }
        auto cls = [&](int s) { return int((mode >> (M_SEGS + 2 * s)) & 3); };
        bool bad = false;
        auto need = [&](int s, bool write) { int k = cls(s); if (k == SEG_BAD || (write && k == SEG_RO)) bad = true; };
        if (i.src == O_MEM) need(i.seg, false);
        if (i.dst == O_MEM) {
            bool wr = !(i.kind == K_TEST || i.kind == K_MUL || i.kind == K_DIV || (i.kind == K_ALU && i.op == 7) || ((i.kind == K_BT || i.kind == K_BTMEM) && i.op == 0));
            need(i.seg, wr);
        }
        switch (i.kind) {
        case K_PUSH: case K_PUSHA: case K_PUSHF: case K_PUSHSEG: case K_CALL: case K_CALLI: need(CpuX86::SS, true); break;
        case K_POP: case K_POPSEG: case K_POPA: case K_LEAVE: case K_RET: need(CpuX86::SS, false); break;
        case K_STR:
            if (i.op < 0xA6 || i.op >= 0xAC) need(i.seg, false);
            if (i.op < 0xAC) need(CpuX86::ES, true);
            break;
        default: break;
        }
        if (bad) {
            bool e = i.ends;
            if (i.kind == K_FPU || i.kind == K_MMX) { i.kind = K_FALL; i.use = 0; i.cost = 0; i.modeChange = true; return; }
            i.kind = e ? K_ENDFALL : K_FALL; i.use = F_ALL; i.def = 0; i.cost = 0; i.modeChange = e;
        }
    }

    // Which flags does the code from eip onwards read before writing them?
    // Looks a little way ahead inside the page; the bytes read are noted.
    uint32_t flagsWanted(uint32_t eip, uint32_t startEip, uint32_t startOff, const uint8_t* page, uint32_t mode, uint64_t& chunks, int depth) {
        uint32_t need = 0, open = F_ALL;
        for (int n = 0; n < 10 && open; n++) {
            uint32_t o = startOff + (eip - startEip);
            if (o >= 0x1000 || (!(mode & M_CS32) && eip > 0xFFFF)) return need | open;
            Insn i;
            if (!decode(i, eip, page + o, int(0x1000 - o), mode)) return need | open;
            chunks |= (1ull << (o >> 6)) | (1ull << ((o + (i.next - eip) - 1) >> 6));
            // (a 32-bit operand at its end says nothing about flags, and may be one that gets patched)
            uint32_t n1 = i.next - eip;
            if (i.immAt && i.immAt + 4u == n1) n1 -= 4;
            if (i.dispAt && i.dispAt + 4u == n1) n1 -= 4;
            looked.push_back({ uint16_t(o), uint16_t(n1) });
            need |= i.use & open;
            open &= ~i.def;
            if (!open) break;
            if (i.kind == K_JMP) { eip = jumpTarget(i); continue; }
            if (i.kind == K_JCC) {
                if (depth >= 3) return need | open;
                need |= open & flagsWanted(jumpTarget(i), startEip, startOff, page, mode, chunks, depth + 1);
                eip = i.next; continue;
            }
            if (i.kind == K_CALL) { eip = jumpTarget(i); continue; }
            if (i.ends) return need | open;
            eip = i.next;
        }
        return need | open;
    }
    static uint32_t jumpTarget(const Insn& i) { uint32_t t = i.next + i.imm; return i.sz == 2 ? t & 0xFFFF : t; }
