// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "osborne1.h"
#include "cpmdisk.h"
#include "osbkeys.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr int LINE_T = 256;                   // 512 dots at 7.9872 MHz
constexpr int LINES = 260;
constexpr int FRAME_T = LINE_T * LINES;       // 60 Hz
constexpr uint32_t PAL[3] = {0xFF000000, 0xFFA8A8A8, 0xFFFFFFFF};

const std::vector<cpmdisk::Geometry>& geometries() {
    static const std::vector<cpmdisk::Geometry> g = {
        {102400, 40, 1, 10, 256, 1},     // single density
        {204800, 40, 1, 5, 1024, 1},     // double density
        {184320, 40, 1, 18, 256, 1},     // double density with 256-byte sectors (some copies)
    };
    return g;
}
}

Osborne1::Osborne1(const uint8_t* r, size_t romLen) : cpu(this) {
    size_t o = 0;
    auto take = [&](uint8_t* d, size_t n) { if (o < romLen) memcpy(d, r + o, std::min(n, romLen - o)); o += n; };
    take(rom, sizeof rom);
    take(chargen, sizeof chargen);
    fdc.indexCycles = CLOCK / 5;               // 300 rpm
    fdc.cyclesPerByte = 256;
    fdc.rotatingIds = true;
    memset(rows, 0xFF, sizeof rows);
    reset();
}

void Osborne1::reset() {
    cpu.reset();
    romMode = true; ub4a = true; ub6a = true; attrView = false; nmiLine = false;
    for (auto& b : attr) b |= 0x7F;
    pia0 = Pia6821(); pia1 = Pia6821();
    pia0.inA = pia0.inB = 0xFF;
    aciaCtrl = 0;
    scrollY = 0;
    fdc.reset();
    fdc.drive = nullptr;
    selected = -1;
    line = 0; lineT = 0;
}

// ------------------------------------------------------------------ memory

uint8_t Osborne1::read(uint16_t a) {
    if (romMode && a < 0x4000) {
        if (a < 0x2000) return rom[a & 0xFFF];
        return periphRead(a & 0xFFF);
    }
    if (a >= 0xF000 && attrView) return attr[a & 0xFFF];
    return ram[a];
}

void Osborne1::write(uint16_t a, uint8_t v) {
    if (romMode && a < 0x4000) {
        if (a >= 0x2000) periphWrite(a & 0xFFF, v);
        return;
    }
    if (a >= 0xF000 && attrView) { attr[a & 0xFFF] = v | 0x7F; return; }
    ram[a] = v;
}

// Every opcode fetch clocks the flip-flops that bring the ROM bank back after
// an interrupt and that raise the NMI while the reset button is held.
uint8_t Osborne1::fetchOpcode(uint16_t a) {
    bool newUb6a = !resetKey;
    if (!romMode) { romMode = !ub4a; ub4a = ub6a; }
    ub6a = newUb6a;
    nmiLine = !ub6a;
    return read(a);
}

void Osborne1::irqAck() {
    if (!romMode) romMode = !ub4a;
    ub4a = false;
    ub6a = !resetKey;
    nmiLine = !ub6a;
}

uint8_t Osborne1::in(uint16_t) { return 0xFF; }

void Osborne1::out(uint16_t port, uint8_t) {
    switch (port & 3) {
        case 0: if (!romMode) { romMode = true; ub4a = ub6a; } break;
        case 1: ub4a = ub6a = true; romMode = false; nmiLine = false; break;
        case 2: attrView = true; break;
        default: attrView = false; break;
    }
}

// ------------------------------------------------------------------ peripherals (2000h-3FFFh in the ROM bank)

uint8_t Osborne1::periphRead(int off) {
    // each peripheral decodes only two address bits, so several can answer at once
    uint8_t v = 0xFF;
    if ((off & 0x900) == 0x100) v &= fdc.read(off & 3);
    if ((off & 0x900) == 0x900) v &= pia0.read(off & 3);
    if ((off & 0xA00) == 0x200)
        for (int b = 0; b < 8; b++) if (off & (1 << b)) v &= rows[osbkeys::ORDER[b]];
    if ((off & 0xA00) == 0xA00) v &= (off & 1) ? 0x00 : 0x02;    // the 6850: transmitter empty, nothing received
    if ((off & 0xC00) == 0xC00) v &= pia1.read(off & 3);
    return v;
}

