// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "kaypro.h"
#include "cpmdisk.h"
#include "../../core/state.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr int FRAME_T = KayproII::CLOCK / 60;
constexpr uint32_t GREEN = 0xFF30E070, BLACK = 0xFF000000;

const std::vector<cpmdisk::Geometry>& geometries() {
    static const std::vector<cpmdisk::Geometry> g = {
        {204800, 40, 1, 10, 512, 0},     // Kaypro II: single-sided, sectors 0-9
        {409600, 40, 2, 10, 512, 0},     // Kaypro 4 (double-sided; only side 0 is read here)
    };
    return g;
}
}

KayproII::KayproII(const uint8_t* r, size_t romLen) : cpu(this) {
    // the boot ROM's 4K slot (a 2K ROM fills only the first half), then the character ROM
    if (romLen >= 0x1000) memcpy(rom, r, 0x1000);
    else memcpy(rom, r, romLen);
    if (romLen >= 0x1800) for (int i = 0; i < 0x800; i++) chargen[i] = uint8_t(~r[0x1000 + i]);
    fdc.indexCycles = CLOCK / 5;                 // 300 rpm
    fdc.cyclesPerByte = 80;                      // 32 us a byte in double density
    fdc.rotatingIds = true;
    fdc.readyWithoutDrive = false;
    // channel B: the keyboard, which beeps whenever the computer sends it a byte
    sio.send = [this](int ch, uint8_t) { if (ch == 1) beepSamples = SAMPLE_RATE / 10; };
    sio.clock = [](int) { return 300.0 * 16 / CLOCK; };
    reset();
}

void KayproII::reset() {
    cpu.reset();
    sio.reset();
    sysA = sysB = genA = genB = Z80PioPort();
    sysPort = 0x80;
    sysA.out = 0x80;
    fdc.reset();
    fdc.drive = nullptr;
    selected = -1;
    sysChanged();
}

// ------------------------------------------------------------------ memory

uint8_t KayproII::read(uint16_t a) {
    if (a < 0x4000 && romIn()) {
        if (a < 0x3000) return rom[a];
        return vram[a - 0x3000];
    }
    return ram[a];
}

void KayproII::write(uint16_t a, uint8_t v) {
    if (a < 0x4000 && romIn()) {
        if (a >= 0x3000) vram[a - 0x3000] = v;
        return;                                  // writes under the ROM are lost
    }
    ram[a] = v;
}

// ------------------------------------------------------------------ I/O

uint8_t KayproII::in(uint16_t port) {
    int p = port & 0xFF;
    switch (p & 0xFC) {
        case 0x04: return sio.read(p & 1, (p & 2) != 0);           // 04 A data, 05 B data, 06 A control, 07 B control
        case 0x08: return (p & 2) ? genB.read(0xFF) : genA.read(0xFF);
        case 0x10: return fdc.read(p & 3);
        case 0x1C:
            if (p & 1) return 0xFF;
            // system port A: bit 7 pulled high, bit 3 the printer ready (high: not busy)
            return (p & 2) ? sysB.read(0xFF) : sysA.read(0x88);
        default: return 0xFF;
    }
}

void KayproII::out(uint16_t port, uint8_t v) {
    int p = port & 0xFF;
    switch (p & 0xFC) {
        case 0x00: case 0x0C: break;                                // the baud rate generator
        case 0x04: sio.write(p & 1, (p & 2) != 0, v); break;
        case 0x08:
            if (p & 2) { if (p & 1) genB.control(v); else genB.out = v; }
            else { if (p & 1) genA.control(v); else genA.out = v; }
            break;
        case 0x10: fdc.write(p & 3, v); break;
        case 0x1C:
            if (p & 2) { if (p & 1) sysB.control(v); else sysB.out = v; }
            else { if (p & 1) sysA.control(v); else sysA.out = v; sysChanged(); }
            break;
        default: break;
    }
}

// System port A: bit 7 the ROM and video RAM in, bit 6 the motors (low on),
// bit 5 the density (low double), bit 4 the printer strobe, bit 2 the side,
// bits 1 and 0 drives B and A.
void KayproII::sysChanged() {
    uint8_t was = sysPort;
    sysPort = sysA.pins();
    if ((sysPort & 0x10) && !(was & 0x10)) printer.put(genA.out);     // the strobe: the printer takes port A's byte
    int s = (sysPort & 1) ? 0 : (sysPort & 2) ? 1 : -1;
    if (s != selected) { selected = s; fdc.drive = s >= 0 ? &disks[s] : nullptr; }
    bool single = sysPort & 0x20;
    fdc.fm = single ? 1 : 0;
    fdc.cyclesPerByte = single ? 160 : 80;
    fdc.side = 0;                                 // single-sided drives
}

// ------------------------------------------------------------------ video

void KayproII::render() {
    bool blinkOff = frames & 0x08;
    for (int y = 0; y < 24; y++) {
        for (int ra = 0; ra < 10; ra++) {
            uint32_t* p = fb + (y * 10 + ra) * W;
            for (int x = 0; x < 80; x++) {
                uint8_t g = 0;
                if (ra < 8) {
                    uint8_t ch = vram[y * 128 + x] ^ 0x80;
                    if (ch < 0x80 && blinkOff) ch |= 0x80;   // blinking characters
                    g = chargen[(ch << 3) | ra];
                }
                // only five dots of each row reach the screen, in a seven-dot cell
                *p++ = BLACK;
                for (int b = 4; b >= 0; b--) *p++ = (g >> b) & 1 ? GREEN : BLACK;
                *p++ = BLACK;
            }
        }
    }
}

