// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "apricot.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <cstdlib>

namespace {
constexpr uint32_t BLACK = 0xFF040604, GREEN = 0xFF2FC24A, BRIGHT = 0xFFA8FFB8;
constexpr int KB_BYTE_T = 6400;          // a byte at 7800 baud, in CPU cycles
constexpr int SIO_BYTE_T = 1000;         // a byte on the RS-232 side
const char MAGIC[] = "ACT Apricot disk image\x1a\x04";
}

Apricot::Apricot(const uint8_t* r, size_t len) : cpu(this), iop(this) {
    cpu.wordPenalty = 0;                   // an 8086: words in one bus cycle
    memset(rom, 0xFF, sizeof rom);
    if (r) memcpy(rom, r, std::min(len, sizeof rom));
    powerOn();
}

void Apricot::powerOn() {
    std::fill(ram.begin(), ram.end(), 0);
    memset(screen, 0, sizeof screen);
    memset(fb, 0, sizeof fb);
    cycles = 0; frames = 0;
    pic = Pic();
    for (auto& p : pit) p = PitCh();
    pitAcc = 0;
    ppiA = ppiB = ppiC = 0; ppiCtrl = 0x9B;
    ppiB = 0x20;                      // no drive selected
    for (auto& s : sio) s = SioCh();
    sioIus = 0;
    kbOut.clear(); kbTimer = 0;
    mouseOn = false; mouseDx = mouseDy = mouseButtons = mouseLastB = 0;
    memset(keys, 0, sizeof keys);
    typeQueue.clear(); typeTimer = 0; typeKey = -1; typeShift = 0;
    psg = Psg();
    crtcSel = 0; memset(crtc, 0, sizeof crtc);
    Fdc f; fdc = f;
    { Wd w; wd = w; wd.status = 0x10; }
    memset(lcd, ' ', sizeof lcd); lcdPos = 0; lcdOn = true; lcdCursor = false; lcdClock = false;
    iop.reset();
    cpu.reset();
}

void Apricot::reset() { powerOn(); }

// ------------------------------------------------------------------ memory and I/O

uint8_t Apricot::read(uint32_t a) {
    a &= 0xFFFFF;
    if (a < RAM_SIZE) return ram[a];
    if (a >= 0xF8000) return rom[a & 0x3FFF];
    if (a >= 0xF0000) return screen[a & 0xFFF];
    return 0xFF;
}

void Apricot::write(uint32_t a, uint8_t v) {
    a &= 0xFFFFF;
    if (a < RAM_SIZE) ram[a] = v;
    else if (a >= 0xF0000 && a < 0xF8000) screen[a & 0xFFF] = v;
}

#ifdef APR_DEBUG
#include <cstdio>
#define IOLOG(...) do { if (getenv("APR_IO")) fprintf(stderr, __VA_ARGS__); } while (0)
#else
#define IOLOG(...) do {} while (0)
#endif

uint8_t Apricot::in(uint16_t port) {
    uint8_t v = ioRead(port, true);
    IOLOG("%lld %04X:%04X in  %02X -> %02X\n", (long long)cycles, cpu.sr[1], cpu.ip, port, v);
    return v;
}

uint8_t Apricot::ioRead(uint16_t port, bool cpuSide) {
    if (port & 1) return 0xFF;                       // the devices sit on the low byte
    if (port >= 0x80) return hdPresent() ? hdRead(port) : 0xFF;
    bool locked = cpuSide && cpu.locked;
    switch (port & 0xF8) {
        case 0x00: return pic.read((port >> 1) & 1);
        case 0x40: return fdcRead((port >> 1) & 3);
        case 0x48: {
            int r = (port >> 1) & 3;
            if (r == 0) return ppiA;
            if (r == 1) return ppiB;
            // PC0 paper out (no), PC2 fault (high: none), PC3 display enable
            if (r == 2) return uint8_t(0x04 | (displayEnable() ? 0x08 : 0) | (ppiC & 0xF0));
            return ppiCtrl;
        }
        case 0x58: return pitRead((port >> 1) & 3);
        case 0x60:
            if (locked) return sioAck();                       // interrupt acknowledge cycle
            return sioRead((port >> 2) & 1, (port >> 1) & 1);
        case 0x68:
            if ((port & 3) == 2) return crtcSel >= 12 && crtcSel < 18 ? crtc[crtcSel] : 0;
            return 0xFF;
        default: return 0xFF;
    }
}

void Apricot::out(uint16_t port, uint8_t v) {
    IOLOG("%lld %04X:%04X out %02X <- %02X\n", (long long)cycles, cpu.sr[1], cpu.ip, port, v);
    if (port & 1) return;
    if (port >= 0x80) { if (hdPresent()) hdWrite(port, v); return; }
    switch (port & 0xF8) {
        case 0x00: pic.write((port >> 1) & 1, v); break;
        case 0x40: fdcWrite((port >> 1) & 3, v); break;
        case 0x48: {
            int r = (port >> 1) & 3;
            uint8_t c0 = ppiC;
            if (r == 0) ppiA = v;
            else if (r == 1) {
                ppiB = v;
                fdc.sel = !(v & 0x20);
                fdc.drive = (v >> 6) & 1;
            } else if (r == 2) ppiC = v;
            else {
                if (v & 0x80) ppiCtrl = v;
                else {                                          // bit set/reset on port C
                    int b = (v >> 1) & 7;
                    if (v & 1) ppiC |= uint8_t(1 << b); else ppiC &= uint8_t(~(1 << b));
                }
            }
            // The Centronics port: data on port A, a byte printed as PC4 (STROBE, as the BIOS pulses it)
            // goes low; BUSY and ACK come back on the SIO's DCD B and CTS B (ready).
            if ((c0 & 0x10) && !(ppiC & 0x10)) printer.put(ppiA);
            break;
        }
        case 0x50: psgWrite(v); break;
        case 0x58: pitWrite((port >> 1) & 3, v); break;
        case 0x60: sioWrite((port >> 2) & 1, (port >> 1) & 1, v); break;
        case 0x68:
            if ((port & 3) == 0) crtcSel = v & 0x1F;
            else if (crtcSel < 18) crtc[crtcSel] = v;
            break;
        case 0x70: iop.ca((port >> 1) & 1); iop.runUntilBlocked(200000); break;
        default: break;
    }
}

bool Apricot::intr() { return pic.pending() >= 0; }
uint8_t Apricot::inta() { return pic.ack(); }

// ------------------------------------------------------------------ 8259

void Apricot::Pic::write(int a, uint8_t v) {
    if (a == 0) {
        if (v & 0x10) { icw1 = v; imr = 0; isr = 0; irr = 0; icwStep = 1; readIsr = false; return; }
        if (v & 0x08) { if (v & 2) readIsr = v & 1; return; }          // OCW3
        if ((v & 0xE0) == 0x20) {                                         // non-specific EOI
            for (int i = 0; i < 8; i++) if (isr & (1 << i)) { isr &= uint8_t(~(1 << i)); break; }
        } else if ((v & 0xE0) == 0x60) isr &= uint8_t(~(1 << (v & 7)));  // specific EOI
        if (icw1 & 0x08) irr = uint8_t(irr | lines);                     // level mode: still asserted
        return;
    }
    switch (icwStep) {
        case 1: vec = v & 0xF8; icwStep = (icw1 & 2) ? ((icw1 & 1) ? 3 : 0) : 2; break;
        case 2: icwStep = (icw1 & 1) ? 3 : 0; break;
        case 3: aeoi = v & 2; icwStep = 0; break;
        default: imr = v; break;
    }
}