void Osborne1::periphWrite(int off, uint8_t v) {
    if ((off & 0x900) == 0x100) fdc.write(off & 3, v);
    if ((off & 0x900) == 0x900) pia0.write(off & 3, v);
    if ((off & 0xA00) == 0xA00) { if (off & 1) printer.put(v); else aciaCtrl = v; }      // the serial port, with a printer on it
    if ((off & 0xC00) == 0xC00) { pia1.write(off & 3, v); portsChanged(); }
}

// The video PIA: port A bit 0 the FDC's density (high = single), bits 1-7
// the horizontal scroll; port B bits 0-4 the vertical scroll, bit 5 the
// beeper, bits 6 and 7 drives A and B.
void Osborne1::portsChanged() {
    uint8_t a = pia1.outA(), b = pia1.outB();
    bool single = a & 1;
    fdc.fm = single ? 1 : 0;
    fdc.cyclesPerByte = single ? 256 : 128;
    int s = (b & 0x40) ? 0 : (b & 0x80) ? 1 : -1;
    if (s != selected) {
        selected = s;
        fdc.drive = s >= 0 ? &disks[s] : nullptr;
    }
    fdc.side = 0;
}

// ------------------------------------------------------------------ video

void Osborne1::render() {
    int col0 = (pia1.outA() >> 1) + 0x0B;
    for (int y = 0; y < H; y++) {
        int ra = y % 10;
        int row = ((scrollY + y / 10) << 7) & 0xF80;
        uint32_t* p = fb + y * W;
        for (int x = 0; x < 52; x++) {
            int offs = row | ((col0 + x) & 0x7F);
            uint8_t ch = ram[0xF000 | offs];
            uint32_t on = PAL[(attr[offs] & 0x80) ? 2 : 1];
            uint8_t g = ((ch & 0x80) && ra == 9) ? 0xFF : chargen[(ra << 7) | (ch & 0x7F)];
            for (int b = 0; b < 8; b++, g <<= 1) *p++ = (g & 0x80) ? on : PAL[0];
        }
    }
}

