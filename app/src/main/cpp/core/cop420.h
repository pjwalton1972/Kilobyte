// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// National Semiconductor COP420: a 4-bit microcontroller with 1K of ROM and
// 64 nybbles of RAM, used as the NewBrain's keyboard, display and tape
// processor. Instructions skip the next one rather than branch; one cycle
// each (two for the two-byte ones). The ports: D (4 outputs), G (4 in/out),
// L (8, here the microbus: the host writes Q and reads it back), IN (4
// inputs, IN1 able to interrupt), SI/SO/SK (the serial shift register or
// counter), and a timer that sets a flag every 1024 cycles.
//
// Instruction behaviour follows the COP420 data sheet and MAME's cop400
// core (Curt Coder, hap; BSD-3-Clause), read for reference; the code is new.
#pragma once
#include <cstdint>
#include <cstring>

class Cop420 {
public:
    struct Io {
        virtual ~Io() = default;
        virtual uint8_t inG() { return 0; }        // the G pins as driven outside (4 bits)
        virtual void outG(uint8_t) {}
        virtual void outD(uint8_t) {}
        virtual uint8_t inIN() { return 0; }       // IN3-IN0
        virtual int inSI() { return 0; }
        virtual void outSO(int) {}
        virtual void outSK(int) {}
    };

    uint8_t rom[0x400] = {};
    uint8_t ram[64] = {};
    uint16_t pc = 0, sa = 0, sb = 0, sc = 0;
    uint8_t a = 0, b = 0, c = 0, en = 0, g = 0, q = 0, sio = 0, skl = 1;
    uint8_t t = 0;                   // the timer's top 8 bits (it counts every 4 cycles)
    int tdiv = 0;
    bool sktLatch = true;
    uint8_t il = 0, inHist[4] = {}, siHist = 0;
    bool skip = false, lastSkip = false;
    int skipLbi = 0;
    uint8_t d = 0;
    Io* io = nullptr;

    void reset() {
        pc = 0; a = 0; b = 0; c = 0; en = 0; skl = 1; t = 0; tdiv = 0; sktLatch = true;
        il = 0; skip = false; skipLbi = 0; sio = 0; siHist = 0;
        d = 0; if (io) { io->outD(0); io->outSK(0); }
        writeG(0);
    }

    // the host's side of the microbus
    uint8_t busRead() const { return q; }
    void busWrite(uint8_t v) { writeG(g & 0x0E); q = v; }

    // One instruction cycle (a two-byte instruction takes two calls).
    void cycle() {
        // in shift-register mode SK clocks at the start of each cycle while SKL is set
        if (!(en & 1) && skl && io) { io->outSK(0); io->outSK(1); }
        uint8_t op = rom[pc & 0x3FF];
        pc = (pc + 1) & 0x3FF;
        if (second) {
            uint8_t first = opcode;
            second = false;
            if (skip) { skip = false; }
            else if (jidPending) { jidPending = false; exec2(first, op, true); }
            else exec2(first, op, false);
            if (skipLbi > 0) skipLbi--;
        } else {
            opcode = op;
            if ((en & 2) && (il & 2) && !controlTransfer(op) && !skipLbi) {
                // the IN1 interrupt: to 0FFh, skip state saved
                il &= uint8_t(~2);
                lastSkip = skip; skip = false;
                push(pc);
                pc = 0x0FF;
                en &= uint8_t(~2);
            } else if (twoByte(op)) {
                second = true;
            } else if (skip) {
                skip = false;
            } else if (op == 0xFF || op == 0xBF) {
                // JID and LQID: jump to (A, M) in this page and take the byte there
                if (op == 0xBF) push(pc);
                pc = uint16_t((pc & 0x300) | (a << 4) | ram[b & 0x3F]);
                second = true; jidPending = true;
            } else {
                exec(op);
                if (skipLbi > 0) skipLbi--;
            }
        }
        serial();
        inil();
        if (++tdiv >= 4) { tdiv = 0; if (++t == 0) sktLatch = true; }
    }

private:
    uint8_t opcode = 0x44;
    bool second = false, jidPending = false;