void Apricot::Pic::setIr(int n, bool level) {
    uint8_t bit = uint8_t(1 << n);
    if (icw1 & 0x08) { if (level) irr |= bit; else irr &= uint8_t(~bit); }
    else if (level && !(lines & bit)) irr |= bit;
    if (level) lines |= bit; else lines &= uint8_t(~bit);
}

int Apricot::Pic::pending() const {
    uint8_t req = irr & ~imr;
    for (int i = 0; i < 8; i++) {
        if (isr & (1 << i)) return -1;
        if (req & (1 << i)) return i;
    }
    return -1;
}

uint8_t Apricot::Pic::ack() {
    int n = pending();
    if (n < 0) return uint8_t(vec | 7);
    irr &= uint8_t(~(1 << n));
    if (!aeoi) isr |= uint8_t(1 << n);
    return uint8_t(vec | n);
}

// ------------------------------------------------------------------ 8253

void Apricot::pitWrite(int a, uint8_t v) {
    if (a == 3) {
        int ch = v >> 6;
        if (ch == 3) return;
        PitCh& p = pit[ch];
        if (((v >> 4) & 3) == 0) { p.latch = p.count; p.latched = true; p.readLow = true; return; }
        p.rw = (v >> 4) & 3; p.mode = (v >> 1) & 7; p.lowNext = true; p.loaded = false; p.readLow = true;
        p.out = p.mode != 0;
        if (ch == 0) pic.setIr(6, p.out);
        return;
    }
    PitCh& p = pit[a];
    if (p.rw == 1) p.reload = v;
    else if (p.rw == 2) p.reload = uint16_t(v << 8);
    else if (p.lowNext) { p.reload = uint16_t((p.reload & 0xFF00) | v); p.lowNext = false; return; }
    else { p.reload = uint16_t((p.reload & 0xFF) | (v << 8)); p.lowNext = true; }
    p.count = p.reload; p.loaded = true;
    if (p.mode == 0) { p.out = false; if (a == 0) pic.setIr(6, false); }
}

uint8_t Apricot::pitRead(int a) {
    if (a == 3) return 0xFF;
    PitCh& p = pit[a];
    uint16_t v = p.latched ? p.latch : p.count;
    uint8_t r;
    if (p.rw == 1) r = uint8_t(v);
    else if (p.rw == 2) r = uint8_t(v >> 8);
    else if (!p.lowNext && !p.latched) { r = uint8_t(~p.reload); p.readLow = !p.readLow; }   // mid-write: the low byte, inverted
    else { r = p.readLow ? uint8_t(v) : uint8_t(v >> 8); p.readLow = !p.readLow; }
    if (p.readLow || p.rw != 3) p.latched = false;
    return r;
}

void Apricot::pitTick(int ch, int n) {
    PitCh& p = pit[ch];
    if (!p.loaded) return;
    int period = p.reload ? p.reload : 0x10000;
    for (int i = 0; i < n; i++) {
        bool was = p.out;
        switch (p.mode) {
            case 0: case 1:
                if (p.count == 1) p.out = true;
                p.count--;
                break;
            case 3: case 7:
                p.count = uint16_t(p.count - 2);
                if (p.count == 0 || p.count > period) { p.out = !p.out; p.count = uint16_t(period); }
                break;
            default:
                if (--p.count == 1) p.out = false;
                else if (p.count == 0) { p.out = true; p.count = uint16_t(period); }
                break;
        }
        if (ch == 0 && p.out != was) pic.setIr(6, p.out);
    }
}

// ------------------------------------------------------------------ Z80 SIO

// Sources by priority: 0 A receive, 1 A transmit, 2 A external, 3 B receive, 4 B transmit, 5 B external.
int Apricot::sioPending() const {
    for (int src = 0; src < 6; src++) {
        if (sioIus & (1 << src)) return -1;
        const SioCh& k = sio[src / 3];
        int rxMode = (k.wr[1] >> 3) & 3;
        bool ip = false;
        switch (src % 3) {
            case 0: ip = k.rxN > 0 && (rxMode >= 2 || (rxMode == 1 && k.rxFirst)); break;
            case 1: ip = (k.wr[1] & 2) && k.txIp; break;
            case 2: ip = (k.wr[1] & 1) && k.extIp; break;
        }
        if (ip) return src;
    }
    return -1;
}

uint8_t Apricot::sioVector(int src) const {
    uint8_t v = sio[1].wr[2];
    if (!(sio[1].wr[1] & 0x04)) return v;            // status does not affect the vector
    static const uint8_t code[6] = { 6, 4, 5, 2, 0, 1 };
    int c = src < 0 ? 3 : code[src];
    return uint8_t((v & 0xF1) | (c << 1));
}

uint8_t Apricot::sioAck() {
    int src = sioPending();
    uint8_t v = sioVector(src);
    if (src >= 0) sioIus |= uint8_t(1 << src);
    sioUpdate();
    return v;
}

void Apricot::sioUpdate() {
    pic.setIr(5, sioPending() >= 0);
}

uint8_t Apricot::sioRead(int ch, bool ctrl) {
    SioCh& k = sio[ch];
    if (!ctrl) {
        uint8_t v = 0;
        if (k.rxN) { v = k.rx[0]; memmove(k.rx, k.rx + 1, 2); k.rxN--; k.rxFirst = false; }
        sioUpdate();
        return v;
    }
    uint8_t r = 0;
    switch (k.ptr) {
        case 0: r = uint8_t((k.rxN ? 0x01 : 0) | (k.txEmpty ? 0x04 : 0) | 0x08 | 0x20 | (ch == 0 && sioPending() >= 0 ? 0x02 : 0)); break;
        case 1: r = k.txBusy ? 0x00 : 0x01; break;
        case 2: r = ch == 1 ? sioVector(sioPending()) : k.wr[2]; break;
        default: r = 0; break;
    }
    k.ptr = 0;
    return r;
}

void Apricot::sioWrite(int ch, bool ctrl, uint8_t v) {
    SioCh& k = sio[ch];
    if (!ctrl) {
        k.txEmpty = false;
        k.txIp = false;
        k.txByte = v;
        k.txBusy = ch == 1 ? KB_BYTE_T : SIO_BYTE_T;
        sioUpdate();
        return;
    }
    if (k.ptr) { k.wr[k.ptr] = v; k.ptr = 0; sioUpdate(); return; }
    k.wr[0] = v;
    k.ptr = v & 7;
    switch ((v >> 3) & 7) {
        case 2: k.extIp = false; break;
        case 3: {                                           // channel reset
            int keepPtr = 0;
            k = SioCh();
            k.ptr = uint8_t(keepPtr);
            sioIus &= uint8_t(~(ch ? 0x38 : 0x07));
            break;
        }
        case 4: k.rxFirst = true; break;
        case 5: k.txIp = false; break;
        case 7:                                             // return from interrupt (channel A)
            if (ch == 0) for (int i = 0; i < 6; i++) if (sioIus & (1 << i)) { sioIus &= uint8_t(~(1 << i)); break; }
            break;
        default: break;
    }
    sioUpdate();
}

// ------------------------------------------------------------------ keyboard (HLE)