std::string KayproII::screenText() const {
    std::string s;
    for (int y = 0; y < 24; y++) {
        std::string l;
        for (int x = 0; x < 80; x++) {
            uint8_t ch = vram[y * 128 + x] & 0x7F;
            l += (ch >= 32 && ch < 127) ? char(ch) : ' ';
        }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ running

int KayproII::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    while (cpu.t < FRAME_T) {
        int32_t t0 = cpu.t;
        bool blocked = false;
        int req = sio.requesting(blocked);
        if (cpu.halted && (fdc.drq || fdc.intrq)) cpu.nmi();         // the controller wakes the halted CPU
        else if (req >= 0 && cpu.iff1 && !cpu.eiDelay) cpu.interrupt(sio.acknowledge(req));
        else cpu.step();
        int dt = cpu.t - t0;
        fdc.tick(dt);
        sio.tick(dt);
    }
    cpu.t -= FRAME_T;
    frames++;
    // the keyboard's beeper: a short tone
    int n = std::min(maxSamples, SAMPLE_RATE / 60);
    for (int i = 0; i < n; i++) {
        int16_t v = 0;
        if (beepSamples > 0) {
            beepSamples--;
            beepPhase += 950.0 / SAMPLE_RATE;
            v = (beepPhase - std::floor(beepPhase)) < 0.5 ? 5000 : -5000;
        }
        audio[i] = v;
    }
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ keyboard

void KayproII::keyIn(uint8_t c) { sio.receive(1, c); }

void KayproII::setKey(int key, bool down) {
    if (key == KEY_SHIFT) { shift = down; return; }
    if (key == KEY_CTRL) { ctrl = down; return; }
    if (!down) return;
    if (key == KEY_CAPS) { caps = !caps; return; }
    if (key >= KEY_UP && key <= KEY_RIGHT) { keyIn(uint8_t(0xF1 + (key - KEY_UP))); return; }
    if (key >= KEY_RAW && key < KEY_RAW + 0x100) { keyIn(uint8_t(key - KEY_RAW)); return; }
    if (key < 0 || key >= 0x80) return;
    int c = key;
    if (c >= 'A' && c <= 'Z') { if (!(shift || caps)) c += 32; }
    else if (c >= 'a' && c <= 'z') { if (shift || caps) c -= 32; }
    else if (shift) {
        static const char from[] = "1234567890-=`[]\\;',./", to[] = "!@#$%^&*()_+~{}|:\"<>?";
        if (const char* p = strchr(from, c)) c = to[p - from];
    }
    if (ctrl) c &= 0x1F;
    keyIn(uint8_t(c));
}

void KayproII::typeStep() {
    if (typeWait > 0) { typeWait--; return; }
    if (typeQueue.empty() || !sio.ch[1].rx.empty()) return;
    char c = typeQueue[0];
    typeQueue.erase(0, 1);
    if (c == '\n') c = '\r';
    keyIn(uint8_t(c));
    typeWait = 1;
}

// ------------------------------------------------------------------ discs

bool KayproII::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d > 1) { err = "The Kaypro II has two drives"; return false; }
    WdDisk k;
    int mode;
    if (!cpmdisk::load(k, data, len, ext, geometries(), mode, err)) return false;
    disks[d] = std::move(k);
    imdMode[d] = mode;
    return true;
}

std::vector<uint8_t> KayproII::driveImage(int d) {
    if (d < 0 || d > 1) return {};
    return cpmdisk::save(disks[d], imdMode[d]);
}

void KayproII::driveEject(int d) {
    if (d < 0 || d > 1) return;
    disks[d] = WdDisk();
    imdMode[d] = -1;
}

bool KayproII::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) reset();                      // the ROM boots from drive A by itself
    return true;
}

// ------------------------------------------------------------------ options and state

void KayproII::setOption(int id, int value) { (void)id; (void)value; }

int KayproII::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return 1;
        case OPT_DISK_LOADED: return disks[0].present();
        case OPT_DISK_MODIFIED: return disks[0].dirty;
        case OPT_DRIVE_BUSY: return fdc.busy();
        case OPT_LEDS: return caps ? 2 : 0;
        default: return 0;
    }
}

namespace {
void putPort(StateWriter& w, const Z80PioPort& p) {
    w.u8(p.mode); w.u8(p.out); w.u8(p.mask); w.u8(p.vector); w.u8(p.intCtl); w.u8(p.wantMask); w.u8(p.wantIntMask);
}
void getPort(StateReader& r, Z80PioPort& p) {
    p.mode = r.u8(); p.out = r.u8(); p.mask = r.u8(); p.vector = r.u8(); p.intCtl = r.u8(); p.wantMask = r.u8(); p.wantIntMask = r.u8();
}
}

std::vector<uint8_t> KayproII::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_KAYPRO);
    w.cpu(cpu);
    w.bytes(ram, sizeof ram); w.bytes(vram, sizeof vram);
    putPort(w, sysA); putPort(w, sysB); putPort(w, genA); putPort(w, genB);
    for (int c = 0; c < 2; c++) { w.bytes(sio.ch[c].wr, 8); }
    w.u8(fdc.track); w.u8(fdc.sector); w.u8(uint8_t(fdc.headTrack)); w.u8(caps);
    return w.v;
}

bool KayproII::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1 || r.u8() != MACHINE_KAYPRO) return false;
    r.cpu(cpu);
    r.bytes(ram, sizeof ram); r.bytes(vram, sizeof vram);
    getPort(r, sysA); getPort(r, sysB); getPort(r, genA); getPort(r, genB);
    for (int c = 0; c < 2; c++) { r.bytes(sio.ch[c].wr, 8); }
    fdc.track = r.u8(); fdc.sector = r.u8(); fdc.headTrack = r.u8(); caps = r.u8();
    selected = -2;
    sysChanged();
    return r.ok;
}
