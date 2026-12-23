// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// AT chipset parts for the 486 PC: 8259A interrupt controllers, 8254 timer,
// MC146818 real-time clock with CMOS RAM, and the two 8237 DMA controllers.
#pragma once
#include "core/hosttime.h"
#include <cstdint>
#include <cstring>
#include <ctime>
#include <functional>
#include <algorithm>
#include <cmath>

// ---------------------------------------------------------------- 8259A

struct Pic8259 {
    uint8_t irr = 0, isr = 0, imr = 0xFF, base = 8;
    uint8_t lines = 0;           // input levels, for edge detection
    uint8_t elcr = 0;            // level-triggered inputs (PIIX ELCR)
    uint8_t icwStep = 0;
    bool icw4 = false, single = false, autoEoi = false, readIsr = false, poll = false, specialMask = false;
    int lowest = 7;              // lowest-priority input (rotation)

    void reset() { irr = isr = 0; imr = 0xFF; icwStep = 0; readIsr = false; poll = false; lowest = 7; specialMask = false; autoEoi = false; }

    void setLine(int n, bool level) {
        uint8_t b = uint8_t(1u << n);
        if (level) {
            if (!(lines & b) || (elcr & b)) irr |= b;
            lines |= b;
        } else {
            lines &= ~b;
            if (elcr & b) irr &= ~b;
        }
    }
    int highest(uint8_t bits) const {
        for (int i = 1; i <= 8; i++) { int n = (lowest + i) & 7; if (bits & (1 << n)) return n; }
        return -1;
    }
    // The input that would interrupt now, or -1.
    int pending() const {
        uint8_t req = irr & ~imr;
        if (!req) return -1;
        if (specialMask) return highest(uint8_t(req & ~isr));       // anything not itself in service
        int r = highest(req);
        int s = highest(isr);
        if (s >= 0) {
            // Only higher priority than the one in service.
            for (int i = 1; i <= 8; i++) { int n = (lowest + i) & 7; if (n == r) return r; if (n == s) return -1; }
        }
        return r;
    }
    // Acknowledge: returns the input number, moves it to in-service.
    int ack() {
        int r = pending();
        if (r < 0) return 7;   // spurious
        uint8_t b = uint8_t(1u << r);
        if (!(elcr & b)) irr &= ~b;
        if (!autoEoi) isr |= b;
        return r;
    }
    void eoi(int n) { if (n >= 0) isr &= ~(1u << n); }
    void write(int a0, uint8_t v) {
        if (!a0) {
            if (v & 0x10) {           // ICW1
                icwStep = 1; icw4 = v & 1; single = v & 2;
                imr = 0; isr = 0; irr &= elcr; lines &= elcr;
                readIsr = false; specialMask = false; lowest = 7; autoEoi = false;
                return;
            }
            if (v & 0x08) {           // OCW3
                if (v & 2) readIsr = v & 1;
                poll = (v & 4) != 0;
                if (v & 0x40) specialMask = (v & 0x20) != 0;
                return;
            }
            int cmd = v >> 5;         // OCW2
            switch (cmd) {
            case 1: { int s = highest(isr); eoi(s); break; }
            case 3: eoi(v & 7); break;
            case 5: { int s = highest(isr); if (s >= 0) { eoi(s); lowest = s; } break; }
            case 7: eoi(v & 7); lowest = v & 7; break;
            case 6: lowest = v & 7; break;
            default: break;
            }
            return;
        }
        switch (icwStep) {
        case 1: base = v & 0xF8; icwStep = single ? (icw4 ? 3 : 0) : 2; return;
        case 2: icwStep = icw4 ? 3 : 0; return;
        case 3: autoEoi = (v & 2) != 0; icwStep = 0; return;
        default: imr = v; return;
        }
    }
    uint8_t read(int a0) {
        if (poll) {
            poll = false;
            int r = pending();
            if (r < 0) return 0;
            ack();
            return uint8_t(0x80 | r);
        }
        if (a0) return imr;
        return readIsr ? isr : irr;
    }
};

// ---------------------------------------------------------------- 8254

