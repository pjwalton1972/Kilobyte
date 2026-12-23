// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "c900.h"
#include "font.h"
#include "../../core/hosttime.h"
#include <algorithm>
#include <cmath>
#include <cstring>

// ------------------------------------------------------------------ the Z8010

void Z8010::reset() {
    for (auto& s : seg) s = Segment();
    mode = 0x80;                                    // on, passing addresses straight through
    sar = dsc = type = vsn = voff = status = isn = ioff = 0;
    trap = false;
}

void Z8010::violation(uint8_t t, uint32_t a, bool write, bool normal, uint8_t st, bool warning) {
    const bool first = !type;
    const bool fatal = !first && (!warning || normal);
    const bool second = warning && !normal && type & 0x20 && !fatal;
    if (first) {
        vsn = uint8_t(a >> 16 & 0x7F); voff = uint8_t(a >> 8);
        status = uint8_t((st & 15) | (write ? 0x10 : 0) | (normal ? 0x20 : 0));
        isn = uint8_t(instruction >> 16); ioff = uint8_t(instruction >> 8);
    }
    type |= uint8_t(t | (fatal ? 0x80 : 0) | (second ? 0x40 : 0));
    if (!(type & 0xC0)) trap = true;
}

bool Z8010::check(Segment& s, uint32_t a, bool write, bool normal, uint8_t st, uint32_t& to) {
    const uint8_t page = uint8_t(a >> 8);
    uint8_t bad = 0;
    if (s.attr & NO_CPU) bad = 0x08;
    else if (s.attr & STACK ? page < s.limit : page > s.limit) bad = 0x04;
    else if (s.attr & READ_ONLY && write) bad = 0x01;
    else if (s.attr & SYSTEM && normal) bad = 0x02;
    else if (s.attr & EXECUTE && st < 12) bad = 0x10;
    if (bad) { violation(bad, a, write, normal, st, false); return false; }
    s.attr |= write ? REFERRED | CHANGED : REFERRED;
    // the last page of a stack: it's written, and the system told to make more room
    if (s.attr & STACK && write && page == s.limit) violation(0x20, a, write, normal, st, true);
    to = ((uint32_t(s.base) << 8) + (a & 0xFFFF)) & 0xFFFFFF;
    return true;
}

uint8_t Z8010::field(int which) const {
    const Segment& s = seg[sar & 63];
    return which == 0 ? uint8_t(s.base >> 8) : which == 1 ? uint8_t(s.base) : which == 2 ? s.limit : s.attr;
}

void Z8010::field(int which, uint8_t v) {
    Segment& s = seg[sar & 63];
    if (which == 0) s.base = uint16_t((s.base & 0xFF) | v << 8);
    else if (which == 1) s.base = uint16_t((s.base & 0xFF00) | v);
    else if (which == 2) s.limit = v;
    else s.attr = v;
    s.plain = s.limit == 0xFF && !(s.attr & (READ_ONLY | SYSTEM | NO_CPU | EXECUTE | STACK));
}

// Commands 08-0B work on the segment chosen, 0C-0F go on to the next one after.
void Z8010::step(uint8_t command, bool last) {
    if (last) { dsc = 0; if (command & 4) sar = uint8_t((sar + 1) & 63); }
    else dsc++;
}

uint8_t Z8010::read(uint8_t c) {
    uint8_t v = 0;
    switch (c) {
    case 0x00: return mode;
    case 0x01: return sar;
    case 0x02: return type;
    case 0x03: return vsn;
    case 0x04: return voff;
    case 0x05: return status;
    case 0x06: return isn;
    case 0x07: return ioff;
    case 0x20: return dsc;
    case 0x08: case 0x0C: v = field(dsc & 1); step(c, dsc & 1); return v;
    case 0x09: case 0x0D: v = field(2); step(c, true); return v;
    case 0x0A: case 0x0E: v = field(3); step(c, true); return v;
    case 0x0B: case 0x0F: v = field(dsc & 3); step(c, (dsc & 3) == 3); return v;
    }
    return 0xFF;
}