void Apricot::kbCommand(uint8_t b) {
    if ((b & 0xF0) == 0xF0) return;                         // clock data: setting the time is ignored
    if (b < 0xE0) { lcdByte(b); return; }                   // MicroScreen
    switch (b) {
        case 0xE2: lcdClock = true; break;                  // show the time and date
        case 0xE1: {                                        // time and date: ED then 13 BCD digits
            kbOut.clear();
            kbOut.push_back(0xED);
            time_t t = time(nullptr);
            struct tm tm;
            localtime_r(&t, &tm);
            uint8_t d[13] = { uint8_t(tm.tm_sec % 10), uint8_t(tm.tm_sec / 10), uint8_t(tm.tm_min % 10), uint8_t(tm.tm_min / 10),
                uint8_t(tm.tm_hour % 10), uint8_t(tm.tm_hour / 10), uint8_t(tm.tm_wday), uint8_t(tm.tm_mday % 10),
                uint8_t(tm.tm_mday / 10), uint8_t((tm.tm_mon + 1) % 10), uint8_t((tm.tm_mon + 1) / 10),
                uint8_t(tm.tm_year % 10), uint8_t((tm.tm_year / 10) % 10) };
            for (int i = 12; i >= 0; i--) kbOut.push_back(uint8_t(0xF0 | d[i]));
            break;
        }
        case 0xE8: kbOut.push_back(0xFB); mouseOn = false; break;   // reset: acknowledge
        case 0xE5: mouseOn = true; break;
        case 0xE6: mouseOn = false; break;
        default: break;
    }
}

void Apricot::setKey(int key, bool down) {
    if (key <= 0 || key > 0x60) return;
    if (keys[key] == down) return;
    keys[key] = down;
    kbOut.push_back(uint8_t(down ? key : 0x80 | key));
}

bool Apricot::charKey(char ch, int& key, bool& shift) {
    static const char* lower = "1234567890-=qwertyuiop[]asdfghjkl;'zxcvbnm,./\\";
    static const char* upper = "!@#\x01%$&*()_+QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>?^";
    static const uint8_t code[] = { 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46,
        53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 15 };
    shift = false;
    if (ch == '\r' || ch == '\n') { key = 64; return true; }
    if (ch == ' ') { key = 89; return true; }
    if (ch == '\b') { key = 66; return true; }
    if (ch == 0x1B) { key = 87; return true; }
    if (ch == '\t') { key = 34; return true; }
    if (const char* p = strchr(lower, ch); p && ch) { key = code[p - lower]; return true; }
    if (const char* p = strchr(upper, ch); p && ch) { key = code[p - upper]; shift = true; return true; }
    return false;
}

void Apricot::typeStep() {
    if (typeTimer > 0) { typeTimer--; return; }
    if (typeKey >= 0) {
        setKey(typeKey, false);
        if (typeShift) setKey(70, false);
        typeKey = -1;
        typeTimer = 2;
        return;
    }
    while (!typeQueue.empty()) {
        char ch = typeQueue[0];
        typeQueue.erase(0, 1);
        if (ch == 0x01) { typeTimer = 50; return; }
        int k; bool sh;
        if (!charKey(ch, k, sh)) continue;
        typeShift = sh;
        if (sh) setKey(70, true);
        setKey(k, true);
        typeKey = k;
        typeTimer = 2;
        return;
    }
}

// ------------------------------------------------------------------ SN76489 (2 MHz)

void Apricot::psgWrite(uint8_t v) {
    if (v & 0x80) {
        psg.latch = (v >> 4) & 7;
        int ch = psg.latch >> 1;
        if (psg.latch & 1) psg.vol[ch] = v & 0x0F;
        else if (ch == 3) { psg.period[3] = v & 7; psg.lfsr = 0x4000; }
        else psg.period[ch] = uint16_t((psg.period[ch] & 0x3F0) | (v & 0x0F));
    } else {
        int ch = psg.latch >> 1;
        if (psg.latch & 1) psg.vol[ch] = v & 0x0F;
        else if (ch == 3) { psg.period[3] = v & 7; psg.lfsr = 0x4000; }
        else psg.period[ch] = uint16_t((psg.period[ch] & 0x0F) | ((v & 0x3F) << 4));
    }
}

double Apricot::psgSample() {
    static const double VOL[16] = {1.0, 0.794, 0.631, 0.501, 0.398, 0.316, 0.251, 0.2, 0.158, 0.126, 0.1, 0.079, 0.063, 0.05, 0.04, 0.0};
    const double clk = 2000000.0 / 16.0 / SAMPLE_RATE;
    double s = 0;
    for (int ch = 0; ch < 3; ch++) {
        int p = psg.period[ch] ? psg.period[ch] : 0x400;
        if (p < 2) { s += VOL[psg.vol[ch]] * 0.5; continue; }
        psg.phase[ch] += clk / p;
        while (psg.phase[ch] >= 1.0) { psg.phase[ch] -= 1.0; psg.out[ch] = !psg.out[ch]; }
        s += psg.out[ch] ? VOL[psg.vol[ch]] : -VOL[psg.vol[ch]];
    }
    int np = psg.period[3] & 3;
    double nper = np == 3 ? (psg.period[2] ? psg.period[2] : 0x400) : (0x10 << np);
    psg.phase[3] += clk / nper;
    while (psg.phase[3] >= 1.0) {
        psg.phase[3] -= 1.0;
        psg.out[3] = !psg.out[3];
        if (psg.out[3]) {
            bool fb = (psg.period[3] & 4) ? ((psg.lfsr ^ (psg.lfsr >> 1)) & 1) : (psg.lfsr & 1);
            psg.lfsr = uint16_t((psg.lfsr >> 1) | (fb ? 0x4000 : 0));
        }
    }
    s += (psg.lfsr & 1) ? VOL[psg.vol[3]] : -VOL[psg.vol[3]];
    return s * 0.25;
}

// ------------------------------------------------------------------ video

bool Apricot::displayEnable() {
    int htotal = crtc[0] + 1, lines = (crtc[9] & 0x1F) + 1;
    int vtotal = ((crtc[4] & 0x7F) + 1) * lines + (crtc[5] & 0x1F);
    if (htotal < 2 || vtotal < 2) return false;
    // character clock: 15 MHz / 10 in text mode, / 16 in graphics mode
    int64_t ch = videoMode() ? cycles * 3 / 10 : cycles * 3 / 16;
    int64_t line = ch / htotal;
    return ch % htotal < crtc[1] && line % vtotal < (crtc[6] & 0x7F) * lines;
}