    static bool twoByte(uint8_t op) { return op == 0x23 || op == 0x33 || (op >= 0x60 && op <= 0x63) || (op >= 0x68 && op <= 0x6B); }
    static bool controlTransfer(uint8_t op) {
        return ((op & 0x80) && op != 0xBF) || (op & 0xF0) == 0x60 || (op & 0xFE) == 0x48;
    }
    void push(uint16_t v) { sc = sb; sb = sa; sa = v; }
    void pop() { pc = sa; sa = sb; sb = sc; }
    uint8_t& M() { return ram[b & 0x3F]; }
    void writeG(uint8_t v) { g = v & 0x0F; if (io) io->outG(g); }
    uint8_t inG() { return io ? io->inG() & 0x0F : 0; }
    void skUpdate() { if (io) io->outSK((en & 1) ? skl : 0); }
    void doSkip() { skip = true; }

    void serial() {
        if (!io) return;
        if (en & 1) {
            // binary counter: SIO counts down on each falling edge at SI
            io->outSO((en >> 3) & 1);
            siHist = uint8_t(((siHist << 1) & 0x0E) | (io->inSI() & 1));
            if ((siHist & 0x0F) == 0x0C) sio = (sio - 1) & 0x0F;
        } else {
            // shift register: SIO shifts left every cycle, SI into bit 0
            io->outSO((en & 8) ? (sio >> 3) & 1 : 0);
            sio = uint8_t(((sio << 1) | (io->inSI() & 1)) & 0x0F);
        }
    }
    void inil() {
        uint8_t in = io ? io->inIN() : 0;
        for (int i = 0; i < 4; i++) {
            inHist[i] = uint8_t((inHist[i] << 1) | ((in >> i) & 1));
            if ((inHist[i] & 7) == 4) il |= uint8_t(1 << i);   // a falling edge held
        }
    }

    void lbi(uint8_t v, bool direct) {
        // successive LBIs: only the first takes effect
        skipLbi++;
        if (skipLbi > 1) return;
        skipLbi++;
        b = direct ? uint8_t(v & 0x3F) : uint8_t((v & 0x30) | ((v + 1) & 0x0F));
    }

    void exec(uint8_t op) {
        uint8_t r = op & 0x30;
        switch (op) {
            case 0x00: a = 0; return;                                                   // CLRA
            case 0x01: if (!(M() & 1)) doSkip(); return;                                // SKMBZ 0
            case 0x02: a ^= M(); return;                                                // XOR
            case 0x03: if (!(M() & 4)) doSkip(); return;                                // SKMBZ 2
            case 0x10: a = uint8_t((a ^ 0xF) + M() + c); c = a > 0xF; if (c) { doSkip(); a &= 0xF; } return;   // CASC
            case 0x11: if (!(M() & 2)) doSkip(); return;                                // SKMBZ 1
            case 0x12: { uint8_t br = a & 3, bd = b & 0x0F; a = b >> 4; b = uint8_t((br << 4) | bd); return; }   // XABR
            case 0x13: if (!(M() & 8)) doSkip(); return;                                // SKMBZ 3
            case 0x20: if (c) doSkip(); return;                                         // SKC
            case 0x21: if (a == M()) doSkip(); return;                                  // SKE
            case 0x22: c = 1; return;                                                   // SC
            case 0x30: a = uint8_t(a + c + M()); c = a > 0xF; if (c) { doSkip(); a &= 0xF; } return;   // ASC
            case 0x31: a = (a + M()) & 0x0F; return;                                    // ADD
            case 0x32: c = 0; return;                                                   // RC
            case 0x40: a ^= 0x0F; return;                                               // COMP
            case 0x41: if (sktLatch) { sktLatch = false; doSkip(); } return;            // SKT
            case 0x42: M() &= 0xB; return;                                              // RMB 2
            case 0x43: M() &= 0x7; return;                                              // RMB 3
            case 0x44: return;                                                          // NOP
            case 0x45: M() &= 0xD; return;                                              // RMB 1
            case 0x46: M() |= 0x4; return;                                              // SMB 2
            case 0x47: M() |= 0x2; return;                                              // SMB 1
            case 0x48: pop(); skip = lastSkip; return;                                  // RET (restores skip after an interrupt)
            case 0x49: pop(); doSkip(); return;                                         // RETSK
            case 0x4A: a = (a + 10) & 0x0F; return;                                     // ADT
            case 0x4B: M() |= 0x8; return;                                              // SMB 3
            case 0x4C: M() &= 0xE; return;                                              // RMB 0
            case 0x4D: M() |= 0x1; return;                                              // SMB 0
            case 0x4E: a = b & 0x0F; return;                                            // CBA
            case 0x4F: { uint8_t tmp = sio; sio = a; a = tmp; if (skl != c) { skl = c; skUpdate(); } return; }   // XAS
            case 0x50: b = uint8_t((b & 0x30) | a); return;                             // CAB
        }
        switch (op & 0x0F) {
            case 0x04: if ((op & 0xC0) == 0) {                                          // XIS r
                uint8_t tmp = M(); M() = a; a = tmp;
                uint8_t bd = (b + 1) & 0x0F; b = uint8_t(((b & 0x30) | bd) ^ r);
                if (bd == 0) doSkip();
                return; } break;
            case 0x05: if ((op & 0xC0) == 0) { a = M(); b ^= r; return; } break;        // LD r
            case 0x06: if ((op & 0xC0) == 0) { uint8_t tmp = M(); M() = a; a = tmp; b ^= r; return; } break;   // X r
            case 0x07: if ((op & 0xC0) == 0) {                                          // XDS r
                uint8_t tmp = M(); M() = a; a = tmp;
                uint8_t bd = (b - 1) & 0x0F; b = uint8_t(((b & 0x30) | bd) ^ r);
                if (bd == 0x0F) doSkip();
                return; } break;
        }
        if (op < 0x40 && (op & 0x08)) { lbi(op, false); return; }                              // LBI r,d (one byte)
        if (op >= 0x51 && op <= 0x5F) { a = uint8_t(a + (op & 0x0F)); if (a > 0x0F) { doSkip(); a &= 0x0F; } return; }   // AISC
        if (op >= 0x70 && op <= 0x7F) { M() = op & 0x0F; b = uint8_t((b & 0x30) | ((b + 1) & 0x0F)); return; }   // STII
        if (op >= 0x80) {                                                               // JP / JSRP
            uint8_t page = uint8_t(pc >> 6) & 0x0F;
            uint16_t here = pc;
            if (page == 2 || page == 3) pc = uint16_t((here & 0x380) | (op & 0x7F));
            else if ((op & 0xC0) == 0xC0) pc = uint16_t((here & 0x3C0) | (op & 0x3F));
            else { push(pc); pc = uint16_t(0x80 | (op & 0x3F)); }
            return;
        }
        // anything else: no operation
    }