void Z8010::write(uint8_t c, uint8_t v) {
    switch (c) {
    case 0x00: mode = v; return;
    case 0x01: sar = v & 63; dsc = 0; return;
    case 0x20: dsc = v & 3; return;
    case 0x08: case 0x0C: field(dsc & 1, v); step(c, dsc & 1); return;
    case 0x09: case 0x0D: field(2, v); step(c, true); return;
    case 0x0A: case 0x0E: field(3, v); step(c, true); return;
    case 0x0B: case 0x0F: field(dsc & 3, v); step(c, (dsc & 3) == 3); return;
    case 0x11: type = 0; trap = false; return;
    case 0x13: type &= uint8_t(~0x40); return;
    case 0x14: type &= uint8_t(~0x80); return;
    case 0x15: for (auto& s : seg) { s.attr |= NO_CPU; s.plain = false; } return;
    case 0x16: for (auto& s : seg) s.attr |= NO_DMA; return;
    }
}

void Z8010::io(StateIO& s) {
    for (auto& x : seg) { s.v(x.base); s.v(x.limit); s.v(x.attr); s.v(x.plain); }
    s.v(mode); s.v(sar); s.v(dsc); s.v(type); s.v(vsn); s.v(voff); s.v(status); s.v(isn); s.v(ioff); s.v(trap); s.v(instruction);
}

// ------------------------------------------------------------------ the computer

C900::C900(const uint8_t* r, size_t len) : ram(0x80000), picture(0x10000), cpu(this) {
    rom.assign(0x4000, 0xFFFF);
    for (size_t i = 0; i * 2 + 1 < len && i < rom.size(); i++) rom[i] = uint16_t(r[i * 2] << 8 | r[i * 2 + 1]);
    glyphs.assign(4096, 0);
    if (len >= 0x9000) std::copy_n(r + 0x8000, 4096, glyphs.begin());
    else for (int c = 0; c < 256; c++) std::copy_n(C900_FONT + c * 14, 14, glyphs.begin() + c * 16);
    scc[0].link = &serial;
    scc[0].linkCh = 0;                              // channel A; B is a terminal's, with no display board
    for (auto& s : scc) { s.cpuHz = CLOCK; s.brgHz = CLOCK; }
    reset();
}

void C900::reset() {
    mmu.reset();
    cio1.reset(); cio2.reset(); cio2Acc = 0;
    for (auto& s : scc) s.reset();
    keys.clear(); memset(down, 0, sizeof down);
    kbEnabled = kbReady = false; kbWait = 0;
    rtcReg = rtcLast = 0;
    strobe = true; ackT = 0;
    block = 0x80000; hardWait = floppyWait = 0; discIrq = false;
    crtcReg = 0; memset(crtc, 0, sizeof crtc); textOn = control = 0;
    mouseButtons = 0; moreX = moreY = 0;
    stepping = 0;
    typeQueue.clear(); typeWait = 0;
    cio1.inA = 0; cio1.inC = 0; cio2.inB = 0xFF;
    cpu.vi = cpu.nvi = false;
    cpu.reset();
}

// ------------------------------------------------------------------ memory

uint16_t C900::physRead(uint32_t a) const {
    if (a >= 0x080000 && a < 0x180000) return ram[(a - 0x080000) >> 1];
    if (a < 0x010000 || (a >> 16) == 4) return rom[a >> 1 & 0x3FFF];
    if (model == GRAPHICS ? a >= 0x3E0000 && a < 0x400000 : a >= 0x370000 && a < 0x371000) return picture[a >> 1 & (model == GRAPHICS ? 0xFFFF : 0x7FF)];
    return 0xFFFF;
}

void C900::physWrite(uint32_t a, uint16_t v, uint16_t mask) {
    if (a >= 0x080000 && a < 0x180000) { uint16_t& w = ram[(a - 0x080000) >> 1]; w = uint16_t((w & ~mask) | (v & mask)); return; }
    if (model == GRAPHICS) { if (a >= 0x3E0000 && a < 0x400000) { uint16_t& w = picture[a >> 1 & 0xFFFF]; w = uint16_t((w & ~mask) | (v & mask)); } }
    // the text board: a word is an attribute and a character; a byte is always a character
    else if (a >= 0x370000 && a < 0x371000) { uint16_t& w = picture[a >> 1 & 0x7FF]; w = mask == 0xFFFF ? v : uint16_t((w & 0xFF00) | (v & 0xFF)); }
}

uint16_t C900::zRead(uint32_t a, uint8_t st) {
    uint32_t p;
    if (st == FIRST) mmu.instruction = a;
    if (!mmu.translate(a, false, !(cpu.fcw & Z8001::SYS), st, p)) return 0xFFFF;
    return physRead(p);
}

