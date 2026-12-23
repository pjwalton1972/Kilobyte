// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Zilog Z8036 Z-CIO: two eight-bit ports that can interrupt when their pins
// match a pattern, a four-bit port, and three sixteen-bit counters. As much of
// it as computers use: bit ports, pattern matching (not the handshakes), and
// the counters in all three output modes. The register numbers are the
// chip's own (0-3Fh).
#pragma once
#include <cstdint>
#include "stateio.h"

class Z8036 {
public:
    uint8_t inA = 0xFF, inB = 0xFF, inC = 0x0F;         // what's on the pins, for bits that are inputs
    void reset() { for (auto& x : r) x = 0; r[0] = 1; for (auto& c : ct) c = Counter(); matchA = matchB = false; irqDirty = true; }

    uint8_t outA() const { return pins(r[0x0D], r[0x23], r[0x22], inA); }
    uint8_t outB() const { return pins(r[0x0E], r[0x2B], r[0x2A], inB); }
    uint8_t outC() const { return pins(r[0x0F], r[0x06], r[0x05], inC) & 15; }
    bool counterOut(int n) const { return ct[n].out; }  // 0-2
    bool counterRunning(int n) const { return ct[n].run; }

    uint8_t read(int a) {
        a &= 0x3F;
        if (r[0] & 1) return a ? 0 : r[0];
        switch (a) {
        case 0x08: case 0x09: return uint8_t(r[a] | (a == 0x08 ? matchA : matchB) << 1);
        case 0x0A: case 0x0B: case 0x0C: return uint8_t((r[a] & 0xF4) | (ct[a - 0x0A].run ? 1 : 0));
        case 0x0D: return uint8_t(outA() ^ r[0x22]);
        case 0x0E: return uint8_t(outB() ^ r[0x2A]);
        case 0x0F: return uint8_t(((outC() ^ r[0x05]) & 15) | 0xF0);
        case 0x10: case 0x12: case 0x14: return uint8_t(ct[(a - 0x10) / 2].count >> 8);
        case 0x11: case 0x13: case 0x15: return uint8_t(ct[(a - 0x11) / 2].count);
        case 0x1F: { int s = source(); return s < 0 ? 0xFF : vector(s); }
        }
        return r[a];
    }

    void write(int a, uint8_t v) {
        a &= 0x3F;
        irqDirty = true;
        if (r[0] & 1) { if (a == 0) { r[0] = v; } return; }
        switch (a) {
        case 0x00: if (v & 1) reset(); else r[0] = v; return;
        case 0x01: r[1] = v; for (int n = 0; n < 3; n++) if (!enabled(n)) ct[n].run = false; return;
        case 0x08: case 0x09: command(a, v); return;
        case 0x0A: case 0x0B: case 0x0C: {
            command(a, v);
            Counter& c = ct[a - 0x0A];
            r[a] = uint8_t((r[a] & ~4) | (v & 4));
            if (v & 2 && enabled(a - 0x0A) && (!c.run || r[0x1C + a - 0x0A] & 4)) {       // the trigger
                c.count = constant(a - 0x0A); c.run = true; c.half = false;
                c.out = (r[0x1C + a - 0x0A] & 3) == 1;
            }
            return;
        }
        case 0x0F: r[a] = uint8_t((r[a] & (v >> 4)) | (v & ~(v >> 4) & 15)); return;    // the top four bits hold the others still
        case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x1F: return;
        }
        r[a] = v;
    }

    // Counts PCLK cycles. True if anything that could interrupt has changed.
    void tick(int cycles) {
        for (int n = 0; n < 3; n++) {
            Counter& c = ct[n];
            if (!c.run || !(r[0x0A + n] & 4)) continue;
            c.acc += cycles;
            int steps = c.acc >> 1;                     // they count at half PCLK
            c.acc &= 1;
            while (steps > 0) {
                int left = c.count ? c.count : 65536;
                if (steps < left) { c.count = uint16_t(left - steps); break; }
                steps -= left;
                uint8_t mode = r[0x1C + n];
                if ((mode & 3) == 2) { c.out = !c.out; c.half = !c.half; }          // a square wave: two rounds
                else if ((mode & 3) == 1) c.out = false;
                bool done = (mode & 3) != 2 || !c.half;
                c.count = constant(n);
                if (done) {
                    uint8_t& s = r[0x0A + n];
                    if (s & 0x20) s |= 0x10; else s |= 0x20;                        // asking; or again before it was seen to
                    irqDirty = true;
                    if (!(mode & 0x80)) { c.run = false; c.count = 0; break; }
                }
            }
        }
        patterns();
    }

