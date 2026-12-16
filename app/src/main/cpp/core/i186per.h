// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Intel 80186's own peripherals (master mode): the interrupt controller
// (timers, two DMA channels, INT0-INT3 with cascade mode), the three timers
// (counting at a quarter of the CPU clock; timer 2 can prescale the others),
// and the two DMA channels. The register block sits at FF00h in I/O space
// unless the relocation register moves it. Chip selects are accepted and
// ignored. Behaviour follows Intel's 80186 data sheet and MAME's i186 core
// (BSD-3-Clause), read for reference.
#pragma once
#include <cstdint>
#include <functional>

struct I186Per {
    // ---- wiring the machine provides
    std::function<uint8_t(uint32_t)> memRead;
    std::function<void(uint32_t, uint8_t)> memWrite;
    std::function<uint8_t(uint16_t)> ioRead;
    std::function<void(uint16_t, uint8_t)> ioWrite;
    // INTA to a cascaded controller on INT0 or INT1: its vector.
    std::function<uint8_t(int)> slaveAck;

    uint16_t reloc = 0x20FF;
    bool inPcb(uint16_t port) const { return !(reloc & 0x1000) && (port & 0xFF00) == uint16_t((reloc & 0xFF) << 8); }

    // ---------------------------------------------------------------- interrupts
    struct Intr {
        uint16_t vector = 0, pollStatus = 0;
        uint8_t timer = 0x0F, dma[2] = {0x0F, 0x0F}, ext[4] = {0x0F, 0x0F, 0x0F, 0x0F};
        uint8_t priorityMask = 7, inService = 0, request = 0, status = 0, extState = 0;
        uint16_t ackMask = 0;
        bool pending = false;
    } in;

    void update() {
        for (int pri = 0; pri <= in.priorityMask; pri++) {
            if ((in.timer & 0x0F) == pri) {
                if (in.inService & 0x01) { in.pending = false; return; }
                if (in.status & 7) {
                    int v = (in.status & 1) ? 0x08 : (in.status & 2) ? 0x12 : 0x13;
                    raise(uint16_t(v), 0x01); return;
                }
            }
            for (int d = 0; d < 2; d++) {
                if ((in.dma[d] & 0x0F) != pri) continue;
                int irq = 0x04 << d;
                if (in.inService & irq) { in.pending = false; return; }
                if (in.request & irq) { raise(uint16_t(0x0A + d), uint16_t(irq)); return; }
            }
            for (int e = 0; e < 4; e++) {
                if ((in.ext[e] & 0x0F) != pri) continue;
                int irq = 0x10 << e;
                bool sfnm = in.ext[e] & 0x40;
                if ((in.inService & irq) && !sfnm) { in.pending = false; return; }
                if (in.request & irq) {
                    if (e >= 2 && (in.ext[e - 2] & 0x20)) { in.request &= uint8_t(~irq); continue; }
                    raise(uint16_t(0x0C + e), uint16_t(irq)); return;
                }
                if ((in.inService & irq) && sfnm) { in.pending = false; return; }
            }
        }
        in.pending = false;
    }
    void raise(uint16_t vec, uint16_t mask) { in.pollStatus = uint16_t(0x8000 | vec); in.ackMask = mask; in.pending = true; }