void C900::zWrite(uint32_t a, uint16_t v, uint16_t mask, uint8_t st) {
    uint32_t p;
    if (mmu.translate(a, true, !(cpu.fcw & Z8001::SYS), st, p)) physWrite(p, v, mask);
}

// ------------------------------------------------------------------ ports

uint8_t C900::sccRead(int n, int reg) {
    Z8530& s = scc[n];
    int ch = reg & 0x10 ? 0 : 1, r = reg & 15;      // bit 5 of the address is channel A
    if (r == 8) return s.read(ch, true);
    if (r && !s.ptr) s.ptr = uint8_t(r);
    return s.read(ch, false);
}

void C900::sccWrite(int n, int reg, uint8_t v) {
    Z8530& s = scc[n];
    int ch = reg & 0x10 ? 0 : 1, r = reg & 15;
    if (r == 8) { s.write(ch, true, v); return; }
    if (r && !s.ptr) s.ptr = uint8_t(r);
    s.write(ch, false, v);
}

uint16_t C900::zIn(uint16_t port, uint8_t st, bool) {
    if (st == SPECIAL_IO) return (port & 0xFB) == 0xF8 ? uint16_t(mmu.read(uint8_t(port >> 8)) * 0x101) : 0xFFFF;
    uint8_t v = 0xFF;
    if (port < 0x80) { portsChanged(); v = cio1.read(port >> 1); }
    else if (port < 0x100) v = cio2.read(port >> 1);
    else if (port < 0x180) v = sccRead(0, port >> 1 & 31);
    else if (port >= 0x300 && port < 0x400) { if (model == TEXT) v = sccRead(port & 0x80 ? 2 : 1, port >> 1 & 31); }
    else if (port >= 0x400 && port < 0x500) {
        if (model == TEXT) { if ((port & 0x1E) == 0x12 && crtcReg >= 12 && crtcReg < 18) v = crtc[crtcReg]; }
        else {
            uint16_t b = uint16_t(mouseButtons & 1 ? 0x8000 : 0) | uint16_t(mouseButtons & 4 ? 0x4000 : 0) | uint16_t(mouseButtons & 2 ? 0x2000 : 0);
            switch (port & 6) {
            case 0: return uint16_t(b | (mouseX & 0x3FF));
            case 2: return uint16_t(b | (mouseY & 0x3FF));
            case 4: return 0x0202;                  // one bit a dot, 1024 across
            default: return 0;
            }
        }
    }
    if ((port & 0xFF00) == 0x200 && port & 2) stepping = 2;
    return uint16_t(v * 0x101);
}

void C900::zOut(uint16_t port, uint16_t w, uint8_t st, bool) {
    const uint8_t v = uint8_t(w);
    if (st == SPECIAL_IO) { if ((port & 0xFB) == 0xF8) mmu.write(uint8_t(port >> 8), uint8_t(w >> 8)); return; }
    if (port < 0x80) { cio1.write(port >> 1, v); portsChanged(); }
    else if (port < 0x100) { cio2.write(port >> 1, v); portsChanged(); }
    else if (port < 0x180) sccWrite(0, port >> 1 & 31, v);
    else if ((port & 0xFF00) == 0x200) {
        if (port & 4) kbEnabled = v & 2;
        if (port & 2) stepping = 2;
    }
    else if (port >= 0x300 && port < 0x400) { if (model == TEXT) sccWrite(port & 0x80 ? 2 : 1, port >> 1 & 31, v); }
    else if (port >= 0x400 && port < 0x500) {
        if (model == GRAPHICS) { if (port & 4) control = v; }
        else if ((port & 0x1E) == 0x10) crtcReg = v & 31;
        else if ((port & 0x1E) == 0x12) { if (crtcReg < 16) crtc[crtcReg] = v; }
        else if ((port & 0x1C) == 0x18) textOn = v;
    }
    else if (port >= 0x500 && port < 0x600 && w) {
        // Both controllers look: a command waiting has FFh for its answer.
        if (!hardWait && physByte(block + 12) == 0xFF) hardWait = CLOCK / 500;
        if (!floppyWait && physByte(block + 0x1C) == 0xFF) floppyWait = CLOCK / 50;
    }
}