void Apricot::render() {
    std::fill(fb, fb + W * SCREEN_H, BLACK);
    if (!displayOn()) return;
    int cols = crtc[1], rows = crtc[6] & 0x7F, lines = (crtc[9] & 0x1F) + 1;
    if (cols == 0 || rows == 0) return;
    int start = (crtc[12] << 8) | crtc[13];
    int cursor = (crtc[14] << 8) | crtc[15];
    int cs = crtc[10] & 0x1F, ce = crtc[11] & 0x1F, blink = (crtc[10] >> 5) & 3;
    bool cOn = blink == 0 || (blink == 2 && (frames & 8)) || (blink == 3 && (frames & 16));
    bool text = videoMode();
    int cw = text ? 10 : 16;
    for (int r = 0; r < rows; r++) {
        for (int ra = 0; ra < lines; ra++) {
            int y = r * lines + ra;
            if (y >= SCREEN_H) break;
            uint32_t* out = fb + y * W;
            for (int i = 0; i < cols; i++) {
                int ma = start + r * cols + i;
                int x0 = i * cw;
                if (x0 + cw > W) break;
                uint16_t code = uint16_t(screen[(ma & 0x7FF) * 2] | screen[(ma & 0x7FF) * 2 + 1] << 8);
                uint32_t off = (uint32_t(code & 0x7FF) << 5) | uint32_t(ra << 1);
                uint16_t data = uint16_t(read(off) | read(off + 1) << 8);
                if (text) {
                    bool fill = cOn && (ma & 0x3FFF) == (cursor & 0x3FFF) && ra >= cs && ra <= ce && blink != 1;
                    if ((code & 0x1000) && (data & 0x4000)) fill = true;     // strike-through
                    if ((code & 0x2000) && (data & 0x8000)) fill = true;     // underline
                    uint32_t fg = (code & 0x4000) ? BRIGHT : GREEN;
                    for (int x = 0; x < 10; x++) {
                        int px = fill ? 1 : (data >> x) & 1;
                        if (code & 0x8000) px ^= 1;
                        out[x0 + x] = px ? fg : BLACK;
                    }
                } else {
                    for (int x = 0; x < 16; x++) out[x0 + x] = (data >> x) & 1 ? GREEN : BLACK;
                }
            }
        }
    }
}