struct Pit8254 {
    static constexpr double HZ = 1193181.666;
    struct Ch {
        uint32_t reload = 0x10000;   // 1..65536
        uint64_t start = 0;          // tick the count was loaded
        uint8_t mode = 3, rw = 3;
        bool bcd = false;
        bool gate = true;
        bool running = false;        // a count has been loaded (and the gate allows)
        bool writeHigh = false, readHigh = false;
        bool latched = false; uint16_t latch = 0;
        bool statusLatched = false; uint8_t status = 0;
        uint16_t pendLow = 0;
        bool nullCount = true;
    } ch[3];

    void reset() { for (auto& c : ch) c = Ch(); ch[2].gate = false; }

    uint16_t count(int i, uint64_t now) const {
        const Ch& c = ch[i];
        if (!c.running) return uint16_t(c.reload);
        uint64_t e = now >= c.start ? now - c.start : 0;     // (the count starts on the tick after it's written)
        uint32_t n = c.reload;
        switch (c.mode) {
        case 2: return uint16_t(n - (e % n));
        case 3: {
            uint64_t p = e % n;
            uint32_t half = (n + 1) / 2;
            uint64_t q = p < half ? p : p - half;
            return uint16_t((n - 2 * q) & ~1u);
        }
        default: return uint16_t((n - e) & 0xFFFF);
        }
    }
    bool out(int i, uint64_t now) const {
        const Ch& c = ch[i];
        if (!c.running) return c.mode != 0;
        uint64_t e = now >= c.start ? now - c.start : 0;     // (the count starts on the tick after it's written)
        uint32_t n = c.reload;
        switch (c.mode) {
        case 0: case 1: return e >= n;
        case 2: return (e % n) != n - 1;
        case 3: return (e % n) < (n + 1) / 2;
        default: return e != n;
        }
    }
    // Rising edges of OUT in (t0, t1]: one per period for modes 2/3, once for 0.
    int edges(int i, uint64_t t0, uint64_t t1) const {
        const Ch& c = ch[i];
        if (!c.running || t1 <= t0) return 0;
        uint64_t n = c.reload;
        auto at = [&](uint64_t t) -> uint64_t { return t < c.start ? 0 : (t - c.start); };
        switch (c.mode) {
        case 2: case 3: return int(at(t1) / n - at(t0) / n);
        case 0: case 1: return (at(t0) < n && at(t1) >= n) ? 1 : 0;
        default: return (at(t0) < n + 1 && at(t1) >= n + 1) ? 1 : 0;
        }
    }
    // Ticks from now to the next rising edge (0 = none coming).
    uint64_t nextEdge(int i, uint64_t now) const {
        const Ch& c = ch[i];
        if (!c.running) return 0;
        uint64_t n = c.reload, e = now >= c.start ? now - c.start : 0;
        switch (c.mode) {
        case 2: case 3: return n - (e % n);
        case 0: case 1: return e < n ? n - e : 0;
        default: return e < n + 1 ? n + 1 - e : 0;
        }
    }