uint16_t C900::zAck(uint8_t st) {
    if (st == SEGT_ACK) return uint16_t(0x100 << mmu.id());
    if (st == NVI_ACK) { cpu.nvi = false; return 0xFFFF; }
    if (st != VI_ACK) return 0xFFFF;
    if (cio1.source() >= 0) return uint16_t(0xFF00 | cio1.acknowledge());
    if (!cio1.serving()) {
        auto serialVector = [](Z8530& s) { return uint16_t(0xFF00 | (s.wr[0][9] & 1 ? s.rr2(1) : s.wr[0][2])); };
        if (scc[0].irq()) return serialVector(scc[0]);
        if (cio2.source() >= 0) return uint16_t(0xFF00 | cio2.acknowledge());
        if (discIrq) { discIrq = false; return 0xFF80; }
        for (int n = 1; n < 3; n++) if (scc[n].irq()) return serialVector(scc[n]);
    }
    return 0xFFFF;
}

// What the two CIOs' pins are wired to: the keyboard, the printer and the clock chip.
void C900::portsChanged() {
    const uint8_t c = cio1.outC(), b = cio1.outB();
    if (!(c & 8)) {                                 // the keyboard's code has been taken
        if (kbReady) { kbReady = false; kbWait = CLOCK / 1000; if (!keys.empty()) keys.pop_front(); }
    }
    const uint8_t code = kbReady && !keys.empty() ? keys.front() : 0;
    cio1.inA = uint8_t(kbReady ? 0x80 | (code & 0x7F) : 0);
    cio1.inC = uint8_t(code & 0x80 ? 4 : 0);        // bit 0: the printer isn't busy
    if (c & 2) {
        if (b & 0x40) rtcReg = b & 15;
        if (b & 0x10) cio1.inB = uint8_t((cio1.inB & 0xF0) | rtcRead(rtcReg));
        if (b & 0x20 && !(rtcLast & 0x20)) rtcWrite(rtcReg, b & 15);
    }
    rtcLast = b;
    // A printer of 200 characters a second: Coherent's driver never notices the end of one that's much faster.
    const bool s = cio2.outC() & 8;
    if (strobe && !s) { printer.put(b); ackT = CLOCK / 200; cio2.inB |= 2; }
    strobe = s;
}

uint8_t C900::rtcRead(int r) const {
    time_t now = time(nullptr) + time_t(rtcOffset);
    struct tm t;
    localtime_r(&now, &t);
    switch (r) {
    case 0: return uint8_t(t.tm_sec % 10);
    case 1: return uint8_t(t.tm_sec / 10);
    case 2: return uint8_t(t.tm_min % 10);
    case 3: return uint8_t(t.tm_min / 10);
    case 4: return uint8_t(t.tm_hour % 10);
    case 5: return uint8_t(t.tm_hour / 10 | 8);     // the 24-hour clock
    case 6: return uint8_t(t.tm_wday);
    case 7: return uint8_t(t.tm_mday % 10);
    case 8: return uint8_t(t.tm_mday / 10);
    case 9: return uint8_t((t.tm_mon + 1) % 10);
    case 10: return uint8_t((t.tm_mon + 1) / 10);
    case 11: return uint8_t(t.tm_year % 10);
    case 12: return uint8_t(t.tm_year / 10 % 10);
    }
    return 0;
}

// Setting it is kept as a difference from the device's clock.
void C900::rtcWrite(int r, uint8_t v) {
    time_t now = time(nullptr) + time_t(rtcOffset);
    struct tm t;
    localtime_r(&now, &t);
    auto low = [&](int x) { return x / 10 * 10 + v % 10; };
    auto high = [&](int x) { return x % 10 + v * 10; };
    switch (r) {
    case 0: t.tm_sec = low(t.tm_sec); break;
    case 1: t.tm_sec = high(t.tm_sec); break;
    case 2: t.tm_min = low(t.tm_min); break;
    case 3: t.tm_min = high(t.tm_min); break;
    case 4: t.tm_hour = low(t.tm_hour); break;
    case 5: t.tm_hour = t.tm_hour % 10 + (v & 3) * 10; break;
    case 7: t.tm_mday = low(t.tm_mday); break;
    case 8: t.tm_mday = t.tm_mday % 10 + (v & 3) * 10; break;
    case 9: t.tm_mon = low(t.tm_mon + 1) - 1; break;
    case 10: t.tm_mon = (t.tm_mon + 1) % 10 + (v & 1) * 10 - 1; break;
    case 11: t.tm_year = low(t.tm_year); break;
    case 12: t.tm_year = t.tm_year / 100 * 100 + (v % 10) * 10 + t.tm_year % 10; break;
    default: return;
    }
    t.tm_isdst = -1;
    time_t set = mktime(&t);
    if (set != time_t(-1)) rtcOffset += int64_t(set) - int64_t(now);
}

