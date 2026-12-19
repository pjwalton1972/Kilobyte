// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "osbexec.h"
#include "cpmdisk.h"
#include "osbkeys.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr int LINE_T = 256;                   // 768 dots at 11.9808 MHz
constexpr int LINES = 260;
constexpr int FRAME_T = LINE_T * LINES;
constexpr uint32_t PAL[3] = {0xFF000000, 0xFFA8A8A8, 0xFFFFFFFF};

const std::vector<cpmdisk::Geometry>& geometries() {
    static const std::vector<cpmdisk::Geometry> g = {
        {102400, 40, 1, 10, 256, 1},     // Osborne single density
        {204800, 40, 1, 5, 1024, 1},     // Osborne double density
        {163840, 40, 1, 8, 512, 1},      // IBM PC 160K
        {184320, 40, 1, 9, 512, 1},      // DEC double density
        {92160, 40, 1, 18, 128, 1},      // Xerox 820
    };
    return g;
}
}

OsborneExec::OsborneExec(const uint8_t* r, size_t romLen) : cpu(this) {
    memcpy(rom, r, std::min(romLen, sizeof rom));
    fdc.indexCycles = CLOCK / 5;
    fdc.cyclesPerByte = 128;
    fdc.rotatingIds = true;
    memset(rows, 0xFF, sizeof rows);
    reset();
}

void OsborneExec::reset() {
    cpu.reset();
    pia0 = Pia6821(); pia1 = Pia6821();
    sio.reset();
    // the printer port is the SIO's channel B (a serial printer)
    sio.send = [this](int ch, uint8_t b) { if (ch == 1) printer.put(b); };
    porta = 0xC0;                     // the ROM and the video RAM in
    portb = 0;
    tempAttr = 0;
    fdc.reset();
    fdc.drive = nullptr;
    selected = -1;
    line = 0; lineT = 0;
}

// ------------------------------------------------------------------ memory

uint8_t OsborneExec::read(uint16_t a) {
    if (a >= 0xF000) return ram[a];                                  // common to both banks
    if (romIn()) {
        if (a < 0x2000) return rom[a];
        if (a < 0x4000) return ram[0x20000 + (a - 0x2000)];
    }
    if (a >= 0xC000 && a < 0xE000 && vramIn()) {
        int o = a - 0xC000;
        if (o < 0x1000) tempAttr = vram[0x1000 + o];               // reading a character picks up its attribute
        return vram[o];
    }
    return ram[bankBase() + a];
}

void OsborneExec::write(uint16_t a, uint8_t v) {
    if (a >= 0xF000) { ram[a] = v; return; }
    if (romIn()) {
        if (a < 0x2000) { if (a < 0x1000) font[a] = v; return; }  // under the ROM: the font RAM
        if (a < 0x4000) { ram[0x20000 + (a - 0x2000)] = v; return; }
    }
    if (a >= 0xC000 && a < 0xE000 && vramIn()) {
        int o = a - 0xC000;
        vram[o] = v;
        if (o < 0x1000) vram[0x1000 + o] = tempAttr;               // and writing it puts it back
        return;
    }
    ram[bankBase() + a] = v;
}

// ------------------------------------------------------------------ I/O

uint8_t OsborneExec::in(uint16_t port) {
    int p = port & 0xFF;
    switch (p & 0xFC) {
        case 0x00:
            pia0.inA = porta; pia0.inB = portb;
            return pia0.read(p & 3);
        case 0x04: return 0xFF;                                      // the 8253 (baud rates)
        case 0x08: return fdc.read(p & 3);
        case 0x0C: return sio.read((p >> 1) & 1, p & 1);             // 0C A data, 0D A control, 0E B data, 0F B control
        case 0x10: return pia1.read(p & 3);
        case 0x14: {
            uint8_t v = 0xFF;
            for (int j = 0; j < 8; j++) if (port & (0x100 << j)) v &= rows[osbkeys::ORDER[j]];
            return v;
        }
        case 0x18: return rtc;
        default: return 0xFF;
    }
}