    // Interrupts, in the chip's order: counter 3, port A, counter 2, port B, counter 1.
    int source() const {
        if (!(r[0] & 0x80)) return -1;
        static const uint8_t ORDER[5] = { 0x0C, 0x08, 0x0B, 0x09, 0x0A };
        for (int i = 0; i < 5; i++) {
            uint8_t s = r[ORDER[i]];
            if (s & 0x80) return -1;                    // being served: nothing below it
            if ((s & 0x60) == 0x60 && on(ORDER[i])) return i;
        }
        return -1;
    }
    bool serving() const { for (int i = 0x08; i <= 0x0C; i++) if (r[i] & 0x80) return true; return false; }
    uint8_t acknowledge() {
        int s = source();
        if (s < 0) return 0xFF;
        static const uint8_t ORDER[5] = { 0x0C, 0x08, 0x0B, 0x09, 0x0A };
        uint8_t v = vector(s);
        r[ORDER[s]] |= 0x80;
        irqDirty = true;
        return v;
    }
    bool irqDirty = true;

    void io(StateIO& s) { s.arr(r); for (auto& c : ct) { s.v(c.count); s.v(c.acc); s.v(c.run); s.v(c.out); s.v(c.half); } s.v(matchA); s.v(matchB); s.v(inA); s.v(inB); s.v(inC); irqDirty = true; }

    // Look at the pins again (after changing them).
    void patterns() { match(0x08, 0x20, inA, matchA); match(0x09, 0x28, inB, matchB); }

private:
    struct Counter { uint16_t count = 0; int32_t acc = 0; bool run = false, out = false, half = false; };
    uint8_t r[0x40] = { 1 };
    Counter ct[3];
    bool matchA = false, matchB = false;

    static uint8_t pins(uint8_t data, uint8_t dir, uint8_t polarity, uint8_t in) { return uint8_t(((data ^ polarity) & ~dir) | (in & dir)); }
    uint16_t constant(int n) const { return uint16_t(r[0x16 + n * 2] << 8 | r[0x17 + n * 2]); }
    bool enabled(int n) const { return r[1] & (n == 0 ? 0x40 : n == 1 ? 0x20 : 0x10); }
    bool on(int cs) const { return cs == 0x08 ? r[1] & 4 : cs == 0x09 ? r[1] & 0x80 : enabled(cs - 0x0A); }
    uint8_t vector(int s) const {
        if (s == 1) return r[2];
        if (s == 3) return r[3];
        uint8_t v = r[4];
        if (r[0] & 4) v = uint8_t((v & ~6) | (s == 0 ? 0 : s == 2 ? 2 : 4));
        return v;
    }
    void command(int a, uint8_t v) {
        uint8_t& s = r[a];
        switch (v >> 5) {
        case 1: s &= uint8_t(~0xB0); break;             // clear the request and the service bit
        case 2: s |= 0x80; break;
        case 3: s &= uint8_t(~0x80); break;
        case 4: s |= 0x20; break;
        case 5: s &= uint8_t(~0x30); break;
        case 6: s |= 0x40; break;
        case 7: s &= uint8_t(~0x40); break;
        }
    }
    void match(int cs, int port, uint8_t in, bool& was) {
        uint8_t mode = r[port];
        if (!(mode & 6) || !on(cs)) { was = false; return; }
        uint8_t mask = uint8_t(r[port + 7] & ~r[port + 6]);        // bits looked at for their level
        uint8_t same = uint8_t(~((in ^ r[port + 2]) ^ r[port + 5]) & mask);
        bool now = (mode & 6) == 2 ? mask && same == mask : same != 0;     // and; or
        if (now && !was) { r[cs] |= 0x20; irqDirty = true; }
        was = now;
    }
};