// ------------------------------------------------------------------ the discs

// A command is ten bytes in memory: what, which drive and block, how many, and where.
// Its answer goes in the thirteenth.
void C900::discCommand(uint32_t at, bool isFloppy) {
    uint8_t c[10];
    for (uint32_t i = 0; i < 10; i++) c[i] = physByte(at + i);
    // The ROM starts from the second of the two floppies, which is the one drive most of them had: our first.
    const int unit = (c[1] >> 5 & 1) ^ (isFloppy ? 1 : 0);
    std::vector<uint8_t>* d = isFloppy ? &floppy[unit] : unit == 0 ? &hard : nullptr;
    const bool there = d && !d->empty();
    const size_t lba = size_t(c[1] & 31) << 16 | size_t(c[2] << 8) | c[3], n = c[4];
    const uint32_t to = uint32_t(c[6]) << 16 | uint32_t(c[7]) << 8 | c[8];
    uint8_t answer = there ? 0x80 : 0x92;
    switch (c[0]) {
    case 0x00: case 0x01: case 0x03: case 0x05: case 0x0C: answer = there ? 0x00 : 0x92; break;
    case 0x0F: if (!isFloppy) block = to; answer = 0x00; break;
    case 0x04:                                                      // format a floppy
        if (there && isFloppy) { std::fill(d->begin(), d->end(), uint8_t(0)); changed[unit] = true; }
        break;
    case 0x06: break;                                               // format a track
    case 0x08: case 0x0A:
        if (!there) break;
        if ((lba + n) * 512 > d->size()) { answer = 0x91; break; }
        for (size_t i = 0; i < n * 512; i++) {
            uint8_t& b = (*d)[lba * 512 + i];
            if (c[0] == 0x08) physByte(to + uint32_t(i), b);
            else { uint8_t v = physByte(to + uint32_t(i)); if (b != v) { b = v; (isFloppy ? changed[unit] : hardChanged) = true; } }
        }
        break;
    default: answer = 0x81;
    }
    physByte(at + 12, answer);
    physByte(at + 13, c[1]);
    physByte(at + 14, c[2]);
    physByte(at + 15, c[3]);
    discIrq = true;
}

bool C900::driveLoad(int d, const uint8_t* data, size_t len, const std::string&, std::string& err) {
    if (!ok(d)) { err = "The C900 has two floppy drives"; return false; }
    if (len < 0x20000 || len > FLOPPY) { err = "Not a C900 floppy (up to 1,224,704 bytes)"; return false; }
    floppy[d].assign(data, data + len);
    floppy[d].resize(FLOPPY, 0);                    // images often leave out the empty end
    changed[d] = false;
    return true;
}

// ------------------------------------------------------------------ keyboard and mouse

void C900::setKey(int key, bool on) {
    if (key < 1 || key > KEY_LAST || down[key] == on) return;
    down[key] = on;
    if (keys.size() < 32) keys.push_back(uint8_t(key | (on ? 0 : 0x80)));
}

void C900::keyboardTick(int t) {
    if (kbWait > 0) { kbWait -= t; return; }
    if (!kbEnabled || kbReady || keys.empty() || !(cio1.outC() & 8)) return;
    kbReady = true;
    portsChanged();
    cio1.patterns();
}

void C900::setMouse(int dx, int dy, int buttons) {
    moreX = std::clamp(moreX + dx, -2000, 2000);
    moreY = std::clamp(moreY + dy, -2000, 2000);
    mouseButtons = uint8_t(buttons & 7);
}

void C900::typeStep() {
    if (typeWait > 0) { typeWait--; return; }
    if (typeQueue.empty() || !keys.empty()) return;
    static const char PLAIN[] = "\x1b" "1234567890-=\b\tqwertyuiop[]\r\x01" "asdfghjkl;'`\x01\\zxcvbnm,./";
    static const char SHIFTED[] = "\x01!@#$%^&*()_+\x01\x01QWERTYUIOP{}\x01\x01" "ASDFGHJKL:\"~\x01|ZXCVBNM<>?";
    char c = typeQueue[0];
    typeQueue.erase(0, 1);
    int key = 0; bool s = false, ctrl = false;
    if (c > 0 && c < 27 && c != '\r' && c != '\b' && c != '\t') { ctrl = true; c = char(c + 96); }
    if (c == ' ') key = 57;
    else if (const char* p = strchr(PLAIN, c)) key = int(p - PLAIN) + 1;
    else if (const char* q = strchr(SHIFTED, c)) { key = int(q - SHIFTED) + 1; s = true; }
    if (!c || !key) return;
    if (s) setKey(42, true);
    if (ctrl) setKey(29, true);
    setKey(key, true); setKey(key, false);
    if (ctrl) setKey(29, false);
    if (s) setKey(42, false);
    typeWait = c == '\r' ? 6 : 1;
}