    bool intr() const { return in.pending; }
    uint8_t inta() {
        if (!in.pending) return 0x0F;
        // level-triggered external requests stay; the rest are taken
        uint8_t m = uint8_t(in.ackMask);
        bool level = false;
        for (int e = 0; e < 4; e++) if ((m & (0x10 << e)) && (in.ext[e] & 0x10)) level = true;
        if (!level) in.request &= uint8_t(~m);
        in.inService |= m;
        uint8_t vec;
        if (m == 0x01) {
            switch (in.pollStatus & 0x1F) {
                case 0x08: in.status &= ~0x01; break;
                case 0x12: in.status &= ~0x02; break;
                case 0x13: in.status &= ~0x04; break;
            }
        }
        switch (in.pollStatus & 0x1F) {
            case 0x0C: vec = (in.ext[0] & 0x20) && slaveAck ? slaveAck(0) : 0x0C; break;
            case 0x0D: vec = (in.ext[1] & 0x20) && slaveAck ? slaveAck(1) : 0x0D; break;
            default: vec = uint8_t(in.pollStatus & 0x1F); break;
        }
        in.ackMask = 0;
        in.pollStatus &= 0x7FFF;
        update();
        return vec;
    }
    void eoi(uint16_t d) {
        if (!(d & 0x8000)) {
            switch (d & 0x1F) {
                case 0x08: case 0x12: case 0x13: in.inService &= ~0x01; break;
                case 0x0A: in.inService &= ~0x04; break;
                case 0x0B: in.inService &= ~0x08; break;
                case 0x0C: in.inService &= ~0x10; break;
                case 0x0D: in.inService &= ~0x20; break;
                case 0x0E: in.inService &= ~0x40; break;
                case 0x0F: in.inService &= ~0x80; break;
            }
        } else {
            bool done = false;
            for (int pri = 0; pri <= 7 && !done; pri++) {
                if ((in.timer & 7) == pri && (in.inService & 1)) { in.inService &= ~1; done = true; }
                for (int d2 = 0; d2 < 2 && !done; d2++)
                    if ((in.dma[d2] & 7) == pri && (in.inService & (4 << d2))) { in.inService &= uint8_t(~(4 << d2)); done = true; }
                for (int e = 0; e < 4 && !done; e++)
                    if ((in.ext[e] & 7) == pri && (in.inService & (0x10 << e))) { in.inService &= uint8_t(~(0x10 << e)); done = true; }
            }
        }
        update();
    }
    // An external interrupt pin (INT0-INT3).
    void extInt(int n, bool on) {
        if (bool(in.extState & (1 << n)) == on) return;
        if (on) { in.request |= uint8_t(0x10 << n); in.extState |= uint8_t(1 << n); }
        else { in.request &= uint8_t(~(0x10 << n)); in.extState &= uint8_t(~(1 << n)); }
        update();
    }

    // ---------------------------------------------------------------- timers
    struct Timer { uint16_t count = 0, maxA = 0, maxB = 0, control = 0; int sub = 0; } tm[3];

    void timerElapsed(int w) {
        Timer& t = tm[w];
        t.control |= 0x0020;
        if (t.control & 0x2000) { in.status |= uint8_t(1 << w); update(); }
        if (w == 2) {
            for (int d = 0; d < 2; d++) if ((dma[d].control & 0x0012) == 0x0012) dmaStep(d);
            if ((tm[0].control & 0x800C) == 0x8008) incTimer(0);
            if ((tm[1].control & 0x800C) == 0x8008) incTimer(1);
        }
        if ((t.control & 1) || ((t.control & 2) && !(t.control & 0x1000))) {
            if ((t.control & 2) && !(t.control & 0x1000)) t.control |= 0x1000;
            else t.control &= ~0x1000;
        } else t.control &= ~0x9000;
        t.count = 0;
    }
    void incTimer(int w) {
        Timer& t = tm[w];
        t.count++;
        uint16_t max = ((t.control & 2) && (t.control & 0x1000)) ? t.maxB : t.maxA;
        if (t.count == max || (max == 0 && t.count == 0)) timerElapsed(w);
    }
    // CPU cycles go by.
    void tick(int cycles) {
        for (int w = 0; w < 3; w++) {
            Timer& t = tm[w];
            if (!(t.control & 0x8000) || (t.control & 0x0004)) continue;
            if (w != 2 && (t.control & 0x0008)) continue;      // prescaled by timer 2
            t.sub += cycles;
            while (t.sub >= 4) {
                // count straight to the next event
                uint16_t max = ((t.control & 2) && (t.control & 0x1000)) ? t.maxB : t.maxA;
                int left = int((max ? max : 0x10000) - t.count);
                if (left <= 0) left += 0x10000;
                int ticks = t.sub / 4;
                if (ticks < left) { t.count = uint16_t(t.count + ticks); t.sub -= ticks * 4; break; }
                t.sub -= left * 4;
                t.count = uint16_t(t.count + left - 1);
                incTimer(w);
                if (!(t.control & 0x8000)) { t.sub = 0; break; }
            }
        }
    }
    // Output cycles per CPU cycle of timer 0 or 1 (for clocking a serial chip).
    double outRate(int w) const {
        const Timer& t = tm[w];
        if (!(t.control & 0x8000)) return 0;
        double a = t.maxA ? t.maxA : 65536, b = t.maxB ? t.maxB : 65536;
        double period = (t.control & 2) ? a + b : a;
        if (t.control & 0x0008) {
            const Timer& p = tm[2];
            period *= p.maxA ? p.maxA : 65536;
        }
        return 1.0 / (4.0 * period);
    }
    void timerWrite(int w, int reg, uint16_t v) {
        Timer& t = tm[w];
        switch (reg) {
            case 0: t.count = v; break;
            case 1: t.maxA = v; break;
            case 2: t.maxB = v; break;
            case 3: {
                uint16_t res = w == 2 ? 0x1FDE : 0x1FC0;
                uint16_t nc = uint16_t((v & ~res) | (t.control & res));
                if (!(nc & 0x4000)) nc = uint16_t((nc & ~0x8000) | (t.control & 0x8000));
                nc &= ~0x4000;
                if (!(nc & 2)) nc &= ~0x1000;
                t.control = nc;
                break;
            }
        }
    }