std::string Apricot::screenText() {
    std::string s;
    int cols = crtc[1] ? crtc[1] : 80, rows = (crtc[6] & 0x7F) ? (crtc[6] & 0x7F) : 25;
    int start = (crtc[12] << 8) | crtc[13];
    // Characters are bitmaps in RAM: match each against the ROM-loaded font by
    // looking for the code's glyph in the first 256 entries is not possible, so
    // show the low byte of the code (the BIOS stores ASCII-based codes).
    for (int r = 0; r < rows; r++) {
        std::string line;
        for (int i = 0; i < cols; i++) {
            int ma = (start + r * cols + i) & 0x7FF;
            uint8_t c = screen[ma * 2];
            line += (c >= 0x20 && c < 0x7F) ? char(c) : ' ';
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        s += line + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ WD2797

void Apricot::setIntrq(bool v) {
    fdc.intrq = v;
    pic.setIr(4, v);
    iop.ext(0, v);
}

void Apricot::setDrq(bool v) {
    fdc.drq = v;
    iop.drq(0, v);
}

int Apricot::sectorOffset(const Disk& d, int cyl, int head, int sec) const {
    if (cyl < 0 || cyl >= d.cyls || head >= d.heads || sec < 1 || sec > d.spt) return -1;
    return ((cyl * d.heads + head) * d.spt + (sec - 1)) * 512;
}

void Apricot::fdcDone(uint8_t st) {
    fdc.busy = false;
    fdc.phase = 0;
    fdc.status = st;
    setDrq(false);
    setIntrq(true);
}

void Apricot::fdcCommand(uint8_t v) {
    if ((v & 0xF0) == 0xD0) {                               // force interrupt
        bool wasBusy = fdc.busy;
        fdc.busy = false;
        fdc.phase = 0;
        setDrq(false);
        if (!wasBusy) fdc.type1 = true;
        if (v & 0x08) setIntrq(true);
        else if (v & 0x0F) setIntrq(true);
        fdc.status &= ~0x01;
        return;
    }
    if (fdc.busy) return;
    fdc.cmd = v;
    setIntrq(false);
    setDrq(false);
    fdc.busy = true;
    fdc.status = 0x01;
    if (!(v & 0x80)) {                                      // type I
        fdc.type1 = true;
        int d = fdc.drive;
        switch (v >> 4) {
            case 0: fdc.track = 0; fdc.pos[d] = 0; break;
            case 1: {
                int delta = int(fdc.data) - int(fdc.track);
                fdc.track = fdc.data;
                fdc.pos[d] = std::clamp(fdc.pos[d] + delta, 0, 83);
                break;
            }
            default:
                if ((v >> 5) == 2) fdc.dir = 1;
                else if ((v >> 5) == 3) fdc.dir = -1;
                if (v & 0x10) fdc.track = uint8_t(fdc.track + fdc.dir);
                fdc.pos[d] = std::clamp(fdc.pos[d] + fdc.dir, 0, 83);
                break;
        }
        fdc.phase = 1;
        fdc.when = cycles + 2000;
        return;
    }
    fdc.type1 = false;
    if (v & 0x20 && (v & 0xC0) == 0x80) fdc.writing = true; else fdc.writing = false;
    if ((v & 0xF0) == 0xF0) fdc.writing = true;
    if ((v & 0xE0) == 0x80 || (v & 0xE0) == 0xA0 || (v & 0xF0) == 0xC0 || (v & 0xF0) == 0xE0 || (v & 0xF0) == 0xF0)
        fdc.side = (v >> 1) & 1;                            // U: the side select output
    fdc.multi = v & 0x10;
    fdc.phase = 1;
    fdc.when = cycles + 1500;
}

void Apricot::fdcTick() {
    if (fdc.busy && fdc.phase == 3) {                       // the CRC passes, then INTRQ
        if (cycles >= fdc.when) fdcDone(fdc.status & 0x3C);
        return;
    }
    if (!fdc.busy || fdc.phase != 1 || cycles < fdc.when) {
        if (fdc.busy && fdc.phase == 2 && !fdc.drq && cycles >= fdc.when) setDrq(true);
        return;
    }
    Disk* d = curDisk();
    uint8_t v = fdc.cmd;
    if (fdc.type1) {
        uint8_t st = 0;
        if (d && fdc.pos[fdc.drive] == 0) st |= 0x04;
        if (v & 0x08) st |= 0x20;
        if ((v & 0x04) && (!d || fdc.pos[fdc.drive] >= d->cyls)) st |= 0x10;
        if (!d) st |= 0x80;
        fdcDone(st);
        return;
    }
    if (!d) { fdcDone(0x80); return; }
    int cyl = fdc.pos[fdc.drive];
    switch (v >> 4) {
        case 0x8: case 0x9: case 0xA: case 0xB: {           // read / write sector
            int off = fdc.track == cyl ? sectorOffset(*d, cyl, fdc.side, fdc.sector) : -1;
            if (off < 0) { fdcDone(0x10); return; }
            fdc.bufSector = off;
            fdc.idx = 0;
            fdc.len = 512;
            fdc.buf.assign(d->data.begin() + off, d->data.begin() + off + 512);
            fdc.phase = 2;
            fdc.when = cycles;
            setDrq(true);
            fdc.status = 0x03;
            break;
        }
        case 0xC: {                                         // read address
            if (cyl >= d->cyls || fdc.side >= d->heads) { fdcDone(0x10); return; }
            fdc.buf = { uint8_t(cyl), uint8_t(fdc.side), 1, 2, 0, 0 };
            fdc.bufSector = -1;
            fdc.idx = 0; fdc.len = 6;
            fdc.phase = 2; fdc.when = cycles;
            setDrq(true);
            fdc.status = 0x03;
            break;
        }
        case 0xE: {                                         // read track: the sectors' data
            fdc.buf.clear();
            for (int s = 1; s <= d->spt; s++) {
                int off = sectorOffset(*d, cyl, fdc.side, s);
                if (off >= 0) fdc.buf.insert(fdc.buf.end(), d->data.begin() + off, d->data.begin() + off + 512);
            }
            fdc.buf.resize(6250, 0x4E);
            fdc.bufSector = -1;
            fdc.idx = 0; fdc.len = 6250;
            fdc.phase = 2; fdc.when = cycles;
            setDrq(true);
            fdc.status = 0x03;
            break;
        }
        case 0xF:                                           // write track (format)
            fdc.buf.assign(6250, 0);
            fdc.bufSector = -1;
            fdc.idx = 0; fdc.len = 6250;
            fdc.phase = 2; fdc.when = cycles;
            setDrq(true);
            fdc.status = 0x03;
            break;
    }
}

uint8_t Apricot::fdcRead(int reg) {
    switch (reg) {
        case 0: {
            if (fdc.intrq) setIntrq(false);
            uint8_t st = fdc.status & ~0x03;
            if (fdc.busy) st |= 0x01;
            Disk* d = curDisk();
            if (fdc.type1) {
                st &= ~0x86u;
                if (!d) st |= 0x80;
                if (d && fdc.pos[fdc.drive] == 0) st |= 0x04;
                if (d && (cycles % 1000000) < 20000) st |= 0x02;    // index pulse, 300 rpm
            } else {
                if (fdc.drq) st |= 0x02;
                if (!d) st |= 0x80;
            }
            return st;
        }
        case 1: return fdc.track;
        case 2: return fdc.sector;
        default:
            if (fdc.busy && fdc.phase == 2 && fdc.drq && !fdc.writing) {
                fdc.data = fdc.buf[fdc.idx++];
                setDrq(false);
                if (fdc.idx >= fdc.len) {
                    if ((fdc.cmd >> 4) == 0xC) fdc.sector = fdc.buf[0];
                    if ((fdc.cmd & 0xE0) == 0x80 && fdc.multi) {
                        fdc.sector++;
                        fdc.phase = 1; fdc.when = cycles + 200;
                    } else { fdc.status = 0; fdc.phase = 3; fdc.when = cycles + 2 * byteT(); }
                } else fdc.when = cycles + byteT();
            }
            return fdc.data;
    }
}

void Apricot::fdcWrite(int reg, uint8_t v) {
    switch (reg) {
        case 0: fdcCommand(v); break;
        case 1: fdc.track = v; break;
        case 2: fdc.sector = v; break;
        default:
            fdc.data = v;
            if (fdc.busy && fdc.phase == 2 && fdc.drq && fdc.writing) {
                fdc.buf[fdc.idx++] = v;
                setDrq(false);
                if (fdc.idx < fdc.len) { fdc.when = cycles + byteT(); break; }
                Disk* d = curDisk();
                if ((fdc.cmd & 0xF0) == 0xF0) {
                    // format: lay the sectors whose IDs the stream holds (MFM: A1 A1 A1 FE, sent as F5 F5 F5 FE)
                    if (d) {
                        const auto& b = fdc.buf;
                        int cyl = fdc.pos[fdc.drive];
                        for (int i = 3; i + 6 < fdc.len; i++) {
                            if (b[i] != 0xFE || b[i - 1] != 0xF5) continue;
                            int sec = b[i + 3];
                            int j = i + 7;
                            while (j < fdc.len && j < i + 60 && !(b[j] == 0xFB && b[j - 1] == 0xF5)) j++;
                            if (j >= fdc.len - 512 || j >= i + 60) continue;
                            if (cyl >= d->cyls || fdc.side >= d->heads || sec > d->spt) {
                                // grow the image to take the new geometry
                                int nc = std::max(d->cyls, cyl + 1), nh = std::max(d->heads, fdc.side + 1), ns = std::max(d->spt, sec);
                                std::vector<uint8_t> nd(size_t(nc) * nh * ns * 512, 0xE5);
                                for (int c = 0; c < d->cyls; c++) for (int h = 0; h < d->heads; h++) for (int s = 1; s <= d->spt; s++) {
                                    int o = sectorOffset(*d, c, h, s);
                                    memcpy(&nd[(size_t((c * nh + h) * ns + s - 1)) * 512], &d->data[o], 512);
                                }
                                d->data.swap(nd); d->cyls = nc; d->heads = nh; d->spt = ns;
                            }
                            int o = sectorOffset(*d, cyl, fdc.side, sec);
                            if (o >= 0) memcpy(&d->data[o], &b[j + 1], 512);
                            i = j + 512;
                        }
                        d->changed = true;
                    }
                    fdcDone(0);
                } else {
                    if (d && fdc.bufSector >= 0) { memcpy(&d->data[fdc.bufSector], fdc.buf.data(), 512); d->changed = true; }
                    if (fdc.multi) { fdc.sector++; fdc.phase = 1; fdc.when = cycles + 200; }
                    else fdcDone(0);
                }
            }
            break;
    }
}

// ------------------------------------------------------------------ disks

bool Apricot::parseDisk(Disk& d, const uint8_t* b, size_t n) {
    d = Disk();
    if (n >= 128 && memcmp(b, MAGIC, sizeof MAGIC - 1) == 0) {
        struct S { int c, h, s; size_t off; bool fill; uint8_t v; };
        std::vector<S> secs;
        size_t o = 128;
        while (o + 16 <= n) {
            uint32_t type = b[o] | b[o + 1] << 8 | b[o + 2] << 16 | uint32_t(b[o + 3]) << 24;
            uint16_t comp = uint16_t(b[o + 4] | b[o + 5] << 8), hs = uint16_t(b[o + 6] | b[o + 7] << 8);
            uint32_t ds = b[o + 8] | b[o + 9] << 8 | b[o + 10] << 16 | uint32_t(b[o + 11]) << 24;
            if (hs < 16 || o + hs + ds > n) break;
            if (type == 0xE31D0001) {
                S s{ b[o + 14] | b[o + 15] << 8, b[o + 12], b[o + 13], o + hs, comp == 0x3E5A, 0 };
                if (s.fill) { if (ds < 3) return false; s.v = b[o + hs + 2]; }
                else if (ds < 512) return false;
                secs.push_back(s);
            } else if (type == 0xE31D0002) {
                d.comment.assign(b + o + hs, b + o + hs + ds);
            }
            o += hs + ds;
        }
        if (secs.empty()) return false;
        for (auto& s : secs) { d.cyls = std::max(d.cyls, s.c + 1); d.heads = std::max(d.heads, s.h + 1); d.spt = std::max(d.spt, s.s); }
        if (d.cyls > 90 || d.heads > 2 || d.spt > 20) return false;
        d.data.assign(size_t(d.cyls) * d.heads * d.spt * 512, 0xE5);
        for (auto& s : secs) {
            if (s.s < 1) continue;
            uint8_t* p = &d.data[(size_t((s.c * d.heads + s.h) * d.spt + s.s - 1)) * 512];
            if (s.fill) memset(p, s.v, 512); else memcpy(p, b + s.off, 512);
        }
        d.loaded = true;
        return true;
    }
    // A raw sector image: 9 sectors of 512 a track
    d.raw = true;
    d.spt = 9;
    if (n == 322560) { d.heads = 1; d.cyls = 70; }
    else if (n == 368640) { d.heads = 1; d.cyls = 80; }
    else if (n == 737280) { d.heads = 2; d.cyls = 80; }
    else if (n == 645120) { d.heads = 2; d.cyls = 70; }
    else return false;
    d.data.assign(b, b + n);
    d.loaded = true;
    return true;
}

std::vector<uint8_t> Apricot::writeApridisk(const Disk& d) {
    if (d.raw) return d.data;
    std::vector<uint8_t> o(128, 0);
    memcpy(o.data(), MAGIC, sizeof MAGIC - 1);
    auto put16 = [&](uint32_t x) { o.push_back(uint8_t(x)); o.push_back(uint8_t(x >> 8)); };
    auto put32 = [&](uint32_t x) { put16(x & 0xFFFF); put16(x >> 16); };
    if (!d.comment.empty()) {
        put32(0xE31D0002); put16(0x9E90); put16(16); put32(uint32_t(d.comment.size())); put32(0);
        o.insert(o.end(), d.comment.begin(), d.comment.end());
    }
    for (int c = 0; c < d.cyls; c++)
        for (int h = 0; h < d.heads; h++)
            for (int s = 1; s <= d.spt; s++) {
                const uint8_t* p = &d.data[(size_t((c * d.heads + h) * d.spt + s - 1)) * 512];
                bool same = std::all_of(p, p + 512, [&](uint8_t x) { return x == p[0]; });
                put32(0xE31D0001);
                put16(same ? 0x3E5A : 0x9E90);
                put16(16);
                put32(same ? 3 : 512);
                o.push_back(uint8_t(h)); o.push_back(uint8_t(s)); put16(uint32_t(c));
                if (same) { put16(512); o.push_back(p[0]); }
                else o.insert(o.end(), p, p + 512);
            }
    return o;
}

bool Apricot::loadDrive(int d, const uint8_t* data, size_t len, std::string& err) {
    if (d < 0 || d > 1) return false;
    Disk nd;
    if (!parseDisk(nd, data, len)) { err = "That isn't an Apricot disk image (APRIDISK .DSK, or a 315K/720K sector image)"; return false; }
    if (fdc.busy && fdc.drive == d) { fdc.busy = false; fdc.phase = 0; setDrq(false); }
    disks[d] = std::move(nd);
    return true;
}

bool Apricot::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "hdd") {
        if (len < 16 * 512 * 2 * 10 || len % (16 * 512)) { err = "That isn't an Apricot Winchester image (raw, 512-byte sectors, 16 a track)"; return false; }
        hd.assign(data, data + len);
        hdDirty = false;
        // heads from the disk's label (byte 5Dh: 3-5 for 2, 4 or 8 heads), else 4
        uint8_t n = hd[0x5D];
        hdHeads = (n >= 3 && n <= 5) ? 1 << (n - 2) : 4;
        if (autoStart) powerOn();
        return true;
    }
    if (!loadDrive(0, data, len, err)) return false;
    if (autoStart) powerOn();
    return true;
}

std::vector<uint8_t> Apricot::diskImage() {
    if (!disks[0].loaded) return {};
    return writeApridisk(disks[0]);
}

void Apricot::diskEject() { disks[0] = Disk(); }

int Apricot::getOption(int id) const {
    switch (id) {
        case OPT_DISK_LOADED: return disks[0].loaded ? 1 : 0;
        case OPT_DISK_MODIFIED: return disks[0].changed ? 1 : 0;
        case OPT_DRIVE_BUSY: return fdc.busy || (wd.status & 0x80) ? 1 : 0;
        case OPT_HD_MODIFIED: return hdDirty ? 1 : 0;
        default: return 0;
    }
}

// ------------------------------------------------------------------ frame

// The mouse goes through the keyboard: EF, the buttons, then Y and X as signed
// bytes in two nibbles each, every 70h-based.
void Apricot::mouseStep() {
    int b = ((mouseButtons & 1) ? 2 : 0) | ((mouseButtons & 2) ? 1 : 0);   // bit 0 right, bit 1 left
    if (!mouseOn) { mouseDx = mouseDy = 0; return; }
    if (!mouseDx && !mouseDy && b == mouseLastB) return;
    if (kbOut.size() > 12) return;                          // the line is busy: send it next frame
    int dx = std::clamp(mouseDx, -127, 127), dy = std::clamp(mouseDy, -127, 127);
    mouseDx -= dx; mouseDy -= dy;
    kbOut.push_back(0xEF);
    kbOut.push_back(uint8_t(0x70 | b));
    kbOut.push_back(uint8_t(0x70 | ((dy >> 4) & 0x0F)));
    kbOut.push_back(uint8_t(0x70 | (dy & 0x0F)));
    kbOut.push_back(uint8_t(0x70 | ((dx >> 4) & 0x0F)));
    kbOut.push_back(uint8_t(0x70 | (dx & 0x0F)));
    mouseLastB = b;
}

int Apricot::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    mouseStep();
    const int perFrame = CLOCK / 50;
    const double perCycle = double(SAMPLE_RATE) / CLOCK;
    int done = 0, n = 0;
#ifdef APR_DEBUG
    static long long traceFrom = getenv("APR_TRACE") ? atoll(getenv("APR_TRACE")) : -1;
#endif
    while (done < perFrame) {
#ifdef APR_DEBUG
        if (traceFrom >= 0 && cycles >= traceFrom) fprintf(stderr, "T %lld %04X:%04X AX=%04X BX=%04X CX=%04X DX=%04X SP=%04X DS=%04X ES=%04X\n", (long long)cycles, cpu.sr[1], cpu.ip, cpu.r[0], cpu.r[3], cpu.r[1], cpu.r[2], cpu.r[4], cpu.sr[3], cpu.sr[0]);
#endif
        int c = cpu.step();
        if (c <= 0) c = 4;
        done += c;
        cycles += c;
        iop.run(c);
        pitAcc += c;
        while (pitAcc >= 20) { pitAcc -= 20; pitTick(0, 1); pitTick(1, 8); pitTick(2, 8); }   // 250 kHz and 2 MHz
        if (fdc.busy) fdcTick();
        if (wd.phase) wdTick();
        // SIO transmitters
        for (int ch = 0; ch < 2; ch++) {
            SioCh& k = sio[ch];
            if (k.txBusy > 0 && (k.txBusy -= c) <= 0) {
                k.txBusy = 0;
                if (ch == 1 && k.txByte >= 0) kbCommand(uint8_t(k.txByte));
                if (ch == 0 && k.txByte >= 0) serial.send(uint8_t(k.txByte));
                k.txByte = -1;
                k.txEmpty = true;
                k.txIp = true;
                sioUpdate();
            }
        }
        // the modem's bytes into channel A, when its receiver is on
        if (serial.pending()) {
            rsTimer += c;
            if (rsTimer >= SIO_BYTE_T && sio[0].rxN < 3 && (sio[0].wr[3] & 1)) {
                rsTimer = 0;
                sio[0].rx[sio[0].rxN++] = serial.take();
                sioUpdate();
            }
        } else rsTimer = 0;
        // the keyboard's bytes into channel B
        if (!kbOut.empty()) {
            kbTimer += c;
            if (kbTimer >= KB_BYTE_T && sio[1].rxN < 3) {
                kbTimer = 0;
                sio[1].rx[sio[1].rxN++] = kbOut.front();
                kbOut.erase(kbOut.begin());
                sioUpdate();
            }
        } else kbTimer = 0;
        sampleAcc += c * perCycle;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            double x = psgSample() * 12000.0;
            if (n < maxSamples) audio[n++] = int16_t(x);
        }
    }
    frames++;
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ state