void OsborneExec::out(uint16_t port, uint8_t v) {
    int p = port & 0xFF;
    switch (p & 0xFC) {
        case 0x00: pia0.write(p & 3, v); pia0Changed(); break;
        case 0x08: fdc.write(p & 3, v); break;
        case 0x0C: sio.write((p >> 1) & 1, p & 1, v); break;
        case 0x10: pia1.write(p & 3, v); break;
        default: break;
    }
}

// PIA 0: port A bit 7 the ROM in, bit 6 the video RAM in, bit 0 the second
// 64K bank; port B bit 0 the density (high single), bits 1 and 2 drives B and
// A, bit 3 the speaker (low on).
void OsborneExec::pia0Changed() {
    porta = pia0.outA();
    uint8_t b = pia0.outB();
    portb = uint8_t((portb & 0xC0) | (b & 0x3F));
    int s = (b & 6) == 4 ? 0 : (b & 6) == 2 ? 1 : -1;
    if (s != selected) { selected = s; fdc.drive = s >= 0 ? &disks[s] : nullptr; }
    bool single = b & 1;
    fdc.fm = single ? 1 : 0;
    fdc.cyclesPerByte = single ? 256 : 128;
    fdc.side = 0;
}

// ------------------------------------------------------------------ video

void OsborneExec::render() {
    for (int y = 0; y < H; y++) {
        int rowAddr = (y / 10) * 128, cl = y % 10;
        uint32_t* p = fb + y * W;
        for (int x = 0; x < 80; x++) {
            uint8_t ch = vram[rowAddr + x], at = vram[0x1000 + rowAddr + x];
            uint32_t fg = PAL[(at & 0x80) ? 2 : 1];
            uint8_t g = font[((at & 0x10) ? 0x800 : 0) + (ch & 0x7F) * 16 + cl];
            if ((at & 0x40) && cl == 9) g = 0xFF;                    // underline
            if ((at & 0x20) && (rtc & 0x10)) g = 0;                  // blink
            if ((ch & 0x80) && !(at & 0x10)) g ^= 0xFF;              // inverse
            for (int b = 0; b < 8; b++, g <<= 1) *p++ = (g & 0x80) ? fg : PAL[0];
        }
    }
}

std::string OsborneExec::screenText() const {
    std::string s;
    for (int r = 0; r < 24; r++) {
        std::string l;
        for (int x = 0; x < 80; x++) {
            uint8_t ch = vram[r * 128 + x] & 0x7F;
            l += (ch >= 32 && ch < 127) ? char(ch) : ' ';
        }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ running

int OsborneExec::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    const double perT = double(SAMPLE_RATE) / CLOCK;
    int n = 0;
    while (cpu.t < FRAME_T) {
        int32_t t0 = cpu.t;
        // the controller's INTRQ on PIA 1's CB1
        pia1.setCB1(fdc.intrq);
        bool blocked = false;
        int req = sio.requesting(blocked);
        bool irq = pia0.irq() || pia1.irq() || req >= 0;
        if (irq && cpu.iff1 && !cpu.eiDelay) cpu.interrupt(req >= 0 ? sio.acknowledge(req) : 0xFE);
        else cpu.step();
        int dt = cpu.t - t0;
        fdc.tick(dt);
        sio.tick(dt);
        lineT += dt;
        while (lineT >= LINE_T) {
            lineT -= LINE_T;
            line = (line + 1) % LINES;
            if (line == 240) pia0.setCB1(true);                       // the vertical blank
            else if (line == 0) { pia0.setCB1(false); rtc++; }
        }
        sampleAcc += dt * perT;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            level += ((!(pia0.outB() & 0x08) ? 6000.0 : 0.0) - level) * 0.5;
            if (n < maxSamples) audio[n++] = int16_t(level);
        }
    }
    cpu.t -= FRAME_T;
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ keyboard

void OsborneExec::setKey(int k, bool down) {
    if (k == KEY_ALPHA_LOCK) { if (down) lock = !lock; return; }
    if (k < 0 || k >= 64) return;
    uint8_t m = uint8_t(1 << (k & 7));
    if (down) rows[k >> 3] &= uint8_t(~m); else rows[k >> 3] |= m;
}

void OsborneExec::typeStep() {
    if (lock) rows[7] &= uint8_t(~0x08); else rows[7] |= 0x08;
    if (typeWait > 0) { typeWait--; return; }
    if (typeHeld >= 0) {
        setKey(typeHeld, false);
        if (typeShift) setKey(typeShift, false);
        typeHeld = -1; typeShift = 0;
        typeWait = 3;                       // CP/M misses keys that come faster
        return;
    }
    while (!typeQueue.empty()) {
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        int row, bit; bool shift;
        int mod = 0;
        if (c >= 1 && c <= 26 && c != '\r' && c != '\t' && c != '\n') { c = char('A' + c - 1); mod = KEY_CTRL; }   // CTRL and a letter
        if (!osbkeys::find(c, row, bit, shift)) continue;
        bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (letter) shift = lock ? false : (c >= 'A' && c <= 'Z');
        if (!mod && shift) mod = KEY_SHIFT;
        typeHeld = row * 8 + bit;
        typeShift = mod;
        if (mod) setKey(mod, true);
        setKey(typeHeld, true);
        typeWait = 3;
        return;
    }
}

// ------------------------------------------------------------------ discs

bool OsborneExec::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d > 1) { err = "The Executive has two drives"; return false; }
    WdDisk k;
    int mode;
    if (!cpmdisk::load(k, data, len, ext, geometries(), mode, err)) return false;
    disks[d] = std::move(k);
    imdMode[d] = mode;
    return true;
}