    void exec2(uint8_t op, uint8_t v, bool indirect) {
        if (indirect) {
            if (op == 0xFF) pc = uint16_t((pc & 0x300) | v);       // JID: the byte is the address
            else { q = v; pop(); }                                  // LQID: the byte to Q
            return;
        }
        if (op >= 0x60 && op <= 0x63) { pc = uint16_t(((op & 3) << 8) | v); return; }          // JMP
        if (op >= 0x68 && op <= 0x6B) { push(pc); pc = uint16_t(((op & 3) << 8) | v); return; } // JSR
        if (op == 0x23) {
            if (v < 0x40) a = ram[v & 0x3F];                                                // LDD
            else if (v >= 0x80 && v < 0xC0) { uint8_t tmp = a; a = ram[v & 0x3F]; ram[v & 0x3F] = tmp; }   // XAD
            return;
        }
        // 33 xx
        switch (v) {
            case 0x01: if (!(inG() & 1)) doSkip(); return;          // SKGBZ 0
            case 0x11: if (!(inG() & 2)) doSkip(); return;
            case 0x03: if (!(inG() & 4)) doSkip(); return;
            case 0x13: if (!(inG() & 8)) doSkip(); return;
            case 0x21: if (inG() == 0) doSkip(); return;            // SKGZ
            case 0x28: a = io ? io->inIN() & 0x0F : 0; return;      // ININ
            case 0x29: a = uint8_t((il & 9)); il = 0; return;       // INIL (CKO reads 0 here)
            case 0x2A: a = inG(); return;                           // ING
            case 0x2C: M() = q >> 4; a = q & 0x0F; return;          // CQMA
            case 0x2E: M() = 0x0F; a = 0x0F; return;                // INL (nothing on L)
            case 0x3A: writeG(M()); return;                         // OMG
            case 0x3C: q = uint8_t((a << 4) | M()); return;         // CAMQ
            case 0x3E: d = b & 0x0F; if (io) io->outD(d); return;   // OBD
        }
        if (v >= 0x50 && v <= 0x5F) { writeG(v & 0x0F); return; }  // OGI
        if (v >= 0x60 && v <= 0x6F) { if (en != (v & 0x0F)) { en = v & 0x0F; skUpdate(); } return; }   // LEI
        if (v >= 0x80 && v <= 0xBF) { lbi(v, true); }      // LBI (two-byte): r,d direct
    }
};