    void write(int port, uint8_t v, uint64_t now) {
        if (port == 3) {
            int sc = v >> 6;
            if (sc == 3) {           // read-back
                for (int i = 0; i < 3; i++) {
                    if (!(v & (2 << i))) continue;
                    if (!(v & 0x20)) { ch[i].latched = true; ch[i].latch = count(i, now); ch[i].readHigh = false; }
                    if (!(v & 0x10)) {
                        ch[i].statusLatched = true;
                        ch[i].status = uint8_t((out(i, now) ? 0x80 : 0) | (ch[i].nullCount ? 0x40 : 0) | (ch[i].rw << 4) | (ch[i].mode << 1) | ch[i].bcd);
                    }
                }
                return;
            }
            Ch& c = ch[sc];
            int rw = (v >> 4) & 3;
            if (!rw) { if (!c.latched) { c.latched = true; c.latch = count(sc, now); c.readHigh = false; } return; }
            c.rw = uint8_t(rw); c.mode = (v >> 1) & 7; if (c.mode > 5) c.mode -= 4; c.bcd = v & 1;
            c.writeHigh = false; c.readHigh = false; c.running = false; c.nullCount = true; c.latched = false;
            return;
        }
        Ch& c = ch[port];
        auto load = [&](uint16_t val) {
            c.reload = val ? val : 0x10000;
            if (c.bcd && val == 0) c.reload = 10000;
            c.start = now + 1;
            c.running = c.gate || port != 2 || true;
            c.nullCount = false;
        };
        switch (c.rw) {
        case 1: load(v); break;
        case 2: load(uint16_t(v << 8)); break;
        default:
            if (!c.writeHigh) { c.pendLow = v; c.writeHigh = true; if (c.mode == 0) c.running = false; }
            else { c.writeHigh = false; load(uint16_t(c.pendLow | (v << 8))); }
            break;
        }
    }
    uint8_t read(int port, uint64_t now) {
        Ch& c = ch[port];
        if (c.statusLatched) { c.statusLatched = false; return c.status; }
        uint16_t v = c.latched ? c.latch : count(port, now);
        switch (c.rw) {
        case 1: c.latched = false; return uint8_t(v);
        case 2: c.latched = false; return uint8_t(v >> 8);
        default:
            if (!c.readHigh) { c.readHigh = true; return uint8_t(v); }
            c.readHigh = false; c.latched = false; return uint8_t(v >> 8);
        }
    }
    void setGate(int i, bool g, uint64_t now) {
        Ch& c = ch[i];
        if (g && !c.gate) {
            // Rising gate restarts modes 1, 2, 3, 5.
            if (c.mode == 1 || c.mode == 2 || c.mode == 3 || c.mode == 5) c.start = now + 1;
            c.running = !c.nullCount;
        }
        c.gate = g;
    }
};

// ---------------------------------------------------------------- MC146818

struct Rtc146818 {
    uint8_t ram[128] = {};
    uint8_t index = 0;
    int64_t seconds = 0;            // emulated wall clock (seconds since epoch, local)
    double subSecond = 0;           // seconds into the current second
    double periodicAcc = 0;
    bool irqLine = false;

    void powerOn() {
        time_t t = time(nullptr);
        seconds = int64_t(t) + hostUtcOffset(t);
        ram[0x0A] = 0x26; ram[0x0B] = 0x02; ram[0x0C] = 0; ram[0x0D] = 0x80;
        updateTime();
    }
    uint8_t bcd(int v) const { return (ram[0x0B] & 4) ? uint8_t(v) : uint8_t(((v / 10) << 4) | (v % 10)); }
    int unbcd(uint8_t v) const { return (ram[0x0B] & 4) ? v : (v >> 4) * 10 + (v & 15); }
    void updateTime() {
        if (ram[0x0B] & 0x80) return;    // SET: frozen
        time_t t = time_t(seconds);
        struct tm g;
#ifdef _WIN32
        gmtime_s(&g, &t);
#else
        gmtime_r(&t, &g);
#endif
        ram[0] = bcd(g.tm_sec); ram[2] = bcd(g.tm_min);
        int h = g.tm_hour;
        if (ram[0x0B] & 2) ram[4] = bcd(h);
        else { int h12 = h % 12; if (!h12) h12 = 12; ram[4] = uint8_t(bcd(h12) | (h >= 12 ? 0x80 : 0)); }
        ram[6] = bcd(g.tm_wday + 1); ram[7] = bcd(g.tm_mday); ram[8] = bcd(g.tm_mon + 1);
        ram[9] = bcd(g.tm_year % 100); ram[0x32] = bcd(19 + g.tm_year / 100);
    }
    void readBackTime() {
        // The program set the clock: take its registers as the new time.
        struct tm g{};
        g.tm_sec = unbcd(ram[0]); g.tm_min = unbcd(ram[2]);
        int h = (ram[0x0B] & 2) ? unbcd(ram[4]) : (unbcd(ram[4] & 0x7F) % 12 + ((ram[4] & 0x80) ? 12 : 0));
        g.tm_hour = h; g.tm_mday = unbcd(ram[7]); g.tm_mon = unbcd(ram[8]) - 1;
        int century = unbcd(ram[0x32]); if (century < 19) century = 20;
        g.tm_year = (century - 19) * 100 + unbcd(ram[9]);
        seconds = int64_t(utcSeconds(g));
    }
    // Advance by dt seconds; returns true if the IRQ line rises.
    bool advance(double dt) {
        bool fire = false;
        int rate = ram[0x0A] & 15;
        if ((ram[0x0A] & 0x70) == 0x20) {
            if (rate) {
                double period = double(1 << (rate <= 2 ? rate + 6 : rate - 1)) / 32768.0;
                periodicAcc += dt;
                if (periodicAcc >= period) {
                    periodicAcc = std::fmod(periodicAcc, period);
                    ram[0x0C] |= 0x40;
                    if (ram[0x0B] & 0x40) fire = true;
                }
            }
            subSecond += dt;
            while (subSecond >= 1.0) {
                subSecond -= 1.0;
                if (!(ram[0x0B] & 0x80)) {
                    seconds++;
                    updateTime();
                    ram[0x0C] |= 0x10;
                    if (ram[0x0B] & 0x10) fire = true;
                    bool alarm = ((ram[1] & 0xC0) == 0xC0 || ram[1] == ram[0]) && ((ram[3] & 0xC0) == 0xC0 || ram[3] == ram[2])
                              && ((ram[5] & 0xC0) == 0xC0 || ram[5] == ram[4]);
                    if (alarm) { ram[0x0C] |= 0x20; if (ram[0x0B] & 0x20) fire = true; }
                }
            }
        }
        if (fire) ram[0x0C] |= 0x80;
        return fire;
    }
    uint8_t read(int port) {
        if (!(port & 1)) return 0xFF;
        int r = index & 0x7F;
        if (r == 0x0A) {
            // Update in progress for the last ~2 ms of each second.
            return uint8_t((ram[0x0A] & 0x7F) | (subSecond > 0.998 ? 0x80 : 0));
        }
        if (r == 0x0C) { uint8_t v = ram[0x0C]; ram[0x0C] = 0; irqLine = false; return v; }
        if (r == 0x0D) return 0x80;
        return ram[r];
    }
    void write(int port, uint8_t v) {
        if (!(port & 1)) { index = v; return; }
        int r = index & 0x7F;
        if (r == 0x0C || r == 0x0D) return;
        if (r == 0x0B) {
            bool wasSet = ram[0x0B] & 0x80;
            ram[0x0B] = v;
            if (wasSet && !(v & 0x80)) { readBackTime(); updateTime(); }
            return;
        }
        ram[r] = v;
        if (r <= 9 && !(ram[0x0B] & 0x80)) { readBackTime(); }
    }
};