    // ---------------------------------------------------------------- DMA
    struct Dma { uint32_t src = 0, dst = 0; uint16_t count = 0, control = 0; bool drq = false; } dma[2];

    void dmaStep(int w) {
        Dma& d = dma[w];
        if (!(d.control & 0x0002)) return;
        int n = (d.control & 1) ? 2 : 1;
        for (int i = 0; i < n; i++) {
            uint8_t b = (d.control & 0x1000) ? memRead(uint32_t(d.src + i) & 0xFFFFF) : ioRead(uint16_t(d.src + i));
            if (d.control & 0x8000) memWrite(uint32_t(d.dst + i) & 0xFFFFF, b);
            else ioWrite(uint16_t(d.dst + i), b);
        }
        switch (d.control & 0x6000) { case 0x4000: d.dst -= n; break; case 0x2000: d.dst += n; break; }
        switch (d.control & 0x0C00) { case 0x0800: d.src -= n; break; case 0x0400: d.src += n; break; }
        d.count--;
        if (((d.control & 0x0200) || !(d.control & 0x00C0)) && d.count == 0) d.control &= ~0x0002;
        if ((d.control & 0x0100) && d.count == 0) { in.request |= uint8_t(4 << w); update(); }
    }
    // DRQ from a device: synchronized transfers run while it's held.
    void setDrq(int w, bool on) { dma[w].drq = on; }
    // Runs any transfer a held DRQ asks for (call between instructions).
    bool runDma() {
        bool any = false;
        for (int w = 0; w < 2; w++) {
            Dma& d = dma[w];
            if (!(d.control & 0x0002) || (d.control & 0x0010)) continue;
            if ((d.control & 0x00C0) == 0) { while (d.control & 0x0002) dmaStep(w); any = true; continue; }
            if (d.drq) { dmaStep(w); any = true; }
        }
        return any;
    }

