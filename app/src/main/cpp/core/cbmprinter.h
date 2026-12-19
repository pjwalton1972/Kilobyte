// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A Commodore printer (an MPS-801 or the like) as device 4 on the serial bus,
// for the C64, C128, VIC-20 and Plus/4. Rather than the bus's handshakes, the
// KERNAL's own LISTEN, SECOND, CIOUT and UNLSN are caught while device 4 is
// addressed: each is found through the KERNAL's jump table (FFB1h, FF93h,
// FFA8h, FFAEh), so any version of the Commodore KERNAL works; the free Open
// ROMs, which take other routes, don't print. What's sent goes from PETSCII
// into ASCII (secondary address 7: the lower case set) to the shared printer.
#pragma once
#include "m6502.h"
#include "printer.h"
#include <cstdint>

struct CbmPrinter {
    uint16_t listen = 0, second = 0, ciout = 0, unlsn = 0;
    bool listening = false;
    int sa = 0;

    // kernal: the KERNAL ROM image, which ends at FFFFh.
    void setup(const uint8_t* kernal, size_t len) {
        listen = second = ciout = unlsn = 0;
        if (len < 0x100) return;
        auto target = [&](uint16_t v) -> uint16_t {
            size_t o = v - (0x10000 - len);
            return kernal[o] == 0x4C ? uint16_t(kernal[o + 1] | kernal[o + 2] << 8) : 0;   // JMP
        };
        listen = target(0xFFB1); second = target(0xFF93); ciout = target(0xFFA8); unlsn = target(0xFFAE);
        listening = false;
    }
    bool at(uint16_t pc) const { return pc && (pc == listen || pc == second || pc == ciout || pc == unlsn); }

    // At one of those routines (with the KERNAL in): handle it for device 4 and
    // return to the caller, else leave it be. rd/wr reach memory (the stack, the status at 90h).
    template <class Rd, class Wr> bool trap(M6502& cpu, Rd rd, Wr wr, Printer& p) {
        uint16_t pc = cpu.PC;
        if (pc == listen) {
            if ((cpu.A & 0x1F) != 4) { listening = false; return false; }
            listening = true; sa = 0;
        } else if (!listening) return false;
        else if (pc == second) sa = cpu.A & 0x0F;
        else if (pc == ciout) send(cpu.A, p);
        else if (pc == unlsn) listening = false;
        else return false;
        uint16_t lo = rd(uint16_t(0x100 | uint8_t(cpu.S + 1))), hi = rd(uint16_t(0x100 | uint8_t(cpu.S + 2)));
        cpu.S = uint8_t(cpu.S + 2);
        cpu.PC = uint16_t(((hi << 8) | lo) + 1);
        cpu.P &= uint8_t(~M6502::FC);
        wr(uint16_t(0x90), uint8_t(0));                 // the status: all well
        return true;
    }

    bool afterCr = false;
    void send(uint8_t c, Printer& p) { put(c, sa == 7, p, afterCr); }

    // A Commodore printer's character: PETSCII to ASCII, the lower case set when asked.
    // A CR is a new line; a LF just after one (as BASIC 2 on the PET sends) adds nothing.
    static void put(uint8_t c, bool lower, Printer& p, bool& afterCr) {
        bool cr = afterCr;
        afterCr = c == 0x0D;
        if (c == 0x0D) { p.put(0x0D); p.put(0x0A); }
        else if (c == 0x0A) { if (!cr) p.put(c); }
        else if (c == 0x0C) p.put(c);
        else if (c >= 0x41 && c <= 0x5A) p.put(lower ? uint8_t(c + 0x20) : c);
        else if (c >= 0xC1 && c <= 0xDA) p.put(uint8_t(c - 0x80));
        else if (c >= 0x20 && c < 0x41) p.put(c);
        else if (c >= 0x5B && c <= 0x5F) p.put(c == 0x5C ? uint8_t('#') : c == 0x5E ? uint8_t('^') : c == 0x5F ? uint8_t('<') : c);
    }
};