// ---------------------------------------------------------------- 8237 x2

struct Dma8237 {
    struct Ch {
        uint16_t baseAddr = 0, baseCount = 0, addr = 0, count = 0;
        uint8_t mode = 0, page = 0;
    } ch[8];
    uint8_t mask[2] = { 0x0F, 0x0F };
    uint8_t status[2] = { 0, 0 };
    uint8_t request[2] = { 0, 0 };
    bool flip[2] = { false, false };
    uint8_t cmd[2] = { 0, 0 };
    uint8_t pageExtra[16] = {};       // unused page registers (scratch)
    uint8_t temp = 0;
    std::function<void(uint32_t, uint8_t*, uint32_t)> memRead;
    std::function<void(uint32_t, const uint8_t*, uint32_t)> memWrite;

    void reset() { for (auto& c : ch) c = Ch(); mask[0] = mask[1] = 0x0F; status[0] = status[1] = 0; flip[0] = flip[1] = false; cmd[0] = cmd[1] = request[0] = request[1] = 0; }

    bool masked(int c) const { return (mask[c >> 2] >> (c & 3)) & 1; }
    
    // Move up to n bytes between a device and memory; returns how many moved.
    // toMemory: the device writes (DMA "write" transfer). Stops at terminal count,
    // which tcHit then reports (the status register's bit stays until it's read).
    bool tcHit = false;
    int transfer(int c, uint8_t* buf, int n, bool toMemory) {
        tcHit = false;
        if (masked(c) || (cmd[c >> 2] & 4)) return 0;
        Ch& x = ch[c];
        const int unit = c >= 4 ? 2 : 1;
        const bool dec = (x.mode & 0x20) != 0;
        const bool verify = toMemory && !(x.mode & 0x0C);      // counts, but writes nothing
        int done = 0;
        while (done + unit <= n) {
            // As many units as follow each other in memory.
            uint32_t k = std::min<uint32_t>(uint32_t(n - done) / unit, uint32_t(x.count) + 1);
            k = dec ? 1 : std::min<uint32_t>(k, 0x10000u - x.addr);
            uint32_t pa = unit == 1 ? (uint32_t(x.page) << 16) | x.addr : (uint32_t(x.page & 0xFE) << 16) | (uint32_t(x.addr) << 1);
            if (!toMemory) memRead(pa, buf + done, k * unit);
            else if (!verify) memWrite(pa, buf + done, k * unit);
            done += int(k) * unit;
            x.addr = uint16_t(dec ? x.addr - 1 : x.addr + k);
            if (k <= x.count) { x.count = uint16_t(x.count - k); continue; }
            tcHit = true;
            status[c >> 2] |= uint8_t(1 << (c & 3));
            if (x.mode & 0x10) { x.addr = x.baseAddr; x.count = x.baseCount; }     // auto-initialise
            else { mask[c >> 2] |= uint8_t(1 << (c & 3)); x.count = 0xFFFF; break; }
        }
        return done;
    }
    // Bytes left before terminal count.
    uint32_t remaining(int c) const { return (uint32_t(ch[c].count) + 1) * (c >= 4 ? 2 : 1); }