std::vector<uint8_t> Apricot::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(2);
    w.u8(MACHINE_APRICOT);
    for (int i = 0; i < 8; i++) w.u16(cpu.r[i]);
    for (int i = 0; i < 4; i++) w.u16(cpu.sr[i]);
    w.u16(cpu.ip); w.u16(cpu.flags); w.u8(cpu.halted);
    w.bytes(ram.data(), ram.size());
    w.bytes(screen, sizeof screen);
    w.u32(uint32_t(cycles)); w.u32(uint32_t(cycles >> 32));
    std::vector<uint8_t> io; iop.save(io);
    w.u32(uint32_t(io.size())); w.bytes(io.data(), io.size());
    w.bytes(reinterpret_cast<const uint8_t*>(&pic), sizeof pic);
    w.bytes(reinterpret_cast<const uint8_t*>(pit), sizeof pit);
    w.u8(ppiA); w.u8(ppiB); w.u8(ppiC); w.u8(ppiCtrl);
    for (auto& s : sio) { w.bytes(s.wr, 8); w.u8(s.ptr); }
    w.u8(crtcSel); w.bytes(crtc, sizeof crtc);
    w.bytes(reinterpret_cast<const uint8_t*>(&psg.vol), sizeof psg.vol);
    for (int i = 0; i < 4; i++) w.u16(psg.period[i]);
    w.u8(fdc.track); w.u8(fdc.sector); w.u8(fdc.data); w.u8(uint8_t(fdc.pos[0])); w.u8(uint8_t(fdc.pos[1]));
    for (int d = 0; d < 2; d++) {
        std::vector<uint8_t> img = disks[d].loaded ? writeApridisk(disks[d]) : std::vector<uint8_t>();
        w.u32(uint32_t(img.size())); w.bytes(img.data(), img.size()); w.u8(disks[d].changed);
    }
    return w.v;
}

