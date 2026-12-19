// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Zilog Z80 CTC (counter/timer) and Z80 SIO (two serial channels, handled a
// character at a time), with the interrupt daisy chain: each interrupt
// source is pending until it's taken, then in service until RETI, and while
// a source is in service nothing below it in the chain can interrupt.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>

// One interrupt source's place in the chain.
struct Z80IntSource {
    bool pend = false, service = false;
};

// ---------------------------------------------------------------- CTC

struct Z80Ctc {
    struct Ch {
        uint8_t ctrl = 0x03, tc = 0;
        int count = 256;
        bool waitTc = false, running = false;
        double pre = 0;              // system clocks towards the next count (timer mode)
        double ext = 0;              // trigger pulses towards the next count (a clock on CLK/TRG)
        Z80IntSource irq;
    } ch[4];
    uint8_t vector = 0;
    // A clock wired to CLK/TRG: pulses per CPU cycle (0 = none).
    double extRate[4] = {0, 0, 0, 0};
    // Called on each zero count (ZC/TO), if set.
    std::function<void(int)> zc;

    void reset() {
        for (auto& c : ch) { c.ctrl = 0x03; c.tc = 0; c.count = 256; c.waitTc = c.running = false; c.pre = c.ext = 0; c.irq = {}; }
    }
    uint8_t read(int c) const { return uint8_t(ch[c & 3].count); }
    void write(int c, uint8_t v) {
        Ch& k = ch[c & 3];
        if (k.waitTc) {
            k.tc = v; k.waitTc = false;
            k.count = v ? v : 256;
            k.running = true; k.pre = 0;
            return;
        }
        if (v & 1) {
            k.ctrl = v;
            if (v & 2) { k.running = false; }
            if (v & 4) k.waitTc = true;
            if (!(v & 0x80)) k.irq.pend = false;
            return;
        }
        if ((c & 3) == 0) vector = v & 0xF8;
    }
    // Counts; reload at zero.
    void dec(int c, long n) {
        Ch& k = ch[c];
        if (n <= 0 || !k.running) return;
        int period = k.tc ? k.tc : 256;
        if (n < k.count) { k.count -= int(n); return; }
        n -= k.count;
        long wraps = 1 + n / period;
        k.count = period - int(n % period);
        if (k.ctrl & 0x80) k.irq.pend = true;
        if (zc) for (long w = 0; w < wraps && w < 4; w++) zc(c);
    }
    // A pulse on CLK/TRG (counter mode counts it).
    void trigger(int c) {
        Ch& k = ch[c & 3];
        if (k.running && (k.ctrl & 0x40)) dec(c & 3, 1);
    }
    void tick(int cycles) {
        for (int c = 0; c < 4; c++) {
            Ch& k = ch[c];
            if (!k.running) continue;
            if (k.ctrl & 0x40) {
                if (extRate[c] <= 0) continue;
                k.ext += cycles * extRate[c];
                long n = long(k.ext);
                k.ext -= double(n);
                dec(c, n);
            } else {
                k.pre += cycles;
                int div = (k.ctrl & 0x20) ? 256 : 16;
                long n = long(k.pre / div);
                k.pre -= double(n) * div;
                dec(c, n);
            }
        }
    }
    // Zero counts per CPU cycle of a channel (for baud rates).
    double zcRate(int c) const {
        const Ch& k = ch[c];
        int period = k.tc ? k.tc : 256;
        if (k.ctrl & 0x40) return extRate[c] / period;
        return 1.0 / (period * ((k.ctrl & 0x20) ? 256 : 16));
    }
    // daisy chain: the source that would interrupt (-1 none); blocked when one is in service
    int requesting(bool& blocked) const {
        for (int c = 0; c < 4; c++) {
            if (ch[c].irq.service) { blocked = true; return -1; }
            if (ch[c].irq.pend) return c;
        }
        return -1;
    }
    uint8_t acknowledge(int c) { ch[c].irq.pend = false; ch[c].irq.service = true; return uint8_t(vector | (c << 1)); }
    bool reti() { for (auto& k : ch) if (k.irq.service) { k.irq.service = false; return true; } return false; }
};

// ---------------------------------------------------------------- SIO