// ------------------------------------------------------------------ running

void C900::tick(int t) {
    keyboardTick(t);
    if (ackT > 0) { ackT -= t; cio2.inB = uint8_t((cio2.inB & ~2) | (ackT > 0 && ackT < CLOCK / 10000 ? 0 : 2)); cio2.patterns(); }     // a pulse at the end
    cio1.tick(t);
    cio2Acc += t;                                   // the second one's clock is an eighth of the first's
    if (cio2Acc >= 8) { cio2.tick(cio2Acc >> 3); cio2Acc &= 7; }
    scc[0].tick(t);
    if (hardWait > 0 && (hardWait -= t) <= 0) { hardWait = 0; discCommand(block, false); }
    if (floppyWait > 0 && (floppyWait -= t) <= 0) { floppyWait = 0; discCommand(block + 0x10, true); }
    if (mmu.trap) { mmu.trap = false; cpu.segt(); }
    if (stepping && !--stepping) cpu.nvi = true;
    cpu.vi = cio1.source() >= 0
        || (!cio1.serving() && (scc[0].irq() || cio2.source() >= 0 || (!cio2.serving() && (discIrq || (model == TEXT && (scc[1].irq() || scc[2].irq()))))));
}

int C900::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    // the mouse's counters go round; a fast movement is spread out so that none is mistaken for the other way
    int x = std::clamp(moreX, -100, 100), y = std::clamp(moreY, -100, 100);
    moreX -= x; moreY -= y;
    mouseX = uint16_t(mouseX + x); mouseY = uint16_t(mouseY + y);
    int n = 0;
    while (frameT < FRAME) {
        int t = cpu.step();
        frameT += t;
        tick(t);
        sampleAcc += t * (double(SAMPLE_RATE) / CLOCK);
        while (sampleAcc >= 1) {
            sampleAcc -= 1;
            double in = cio2.counterRunning(1) && cio2.counterOut(1) ? 6000 : 0, o = in - dcIn + 0.995 * dcOut;
            dcIn = in; dcOut = o;
            if (n < maxSamples) audio[n++] = int16_t(std::clamp(o, -32000.0, 32000.0));
        }
    }
    frameT -= FRAME;
    frames++;
    draw(pixels);
    return n;
}

void C900::draw(uint32_t* pixels) const {
    if (model == GRAPHICS) {
        const uint32_t on = !(control & 4) ? 0xFF000000u : control & 8 ? 0xFFFFFFFFu : 0xFFCCCCCCu;
        for (int y = 0; y < H1; y++) {
            const uint16_t* p = &picture[size_t(y) * 64];
            for (int c = 0; c < 64; c++, pixels += 16) {
                uint16_t w = p[c];
                for (int k = 0; k < 16; k++) pixels[k] = w & (0x8000 >> k) ? on : 0xFF000000u;
            }
        }
        return;
    }
    std::fill(pixels, pixels + W2 * H2, 0xFF000000u);
    if (!textOn) return;
    const int start = (crtc[12] << 8 | crtc[13]) & 0x7FF, cursor = (crtc[14] << 8 | crtc[15]) & 0x7FF;
    const bool blinkOn = frames & 16;
    const int shape = crtc[10] >> 5 & 3;
    const bool cursorOn = shape != 1 && (shape == 0 || (frames & (shape == 2 ? 8 : 16)));
    for (int row = 0; row < 25; row++) for (int col = 0; col < 80; col++) {
        const int at = (start + row * 80 + col) & 0x7FF;
        const int ch = picture[size_t(at)] & 0xFF, attr = picture[size_t(at)] >> 8;
        uint32_t ink = attr & 8 ? 0xFFFFFFFFu : 0xFFB8B8B8u, paper = 0xFF000000u;
        if ((attr & 0x77) == 0x70) std::swap(ink, paper);
        const bool hide = attr & 0x80 && !blinkOn;
        for (int y = 0; y < 14; y++) {
            int bits = hide ? 0 : glyphs[size_t(ch * 16 + y)] << 1;
            if (ch >= 0xC0 && ch < 0xE0) bits |= bits >> 1 & 1;             // lines join up
            if ((attr & 7) == 1 && y == 12) bits = 0x1FF;
            if (at == cursor && cursorOn && y >= (crtc[10] & 31) && y <= (crtc[11] & 31)) bits = 0x1FF;
            uint32_t* o = pixels + (row * 14 + y) * W2 + col * 9;
            for (int x = 0; x < 9; x++) o[x] = bits & (0x100 >> x) ? ink : paper;
        }
    }
}