bool Apricot::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 2) return false;
    if (r.u8() != MACHINE_APRICOT) return false;
    for (int i = 0; i < 8; i++) cpu.r[i] = r.u16();
    for (int i = 0; i < 4; i++) cpu.sr[i] = r.u16();
    cpu.ip = r.u16(); cpu.flags = r.u16(); cpu.halted = r.u8();
    r.bytes(ram.data(), ram.size());
    r.bytes(screen, sizeof screen);
    cycles = r.u32(); cycles |= int64_t(r.u32()) << 32;
    uint32_t ion = r.u32();
    if (!r.ok || r.i + ion > r.n) return false;
    const uint8_t* p = data + r.i;
    if (!iop.load(p, data + r.i + ion)) return false;
    r.i += ion;
    r.bytes(reinterpret_cast<uint8_t*>(&pic), sizeof pic);
    r.bytes(reinterpret_cast<uint8_t*>(pit), sizeof pit);
    ppiA = r.u8(); ppiB = r.u8(); ppiC = r.u8(); ppiCtrl = r.u8();
    fdc = Fdc();
    fdc.sel = !(ppiB & 0x20); fdc.drive = (ppiB >> 6) & 1;
    for (auto& s : sio) { SioCh k; s = k; r.bytes(s.wr, 8); s.ptr = r.u8(); }
    sioIus = 0;
    crtcSel = r.u8(); r.bytes(crtc, sizeof crtc);
    r.bytes(reinterpret_cast<uint8_t*>(&psg.vol), sizeof psg.vol);
    for (int i = 0; i < 4; i++) psg.period[i] = r.u16();
    fdc.track = r.u8(); fdc.sector = r.u8(); fdc.data = r.u8(); fdc.pos[0] = r.u8(); fdc.pos[1] = r.u8();
    for (int d = 0; d < 2; d++) {
        uint32_t n = r.u32();
        if (!r.ok || r.i + n > r.n) return false;
        if (n) parseDisk(disks[d], data + r.i, n); else disks[d] = Disk();
        r.i += n;
        disks[d].changed = r.u8();
    }
    kbOut.clear();
    memset(keys, 0, sizeof keys);
    typeQueue.clear();
    wd.phase = 0;
    wd.status &= uint8_t(~0x8A);
    return r.ok;
}

// ------------------------------------------------------------------ MicroScreen

void Apricot::lcdByte(uint8_t b) {
    if (b == 0) return;
    if (b < 0x80) {                                         // a character at the cursor
        lcdClock = false;
        lcd[lcdPos] = b;
        lcdPos = (lcdPos + 1) % 80;
        return;
    }
    if (b < 0xD0) { lcdPos = (b - 0x80) % 80; return; }     // cursor address
    switch (b) {
        case 0xD0: memset(lcd, ' ', sizeof lcd); lcdPos = 0; lcdClock = false; break;
        case 0xD1: lcdPos = (lcdPos + 79) % 80; break;
        case 0xD2: lcdPos = (lcdPos + 1) % 80; break;
        case 0xD3: lcdCursor = true; break;
        case 0xD4: lcdCursor = false; break;
        case 0xD5: lcdOn = true; break;
        case 0xD6: lcdOn = false; break;
        default: break;
    }
}