std::vector<uint8_t> OsborneExec::driveImage(int d) {
    if (d < 0 || d > 1) return {};
    return cpmdisk::save(disks[d], imdMode[d]);
}

void OsborneExec::driveEject(int d) {
    if (d < 0 || d > 1) return;
    disks[d] = WdDisk();
    imdMode[d] = -1;
}

bool OsborneExec::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) {
        reset();
        typeQueue = "\r";
        typeWait = 120;
    }
    return true;
}

// ------------------------------------------------------------------ options and state

void OsborneExec::setOption(int id, int value) { (void)id; (void)value; }

int OsborneExec::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return 1;
        case OPT_DISK_LOADED: return disks[0].present();
        case OPT_DISK_MODIFIED: return disks[0].dirty;
        case OPT_DRIVE_BUSY: return fdc.busy();
        case OPT_LEDS: return lock ? 2 : 0;
        default: return 0;
    }
}

namespace {
void putPia(StateWriter& w, const Pia6821& p) {
    w.u8(p.ora); w.u8(p.ddra); w.u8(p.cra); w.u8(p.orb); w.u8(p.ddrb); w.u8(p.crb); w.u8(p.ca1); w.u8(p.cb1);
}
void getPia(StateReader& r, Pia6821& p) {
    p.ora = r.u8(); p.ddra = r.u8(); p.cra = r.u8(); p.orb = r.u8(); p.ddrb = r.u8(); p.crb = r.u8(); p.ca1 = r.u8(); p.cb1 = r.u8();
}
}

std::vector<uint8_t> OsborneExec::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_OSBEXEC);
    w.cpu(cpu);
    w.bytes(ram, sizeof ram); w.bytes(vram, sizeof vram); w.bytes(font, sizeof font);
    putPia(w, pia0); putPia(w, pia1);
    w.u8(porta); w.u8(portb); w.u8(tempAttr); w.u8(rtc); w.u8(lock);
    w.u16(uint16_t(line)); w.u16(uint16_t(lineT));
    for (int c = 0; c < 2; c++) w.bytes(sio.ch[c].wr, 8);
    w.u8(fdc.track); w.u8(fdc.sector); w.u8(uint8_t(fdc.headTrack));
    return w.v;
}

bool OsborneExec::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1 || r.u8() != MACHINE_OSBEXEC) return false;
    r.cpu(cpu);
    r.bytes(ram, sizeof ram); r.bytes(vram, sizeof vram); r.bytes(font, sizeof font);
    getPia(r, pia0); getPia(r, pia1);
    porta = r.u8(); portb = r.u8(); tempAttr = r.u8(); rtc = r.u8(); lock = r.u8();
    line = r.u16(); lineT = r.u16();
    for (int c = 0; c < 2; c++) r.bytes(sio.ch[c].wr, 8);
    fdc.track = r.u8(); fdc.sector = r.u8(); fdc.headTrack = r.u8();
    selected = -2;
    uint8_t a = porta;
    pia0Changed();
    porta = a;
    return r.ok;
}