std::string Osborne1::screenText() const {
    std::string s;
    int col0 = (pia1.outA() >> 1) + 0x0B;
    for (int r = 0; r < 24; r++) {
        std::string l;
        int row = ((scrollY + r) << 7) & 0xF80;
        for (int x = 0; x < 52; x++) {
            uint8_t ch = ram[0xF000 | row | ((col0 + x) & 0x7F)] & 0x7F;
            l += (ch >= 32 && ch < 127) ? char(ch) : ' ';
        }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ running

int Osborne1::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    const double perT = double(SAMPLE_RATE) / CLOCK;
    int n = 0;
    bool lastNmi = nmiLine;
    while (cpu.t < FRAME_T) {
        int32_t t0 = cpu.t;
        int dt;
        if (nmiLine && !lastNmi) dt = cpu.nmi();
        else if (irqLine() && cpu.iff1 && !cpu.eiDelay) { irqAck(); dt = cpu.interrupt(irqVector()); }
        else dt = cpu.step();
        lastNmi = nmiLine;
        dt = cpu.t - t0;
        fdc.tick(dt);
        // the beam: the vertical blank on the video PIA's CA1, the vertical scroll latched at the top
        lineT += dt;
        while (lineT >= LINE_T) {
            lineT -= LINE_T;
            line = (line + 1) % LINES;
            if (line == 0) { scrollY = pia1.outB() & 0x1F; pia1.setCA1(false); }
            else if (line == 240) pia1.setCA1(true);
        }
        sampleAcc += dt * perT;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            bool on = (pia1.outB() & 0x20) && ((line % 10) & 4);
            level += ((on ? 6000.0 : -6000.0) * ((pia1.outB() & 0x20) ? 1 : 0) - level) * 0.5;
            if (n < maxSamples) audio[n++] = int16_t(level);
        }
    }
    cpu.t -= FRAME_T;
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ keyboard

void Osborne1::setKey(int k, bool down) {
    if (k == KEY_RESET) { resetKey = down; return; }
    if (k == KEY_ALPHA_LOCK) {
        if (down) lock = !lock;
        rows[7] = lock ? uint8_t(rows[7] & ~0x08) : uint8_t(rows[7] | 0x08);
        return;
    }
    if (k < 0 || k >= 64) return;
    uint8_t m = uint8_t(1 << (k & 7));
    if (down) rows[k >> 3] &= uint8_t(~m); else rows[k >> 3] |= m;
}

// Typed text (tests and pasting): each character held for two frames, then
// released for two. Letters follow Alpha Lock, so capitals are typed
// without SHIFT while it's on.
void Osborne1::typeStep() {
    if (lock) rows[7] &= uint8_t(~0x08); else rows[7] |= 0x08;
    if (typeWait > 0) { typeWait--; return; }
    if (typeHeld >= 0) {
        setKey(typeHeld, false);
        if (typeShift) setKey(KEY_SHIFT, false);
        typeHeld = -1; typeShift = 0;
        typeWait = 1;
        return;
    }
    while (!typeQueue.empty()) {
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        int row, bit; bool shift;
        if (!osbkeys::find(c, row, bit, shift)) continue;
        bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (letter) shift = lock ? false : (c >= 'A' && c <= 'Z');
        typeHeld = key(row, bit);
        typeShift = shift;
        if (shift) setKey(KEY_SHIFT, true);
        setKey(typeHeld, true);
        typeWait = 1;
        return;
    }
}

// ------------------------------------------------------------------ discs

bool Osborne1::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d > 1) { err = "The Osborne 1 has two drives"; return false; }
    WdDisk k;
    int mode;
    if (!cpmdisk::load(k, data, len, ext, geometries(), mode, err)) return false;
    disks[d] = std::move(k);
    imdMode[d] = mode;
    return true;
}

std::vector<uint8_t> Osborne1::driveImage(int d) {
    if (d < 0 || d > 1) return {};
    return cpmdisk::save(disks[d], imdMode[d]);
}

void Osborne1::driveEject(int d) {
    if (d < 0 || d > 1) return;
    disks[d] = WdDisk();
    imdMode[d] = -1;
}

bool Osborne1::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) {
        reset();
        // the ROM asks for a disc in A and RETURN
        typeQueue = "\r";
        typeWait = 90;
    }
    return true;
}

// ------------------------------------------------------------------ options and state

void Osborne1::setOption(int id, int value) { (void)id; (void)value; }

int Osborne1::getOption(int id) const {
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

std::vector<uint8_t> Osborne1::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_OSBORNE1);
    w.cpu(cpu);
    w.bytes(ram, sizeof ram); w.bytes(attr, sizeof attr);
    w.u8(romMode); w.u8(ub4a); w.u8(ub6a); w.u8(attrView); w.u8(scrollY); w.u8(lock);
    w.u16(uint16_t(line)); w.u16(uint16_t(lineT));
    putPia(w, pia0); putPia(w, pia1);
    w.u8(fdc.track); w.u8(fdc.sector); w.u8(uint8_t(fdc.headTrack));
    return w.v;
}

bool Osborne1::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1 || r.u8() != MACHINE_OSBORNE1) return false;
    r.cpu(cpu);
    r.bytes(ram, sizeof ram); r.bytes(attr, sizeof attr);
    romMode = r.u8(); ub4a = r.u8(); ub6a = r.u8(); attrView = r.u8(); scrollY = r.u8(); lock = r.u8();
    line = r.u16(); lineT = r.u16();
    getPia(r, pia0); getPia(r, pia1);
    fdc.track = r.u8(); fdc.sector = r.u8(); fdc.headTrack = r.u8();
    selected = -2;
    portsChanged();
    return r.ok;
}