struct Z80Sio {
    struct Ch {
        uint8_t wr[8] = {};
        uint8_t ptr = 0;
        std::deque<uint8_t> rx;
        bool overrun = false;
        bool txFull = false, shifting = false;
        uint8_t txBuf = 0, shiftByte = 0;
        double txLeft = 0;           // CPU cycles until the shifting character is out
        bool firstRx = false;
        bool dcd = true, cts = true;       // inputs (true = asserted; an unconnected pin reads asserted)
        bool extLatched = false;
        Z80IntSource rxIrq, txIrq, extIrq;
    } ch[2];
    // A character sent on a channel (at the end of its last stop bit).
    std::function<void(int ch, uint8_t)> send;
    // RTS (WR5 bit 1) or DTR (WR5 bit 7) changed: ch, rts, dtr (true = asserted).
    std::function<void(int ch, bool rts, bool dtr)> lines;
    // The channel's bit clock in pulses per CPU cycle (from a CTC or a fixed clock).
    std::function<double(int ch)> clock;

    void resetChannel(int c) {
        Ch& k = ch[c];
        bool d = k.dcd, s = k.cts;
        uint8_t vec = k.wr[2];          // a channel reset leaves the interrupt vector alone
        k = Ch();
        k.dcd = d; k.cts = s; k.wr[2] = vec;
        if (lines) lines(c, false, false);
    }
    void reset() { resetChannel(0); resetChannel(1); }

    bool rts(int c) const { return ch[c].wr[5] & 0x02; }
    bool dtr(int c) const { return ch[c].wr[5] & 0x80; }

    // CPU cycles for one character at the channel's present settings.
    double charCycles(int c) const {
        const Ch& k = ch[c];
        double clk = clock ? clock(c) : 0;
        if (clk <= 0) return 400;
        static const int mult[4] = {1, 16, 32, 64};
        int bits = 1 + 5 + ((k.wr[5] >> 5) & 3);
        if (((k.wr[5] >> 5) & 3) == 1) bits = 1 + 7;
        else if (((k.wr[5] >> 5) & 3) == 2) bits = 1 + 6;
        else if (((k.wr[5] >> 5) & 3) == 3) bits = 1 + 8;
        else bits = 1 + 5;
        if (k.wr[4] & 1) bits++;
        int stop = (k.wr[4] >> 2) & 3;
        bits += stop == 3 ? 2 : 1;
        return bits * mult[(k.wr[4] >> 6) & 3] / clk;
    }
    bool txAllowed(int c) const {
        const Ch& k = ch[c];
        return (k.wr[5] & 0x08) && (!(k.wr[3] & 0x20) || k.cts);
    }
    void startShift(int c) {
        Ch& k = ch[c];
        if (k.shifting || !k.txFull || !txAllowed(c)) return;
        k.shiftByte = k.txBuf; k.txFull = false; k.shifting = true;
        k.txLeft = charCycles(c);
        if (k.wr[1] & 0x02) k.txIrq.pend = true;    // the buffer is empty again
    }
    void tick(int cycles) {
        for (int c = 0; c < 2; c++) {
            Ch& k = ch[c];
            if (!k.shifting) { startShift(c); continue; }
            k.txLeft -= cycles;
            if (k.txLeft > 0) continue;
            k.shifting = false;
            if (send) send(c, k.shiftByte);
            startShift(c);
        }
    }