    void write(int port, uint8_t v) {
        // port: 0x00-0x0F (ctrl 0) or 0xC0-0xDF (ctrl 1)
        int ctrl, reg;
        if (port < 0x10) { ctrl = 0; reg = port; }
        else { ctrl = 1; reg = (port - 0xC0) >> 1; }
        if (reg < 8) {
            int c = (reg >> 1) + ctrl * 4;
            Ch& x = ch[c];
            uint16_t& base = (reg & 1) ? x.baseCount : x.baseAddr;
            uint16_t& cur = (reg & 1) ? x.count : x.addr;
            if (!flip[ctrl]) base = uint16_t((base & 0xFF00) | v); else base = uint16_t((base & 0x00FF) | (v << 8));
            cur = base;
            flip[ctrl] = !flip[ctrl];
            return;
        }
        switch (reg) {
        case 8: cmd[ctrl] = v; break;
        case 9: request[ctrl] = uint8_t((request[ctrl] & ~(1 << (v & 3))) | ((v & 4) ? (1 << (v & 3)) : 0)); break;
        case 10: if (v & 4) mask[ctrl] |= uint8_t(1 << (v & 3)); else mask[ctrl] &= uint8_t(~(1 << (v & 3))); break;
        case 11: ch[(v & 3) + ctrl * 4].mode = v; break;
        case 12: flip[ctrl] = false; break;
        case 13: flip[ctrl] = false; status[ctrl] = 0; mask[ctrl] = 0x0F; request[ctrl] = 0; cmd[ctrl] = 0; break;
        case 14: mask[ctrl] = 0; break;
        case 15: mask[ctrl] = v & 0x0F; break;
        }
    }
    uint8_t read(int port) {
        int ctrl, reg;
        if (port < 0x10) { ctrl = 0; reg = port; }
        else { ctrl = 1; reg = (port - 0xC0) >> 1; }
        if (reg < 8) {
            int c = (reg >> 1) + ctrl * 4;
            uint16_t v = (reg & 1) ? ch[c].count : ch[c].addr;
            uint8_t r = flip[ctrl] ? uint8_t(v >> 8) : uint8_t(v);
            flip[ctrl] = !flip[ctrl];
            return r;
        }
        if (reg == 8) { uint8_t s = uint8_t(status[ctrl] | (request[ctrl] << 4)); status[ctrl] &= 0xF0; return s; }
        if (reg == 15) return uint8_t(0xF0 | mask[ctrl]);
        if (reg == 13) return temp;
        return 0xFF;
    }
    static int pageChannel(int port) {
        switch (port) {
        case 0x87: return 0; case 0x83: return 1; case 0x81: return 2; case 0x82: return 3;
        case 0x8F: return 4; case 0x8B: return 5; case 0x89: return 6; case 0x8A: return 7;
        }
        return -1;
    }
    void writePage(int port, uint8_t v) { int c = pageChannel(port); if (c >= 0) ch[c].page = v; else pageExtra[port & 15] = v; }
    uint8_t readPage(int port) const { int c = pageChannel(port); return c >= 0 ? ch[c].page : pageExtra[port & 15]; }
};