std::string C900::textForTest() const {
    std::string s;
    for (int r = 0; r < 25; r++) {
        std::string l;
        for (int c = 0; c < 80; c++) { int v = picture[size_t(((crtc[12] << 8 | crtc[13]) + r * 80 + c) & 0x7FF)] & 0xFF; l += v < 32 || v > 126 ? ' ' : char(v); }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ loading, options and state

bool C900::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (len > FLOPPY) {
        if (len % 512 || len > size_t(150) << 20) { err = "Not a C900 hard disc"; return false; }
        hard.assign(data, data + len);
        hardChanged = false;
        reset();
        return true;
    }
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart && hard.empty()) reset();
    return true;
}

void C900::setOption(int id, int value) {
    if (id == OPT_MODEL && (value == GRAPHICS || value == TEXT) && value != model) {
        model = value;
        std::fill(ram.begin(), ram.end(), uint16_t(0));
        std::fill(picture.begin(), picture.end(), uint16_t(0));
        reset();
    }
}

int C900::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return driveLoaded(0);
        case OPT_DISK_MODIFIED: return changed[0];
        case OPT_HD_MODIFIED: return hardChanged;
        case OPT_DRIVE_BUSY: return hardWait > 0 || floppyWait > 0;
        default: return 0;
    }
}

void C900::io(StateIO& s) {
    s.v(model);
    cpu.io(s); mmu.io(s); cio1.io(s); cio2.io(s); s.v(cio2Acc);
    for (auto* v : { &ram, &picture }) {
        std::vector<uint8_t> m(v->size() * 2);
        if (s.saving) memcpy(m.data(), v->data(), m.size());
        s.sparse(m.data(), m.size());
        if (!s.saving) memcpy(v->data(), m.data(), m.size());
    }
    for (auto& c : scc) {
        for (auto& w : c.wr) s.arr(w);
        s.v(c.ptr); s.arr(c.rx); s.arr(c.rxAvail); s.arr(c.rxIP); s.arr(c.txIP); s.arr(c.extIP); s.arr(c.dcdSeen); s.v(c.rxTime);
    }
    s.deque(keys); s.v(kbEnabled); s.v(kbReady); s.v(kbWait);
    s.v(rtcReg); s.v(rtcLast); s.v(rtcOffset); s.v(strobe); s.v(ackT);
    s.v(block); s.v(hardWait); s.v(floppyWait); s.v(discIrq);
    s.v(crtcReg); s.arr(crtc); s.v(textOn); s.v(control); s.v(mouseX); s.v(mouseY); s.v(stepping); s.v(frameT);
}

std::vector<uint8_t> C900::saveState() {
    std::vector<uint8_t> out = {'C', '9', '0', '0', 1};
    StateIO s(out);
    io(s);
    return out;
}

bool C900::loadState(const uint8_t* data, size_t len) {
    if (len < 5 || memcmp(data, "C900\x01", 5) != 0) return false;
    StateIO s(data + 5, len - 5);
    int was = model;
    io(s);
    block &= 0xFFFFFF;
    bool good = s.ok && (model == GRAPHICS || model == TEXT) && frameT >= 0 && frameT < FRAME && cio2Acc >= 0 && cio2Acc < 8 && crtcReg < 32;
    for (auto& c : scc) good = good && c.ptr < 16;
    if (!good) { model = was; frameT = 0; reset(); return false; }
    // nothing is held down any more
    for (int k = 1; k <= KEY_LAST; k++) down[k] = false;
    for (int k : { 29, 42, 54, 56 }) keys.push_back(uint8_t(k | 0x80));
    typeQueue.clear();
    return true;
}