    uint8_t rr0(int c) const {
        const Ch& k = ch[c];
        uint8_t v = 0;
        if (!k.rx.empty()) v |= 0x01;
        if (!k.txFull) v |= 0x04;
        if (k.dcd) v |= 0x08;
        if (k.cts) v |= 0x20;
        if (c == 0 && current() >= 0) v |= 0x02;    // channel A: an interrupt is pending
        return v;
    }
    // The source a handler is (or is about to be) dealing with: in service, else pending.
    int current() const {
        for (int i = 0; i < 6; i++) if (csrc(i)->service) return i;
        for (int i = 0; i < 6; i++) if (csrc(i)->pend) return i;
        return -1;
    }
    uint8_t read(int c, bool ctrl) {
        Ch& k = ch[c & 1];
        if (!ctrl) {
            uint8_t v = 0;
            if (!k.rx.empty()) { v = k.rx.front(); k.rx.pop_front(); }
            if (k.rx.empty()) k.rxIrq.pend = false;
            return v;
        }
        int r = k.ptr; k.ptr = 0;
        switch (r) {
            case 0: return rr0(c & 1);
            case 1: return uint8_t((k.shifting || k.txFull ? 0 : 0x01) | (k.overrun ? 0x20 : 0));
            case 2: return (c & 1) ? vectorFor(current()) : ch[1].wr[2];
            default: return 0;
        }
    }
    void write(int c, bool ctrl, uint8_t v) {
        Ch& k = ch[c & 1];
        if (!ctrl) {
            k.txBuf = v; k.txFull = true;
            k.txIrq.pend = false;
            startShift(c & 1);
            return;
        }
        int r = k.ptr; k.ptr = 0;
        if (r == 0) {
            k.ptr = v & 7;
            switch ((v >> 3) & 7) {
                case 2: k.extIrq.pend = false; break;
                case 3: resetChannel(c & 1); return;
                case 4: k.firstRx = true; break;
                case 5: k.txIrq.pend = false; break;
                case 6: k.overrun = false; break;
                case 7: reti(); break;
                default: break;
            }
            return;
        }
        uint8_t old5 = k.wr[5];
        k.wr[r] = v;
        if (r == 2) ch[1].wr[2] = v;
        if (r == 5 && ((old5 ^ v) & 0x82) && lines) lines(c & 1, v & 0x02, v & 0x80);
        if (r == 5 || r == 3) startShift(c & 1);
    }

    // A character arriving on a channel.
    void receive(int c, uint8_t b) {
        Ch& k = ch[c];
        if (!(k.wr[3] & 0x01)) return;
        if ((k.wr[3] & 0x20) && !k.dcd) return;
        if (k.rx.size() >= 3) { k.overrun = true; k.rx.pop_back(); }
        k.rx.push_back(b);
        int mode = (k.wr[1] >> 3) & 3;
        if (mode == 1) { if (k.firstRx) { k.rxIrq.pend = true; k.firstRx = false; } }
        else if (mode >= 2) k.rxIrq.pend = true;
    }
    void setDcd(int c, bool on) {
        Ch& k = ch[c];
        if (k.dcd == on) return;
        k.dcd = on;
        if (k.wr[1] & 0x01) k.extIrq.pend = true;
    }
    void setCts(int c, bool on) {
        Ch& k = ch[c];
        if (k.cts == on) return;
        k.cts = on;
        if (k.wr[1] & 0x01) k.extIrq.pend = true;
        startShift(c);
    }

    // daisy chain, highest first: A receive, A transmit, A external, then B's
    const Z80IntSource* csrc(int i) const {
        const Ch& k = ch[i / 3];
        return i % 3 == 0 ? &k.rxIrq : i % 3 == 1 ? &k.txIrq : &k.extIrq;
    }
    Z80IntSource* src(int i) {
        Ch& k = ch[i / 3];
        return i % 3 == 0 ? &k.rxIrq : i % 3 == 1 ? &k.txIrq : &k.extIrq;
    }
    int requesting(bool& blocked) {
        for (int i = 0; i < 6; i++) {
            Z80IntSource* s = src(i);
            if (s->service) { blocked = true; return -1; }
            if (s->pend) return i;
        }
        return -1;
    }
    uint8_t vectorFor(int i) const {
        uint8_t v = ch[1].wr[2];
        if (!(ch[1].wr[1] & 0x04)) return v;
        // status affects vector: bits 3-1
        static const uint8_t code[6] = {6, 4, 5, 2, 0, 1};
        uint8_t m = i < 0 ? 3 : code[i];
        return uint8_t((v & 0xF1) | (m << 1));
    }
    uint8_t acknowledge(int i) {
        Z80IntSource* s = src(i);
        s->service = true;
        // a transmit or external interrupt is taken; a receive one stays until the character is read
        if (i % 3 != 0) s->pend = false;
        return vectorFor(i);
    }
    bool reti() { for (int i = 0; i < 6; i++) { Z80IntSource* s = src(i); if (s->service) { s->service = false; return true; } } return false; }
};