    // ---------------------------------------------------------------- registers
    uint16_t read(uint16_t port) {
        int o = (port & 0xFF) >> 1;
        switch (o) {
            case 0x10: return in.vector;
            case 0x12: { uint16_t p = in.pollStatus; if (p & 0x8000) inta(); return p; }
            case 0x13: return in.pollStatus;
            case 0x14: {
                uint16_t t = uint16_t((in.timer >> 3) & 1);
                t |= (in.dma[0] >> 1) & 0x04; t |= (in.dma[1] >> 0) & 0x08;
                for (int e = 0; e < 4; e++) t |= uint16_t(((in.ext[e] >> 3) & 1) << (4 + e));
                return t;
            }
            case 0x15: return in.priorityMask;
            case 0x16: return in.inService;
            case 0x17: return in.request;
            case 0x18: return in.status;
            case 0x19: return in.timer;
            case 0x1A: return in.dma[0];
            case 0x1B: return in.dma[1];
            case 0x1C: case 0x1D: case 0x1E: case 0x1F: return in.ext[o - 0x1C];
            case 0x28: case 0x2C: case 0x30: return tm[(o - 0x28) / 4].count;
            case 0x29: case 0x2D: case 0x31: return tm[(o - 0x28) / 4].maxA;
            case 0x2A: case 0x2E: return tm[(o - 0x28) / 4].maxB;
            case 0x2B: case 0x2F: case 0x33: return tm[(o - 0x28) / 4].control;
            case 0x60: case 0x68: return uint16_t(dma[(o - 0x60) / 8].src);
            case 0x61: case 0x69: return uint16_t(dma[(o - 0x60) / 8].src >> 16);
            case 0x62: case 0x6A: return uint16_t(dma[(o - 0x60) / 8].dst);
            case 0x63: case 0x6B: return uint16_t(dma[(o - 0x60) / 8].dst >> 16);
            case 0x64: case 0x6C: return dma[(o - 0x60) / 8].count;
            case 0x65: case 0x6D: return dma[(o - 0x60) / 8].control;
            case 0x7F: return reloc;
            default: return 0;
        }
    }
    void write(uint16_t port, uint16_t v) {
        int o = (port & 0xFF) >> 1;
        switch (o) {
            case 0x10: in.vector = v & 0xF8; break;
            case 0x11: eoi(v); break;
            case 0x14:
                in.timer = uint8_t((in.timer & ~0x08) | ((v << 3) & 0x08));
                in.dma[0] = uint8_t((in.dma[0] & ~0x08) | ((v << 1) & 0x08));
                in.dma[1] = uint8_t((in.dma[1] & ~0x08) | (v & 0x08));
                for (int e = 0; e < 4; e++) in.ext[e] = uint8_t((in.ext[e] & ~0x08) | (((v >> (4 + e)) & 1) << 3));
                update(); break;
            case 0x15: in.priorityMask = v & 7; update(); break;
            case 0x16: in.inService = uint8_t(v); update(); break;
            case 0x17: in.request = uint8_t((in.request & ~0x0C) | (v & 0x0C)); update(); break;
            case 0x18: in.status = uint8_t((in.status & ~0x07) | (v & 0x07)); update(); break;
            case 0x19: in.timer = v & 0x0F; update(); break;
            case 0x1A: in.dma[0] = v & 0x0F; update(); break;
            case 0x1B: in.dma[1] = v & 0x0F; update(); break;
            case 0x1C: case 0x1D: in.ext[o - 0x1C] = v & 0x7F; update(); break;
            case 0x1E: case 0x1F: in.ext[o - 0x1C] = v & 0x1F; update(); break;
            case 0x28: case 0x2C: case 0x30: timerWrite((o - 0x28) / 4, 0, v); break;
            case 0x29: case 0x2D: case 0x31: timerWrite((o - 0x28) / 4, 1, v); break;
            case 0x2A: case 0x2E: timerWrite((o - 0x28) / 4, 2, v); break;
            case 0x2B: case 0x2F: case 0x33: timerWrite((o - 0x28) / 4, 3, v); break;
            case 0x60: case 0x68: { Dma& d = dma[(o - 0x60) / 8]; d.src = (d.src & 0xF0000) | v; break; }
            case 0x61: case 0x69: { Dma& d = dma[(o - 0x60) / 8]; d.src = (d.src & 0xFFFF) | (uint32_t(v & 0x0F) << 16); break; }
            case 0x62: case 0x6A: { Dma& d = dma[(o - 0x60) / 8]; d.dst = (d.dst & 0xF0000) | v; break; }
            case 0x63: case 0x6B: { Dma& d = dma[(o - 0x60) / 8]; d.dst = (d.dst & 0xFFFF) | (uint32_t(v & 0x0F) << 16); break; }
            case 0x64: case 0x6C: dma[(o - 0x60) / 8].count = v; break;
            case 0x65: case 0x6D: {
                Dma& d = dma[(o - 0x60) / 8];
                uint16_t nc = v;
                if (!(nc & 0x0004)) nc = uint16_t((nc & ~0x0002) | (d.control & 0x0002));
                nc &= ~0x0004;
                d.control = nc;
                break;
            }
            case 0x7F: reloc = v; break;
            default: break;
        }
    }
    void reset() {
        in = Intr();
        for (auto& t : tm) t = Timer();
        for (auto& d : dma) d = Dma();
        reloc = 0x20FF;
    }
};