// The MicroScreen's 80 characters as the on-screen keyboard shows them: the
// clock when the keyboard was asked for it, else what the system wrote.
std::string Apricot::lcdText() const {
    std::string text(80, ' ');
    if (!lcdOn) return text;
    if (lcdClock) {
        time_t t = time(nullptr);
        struct tm tm;
        localtime_r(&t, &tm);
        static const char* days[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
        char a[48], b[48];
        snprintf(a, sizeof a, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
        snprintf(b, sizeof b, "%s %02d/%02d/%04d", days[tm.tm_wday], tm.tm_mday, tm.tm_mon + 1, tm.tm_year + 1900);
        text.replace((40 - strlen(a)) / 2, strlen(a), a);
        text.replace(40 + (40 - strlen(b)) / 2, strlen(b), b);
        return text;
    }
    for (int i = 0; i < 80; i++) text[i] = char(lcd[i] >= 0x20 && lcd[i] < 0x7F ? lcd[i] : ' ');
    return text;
}

std::string Apricot::keyboardDisplay() { return lcdText(); }

// ------------------------------------------------------------------ Winchester (WD1010)

int Apricot::wdLba(int sector) const {
    return (int(wd.cyl) * hdHeads + wdHead()) * 16 + sector;
}

void Apricot::wdSetIntrq(bool v) {
    wd.intrq = v;
    pic.setIr(2, v);
}

void Apricot::wdEnd() {
    wd.status &= ~0x82;                                     // BSY, CIP
    wd.phase = 0;
    wdSetIntrq(true);
}

void Apricot::wdLatch(int bit, bool v) {
    uint8_t old = wd.latch;
    if (v) wd.latch |= uint8_t(1 << bit); else wd.latch &= uint8_t(~(1 << bit));
    if (bit == 5 && (old & 0x20) && !v) wd.ptr = 0;         // host buffer clear on a falling edge
    if (bit == 4 && v && !(old & 0x10) && (wd.status & 0x02) && ((wd.cmd >> 4) == 3 || (wd.cmd >> 4) == 5))
        wd.status &= ~0x08;                                 // a full buffer ends a write's data request
    if (wdReady()) wd.status |= 0x40; else wd.status &= ~0x40;
}

uint8_t Apricot::hdRead(uint16_t port) {
    if (port >= 0xE0 && port < 0xF0) {
        int r = (port >> 1) & 7;
        if (wd.status & 0x80) return wd.status;
        switch (r) {
            case 0: return 0;
            case 1: return wd.error;
            case 2: return wd.count;
            case 3: return wd.sector;
            case 4: return uint8_t(wd.cyl);
            case 5: return uint8_t(wd.cyl >> 8);
            case 6: return wd.sdh;
            default: wdSetIntrq(false); return wd.status;
        }
    }
    if (port == 0x1E0) return wd.intrq ? 1 : 0;
    if (port == 0x1F0) {
        uint8_t v = 0xFF;
        if (!(wd.latch & 0x40)) { v = wd.buf[wd.ptr]; if (wd.ptr < 0x1FFF) wd.ptr++; }
        return v;
    }
    return 0xFF;
}

void Apricot::hdWrite(uint16_t port, uint8_t v) {
    if (port >= 0x1E0 && port < 0x1F0) { wdLatch((port >> 1) & 7, v & 1); return; }
    if (port == 0x1F0) {
        if (!(wd.latch & 0x40)) { wd.buf[wd.ptr] = v; if (wd.ptr < 0x1FFF) wd.ptr++; }
        return;
    }
    if (port < 0xE0 || port >= 0xF0) return;
    switch ((port >> 1) & 7) {
        case 1: wd.precomp = v; break;
        case 2: wd.count = v; break;
        case 3: wd.sector = v; break;
        case 4: wd.cyl = uint16_t((wd.cyl & 0xFF00) | v); break;
        case 5: wd.cyl = uint16_t((wd.cyl & 0x00FF) | (v << 8)); break;
        case 6: wd.sdh = v; break;
        case 7: {
            if (wd.status & 0x02) {                         // only after a single read with I = 0
                bool singleDone = (wd.cmd >> 4) == 2 && !(wd.cmd & 0x0C) && (wd.status & 0x08) && !(wd.status & 0x80);
                if (!singleDone) return;
                wd.status &= ~0x08;
            }
            wdSetIntrq(false);
            if (wdReady()) wd.status |= 0x40; else wd.status &= ~0x40;
            if (!(wd.status & 0x40)) { wd.error = 0x04; wd.status |= 0x01; wdEnd(); return; }
            wd.cmd = v;
            wd.status = uint8_t((wd.status | 0x82) & ~0x21);
            wd.error = 0;
            int op = v >> 4;
            if (op == 3 || op == 5) wd.status |= 0x08;      // writes ask for the buffer first
            if (op != 4) wd.status &= ~0x10;
            int target = op == 1 ? 0 : wd.cyl;
            int dist = (op == 1 || op == 7 || op == 2 || op == 3 || op == 5) ? std::abs(wd.drivePos - target) : 0;
            wd.phase = 1;
            wd.when = cycles + 500 + dist * 40;
            break;
        }
        default: break;
    }
}

void Apricot::wdTick() {
    if (cycles < wd.when) return;
    int op = wd.cmd >> 4;
    auto idOk = [&](int sec) { return wd.cyl < hdCyls() && wdHead() < hdHeads && sec < 16; };
    if (wd.phase == 1) {                                    // the seek is done
        if (op != 4) { wd.drivePos = op == 1 ? 0 : wd.cyl; wd.status |= 0x10; }
        switch (op) {
            case 1: case 7: wdEnd(); return;
            case 4:                                         // scan ID
                wd.sdh = uint8_t((wd.sdh & 0xF8) | (wd.lastHead & 7));
                wd.sector = uint8_t(wd.lastSector);
                wd.cyl = uint16_t(wd.drivePos);
                wdEnd();
                return;
            case 2: break;                                  // read: fall through to the transfer
            case 3: case 5: wd.phase = 3; wd.when = cycles; return;
            default: wd.error = 0x04; wd.status |= 0x01; wdEnd(); return;
        }
        // read the sector into the buffer
        if (!idOk(wd.sector)) { wd.error = 0x10; wd.status |= 0x01; wdEnd(); return; }
        size_t off = size_t(wdLba(wd.sector)) * 512;
        if (wd.latch & 0x40) for (int i = 0; i < 512; i++) { wd.buf[wd.ptr] = hd[off + i]; if (wd.ptr < 0x1FFF) wd.ptr++; }
        wd.lastHead = wdHead(); wd.lastSector = wd.sector;
        if (wd.cmd & 0x04) { wd.sector++; wd.count--; } else wd.count = 0;
        wd.status |= 0x08;
        wd.status &= ~0x80;
        if (!(wd.cmd & 0x08)) wdSetIntrq(true);
        wd.phase = 2;
        wd.when = cycles + 200;
        return;
    }
    if (wd.phase == 2) {                                    // a read waits for the buffer to be taken
        if (!(wd.latch & 0x10)) { wd.when = cycles + 200; return; }
        wd.status &= ~0x08;
        if (wd.count == 0) {
            if (!(wd.cmd & 0x08)) { wd.status &= ~0x82; wd.phase = 0; }
            else wdEnd();
            return;
        }
        wd.status |= 0x80;
        if (!idOk(wd.sector)) { wd.error = 0x10; wd.status |= 0x01; wdEnd(); return; }
        size_t off = size_t(wdLba(wd.sector)) * 512;
        if (wd.latch & 0x40) for (int i = 0; i < 512; i++) { wd.buf[wd.ptr] = hd[off + i]; if (wd.ptr < 0x1FFF) wd.ptr++; }
        wd.sector++; wd.count--;
        wd.status |= 0x08; wd.status &= ~0x80;
        if (!(wd.cmd & 0x08)) wdSetIntrq(true);
        wd.when = cycles + 200;
        return;
    }
    if (wd.phase == 3) {                                    // a write waits for the buffer to be full
        if (!(wd.latch & 0x10)) { wd.status |= 0x08; wd.when = cycles + 200; return; }
        wd.status &= ~0x08;
        auto take = [&]() -> uint8_t {
            if (!(wd.latch & 0x40)) return 0xFF;
            uint8_t b = wd.buf[wd.ptr]; if (wd.ptr < 0x1FFF) wd.ptr++; return b;
        };
        if (op == 5) {                                      // format: a bad-block flag and a sector number for each
            uint8_t table[512];
            for (auto& b : table) b = take();
            int n = wd.count ? wd.count : 256;
            for (int i = 0; i < n && i * 2 + 1 < 512; i++) {
                int sec = table[i * 2 + 1];
                if (wd.cyl < hdCyls() && wdHead() < hdHeads && sec < 16)
                    memset(&hd[size_t(wdLba(sec)) * 512], 0, 512);
            }
            wd.count = 0;
            wd.lastHead = wdHead();
            hdDirty = true;
            wdEnd();
            return;
        }
        if (!idOk(wd.sector)) { wd.error = 0x10; wd.status |= 0x01; wdEnd(); return; }
        size_t off = size_t(wdLba(wd.sector)) * 512;
        for (int i = 0; i < 512; i++) hd[off + i] = take();
        hdDirty = true;
        wd.lastHead = wdHead(); wd.lastSector = wd.sector;
        if ((wd.cmd & 0x04) && wd.count > 0) {
            wd.sector++; wd.count--;
            if (wd.count > 0) { wd.when = cycles + 200; return; }
        }
        wdEnd();
    }
}
