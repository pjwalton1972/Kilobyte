// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "lynx.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>
#include <initializer_list>

namespace {
constexpr uint32_t PALETTE[8] = {   // bit 0 red, bit 1 green, bit 2 blue
    0xFF000000u, 0xFFFF0000u, 0xFF00FF00u, 0xFFFFFF00u, 0xFF0000FFu, 0xFFFF00FFu, 0xFF00FFFFu, 0xFFFFFFFFu,
};
constexpr size_t RAM_SIZE = 0x50000;
}

Lynx::Lynx(const uint8_t* roms, size_t len) : cpu(this), ram(RAM_SIZE) {
    memcpy(romAll, roms, std::min(len, ROM_SIZE));
    fdc.readyWithoutDrive = false;
    reset();
}

void Lynx::reset() {
    // this model's ROMs, in their 8K pages
    memset(rom, 0xFF, sizeof rom);                // empty ROM sockets read FFh
    if (model == 48) memcpy(rom, romAll + ROM_48, 0x4000);
    else if (model == 96) { memcpy(rom, romAll + ROM_96, 0x6000); memcpy(rom + 0xE000, romAll + ROM_DOS, 0x2000); }
    else { memcpy(rom, romAll + ROM_128, 0x6000); memcpy(rom + 0xE000, romAll + ROM_DOS, 0x2000); }
    std::fill(ram.begin(), ram.end(), 0);
    port58 = port80 = 0; bankData = 0;
    rebank();
    crtcSel = 0;
    static const uint8_t init[18] = {0x3F, 0x20, 0x2A, 0x32, 0x4D, 0x00, 0x3E, 0x47, 0x00, 0x03, 0, 0, 0, 0, 0, 0, 0, 0};
    memcpy(crtc, init, sizeof crtc);
    vsyncLeft = 0;
    memset(lines, 0xFF, sizeof lines);
    typeWait = 0; typeKey = -1;
    dac = 0; audioT = 0;
    tapeCyc = 0;
    fdc.reset();
    fdc.drive = model == 48 ? nullptr : &disks[0];
    cpu.reset();
}

// ------------------------------------------------------------------ banking

// The 48K and 96K: port 7Fh (bits active low for reads of banks 0, 1 and 2/3)
// with port 80h bits 2-3 (which of the two video banks' writes are blocked).
void Lynx::bank48(uint8_t v) {
    bankData = v;
    uint8_t d = v ^ 0x31;
    wbyte = uint8_t((d & 0x0F) | ((port80 & 0x0C) << 3));
    uint8_t r = uint8_t((d & 0x70) | (port80 & 0x0C));
    auto set = [&](std::initializer_list<int> p) { int i = 0; for (int e : p) rdPage[i++] = e; };
    int e7 = (port58 & 0x10) ? 15 : 7;
    switch (r) {
        case 0x00: case 0x04: case 0x08: case 0x0C: case 0x10: case 0x14: case 0x18: case 0x1C:
            set({0, 1, 2, 3, 0, 1, 2, 7}); break;
        case 0x20: case 0x24: case 0x28: case 0x2C:
            set({8, 9, 10, 11, 12, 13, 14, e7}); break;
        case 0x30: case 0x34: case 0x38: case 0x3C:
            set({0, 1, 2, 11, 12, 13, 14, e7}); break;
        case 0x44: case 0x64:
            set({24, 25, 26, 27, 28, 29, 30, 31}); break;
        case 0x40: case 0x60: case 0x48: case 0x68: case 0x4C: case 0x6C:
            set({16, 17, 18, 19, 20, 21, 22, 23}); break;
        case 0x54: case 0x74:
            set({0, 1, 2, 27, 28, 29, 30, 31}); break;
        case 0x50: case 0x70: case 0x58: case 0x78: case 0x5C: case 0x7C:
            set({0, 1, 2, 19, 20, 21, 22, 23}); break;
    }
}

// The 128K: port 82h, the same lines in the other order, and bank 4.
void Lynx::bank128(uint8_t v) {
    bankData = v;
    uint8_t d = v ^ 0x8C;
    wbyte = uint8_t(((d >> 7) & 1) | (((d >> 6) & 1) << 1) | (((d >> 5) & 1) << 2) | (((d >> 4) & 1) << 3));
    uint8_t r = uint8_t((d >> 3 & 1) | ((d >> 2 & 1) << 1) | ((d >> 1 & 1) << 2) | ((d & 1) << 3));
    if (r & 2) r &= 7;                        // bank 1 wins over bank 4
    auto set = [&](std::initializer_list<int> p) { int i = 0; for (int e : p) rdPage[i++] = e; };
    int e7 = (port58 & 0x10) ? 15 : 7;
    switch (r) {
        case 0x00: case 0x01: set({0, 1, 2, 3, 4, 5, 6, 7}); break;
        case 0x02: case 0x0A: set({8, 9, 10, 11, 12, 13, 14, 15}); break;
        case 0x03: case 0x07: case 0x0B: case 0x0F: set({0, 1, 2, 11, 12, 13, 14, e7}); break;
        case 0x04: case 0x06: case 0x0C: case 0x0E: set({16, 17, 18, 19, 20, 21, 22, 23}); break;
        case 0x05: case 0x0D: set({0, 1, 2, 19, 20, 21, 22, 23}); break;
        case 0x08: set({32, 33, 34, 35, 36, 37, 38, 39}); break;
        case 0x09: set({0, 1, 2, 35, 36, 37, 38, 39}); break;
    }
}

uint8_t Lynx::read(uint16_t a) {
    int e = rdPage[a >> 13];
    if (e < 8) return rom[(e << 13) | (a & 0x1FFF)];
    return ram[(size_t(e) << 13) | (a & 0x1FFF)];
}

void Lynx::write(uint16_t a, uint8_t v) {
    if (wbyte & 1) ram[0x10000 + a] = v;
    if (is128()) {
        if (wbyte & 2) ram[0x20000 + a] = v;
        if (wbyte & 4) ram[0x30000 + a] = v;
        if (wbyte & 8) ram[0x40000 + a] = v;
        return;
    }
    // the 48K's video banks are 16K, seen four times over
    uint32_t o = a & 0x5FFF;
    if ((wbyte & 0x22) == 0x02) { ram[o | 0x20000] = v; ram[o | 0x22000] = v; ram[o | 0x28000] = v; ram[o | 0x2A000] = v; }
    if ((wbyte & 0x44) == 0x04) { ram[o | 0x30000] = v; ram[o | 0x32000] = v; ram[o | 0x38000] = v; ram[o | 0x3A000] = v; }
}

// ------------------------------------------------------------------ ports

bool Lynx::tapeLevel() const {
    if (tape.empty()) return false;
    int rate = is128() ? 8000 : 4000;
    size_t i = size_t(tapeCyc * rate / clock());
    return i < tape.size() && tape[i];
}

uint8_t Lynx::in(uint16_t port) {
    uint8_t p = port & 0xFF;
    if (model != 48 && (p & 0x7F) >= 0x50 && (p & 0x7F) <= 0x53) return fdc.read(p & 3);
    if (p == 0x80) {
        int line = (port >> 8) & 0x0F;
        if (line >= 10) return 0xFF;
        uint8_t v = lines[line];
        if (line == 0 && !is128() && (port80 & 0x02)) { v &= 0xFE; v |= tapeLevel() ? 0 : 1; }
        return v;
    }
    if (p == 0x82 && is128()) return uint8_t(0xFB | (tapeLevel() ? 4 : 0));
    if (p == 0x86) return 0;
    // The joystick ports (7Ah, 7Bh): up, down, left, right and fire (bit 5), low when pressed
    if ((p & 0x7E) == 0x7A) {
        uint8_t j = (p & 1) ? 0 : joy;
        return uint8_t(0xFF & ~(((j & JOY_UP) ? 1 : 0) | ((j & JOY_DOWN) ? 2 : 0) | ((j & JOY_LEFT) ? 4 : 0) |
                                ((j & JOY_RIGHT) ? 8 : 0) | ((j & JOY_FIRE) ? 0x20 : 0)));
    }
    // The Centronics port's status (7Ch): bit 0 BUSY (high: ready), 1 PE (high: paper), 2 SEL
    if ((p & 0x7F) == 0x7C) return 0xFF;
    if (p == 0x87) return crtcSel >= 12 && crtcSel < 18 ? crtc[crtcSel] : 0;
    return 0xFF;
}

void Lynx::out(uint16_t port, uint8_t v) {
    uint8_t p = port & 0xFF;
    if (model != 48 && (p & 0x7F) >= 0x54 && (p & 0x7F) <= 0x57) { fdc.write(p & 3, v); return; }
    if (model != 48 && (p & 0x7F) == 0x58) {
        bool rb = ((port58 ^ v) & 0x10) != 0;
        port58 = v;
        if (rb) rebank();
        int s = v & 3;
        fdc.drive = s < 2 ? &disks[s] : nullptr;
        fdc.side = (v >> 2) & 1;
        return;
    }
    if (!is128() && (p & 0x7F) == 0x7F) { bank48(v); return; }
    if ((p & 0x7F) == 0x7E) { printer.put(v); return; }                  // the Centronics port's data
    switch (p) {
        case 0x80: port80 = v; if (!is128()) rebank(); break;
        case 0x82: if (is128()) bank128(v); break;
        case 0x84: if (!motorOn()) dac = v & 0x3F; break;
        case 0x86: crtcSel = v & 0x1F; break;
        case 0x87: if (crtcSel < 18) crtc[crtcSel] = v; break;
    }
}

// ------------------------------------------------------------------ video

void Lynx::render() {
    std::fill(fb, fb + W * H, 0xFF000000u);
    int cols = std::min<int>(crtc[1], 64), rows = crtc[6] & 0x7F, ras = (crtc[9] & 0x1F) + 1;
    uint32_t ma0 = uint32_t(((crtc[12] & 0x3F) << 8) | crtc[13]);
    bool wide = cols > 32;                 // 64 columns: 512 dots; 32: 256, drawn twice
    int y = 0;
    for (int r = 0; r < rows && y < H; r++) {
        uint32_t ma = ma0 + uint32_t(r * cols);
        for (int ra = 0; ra < ras && y < H; ra++, y++) {
            uint32_t* out = fb + size_t(y) * W;
            uint32_t mem, red, blue, green;
            if (is128()) {
                mem = ((ma << 2) + uint32_t(ra << 6)) & 0x3FFF;
                red = 0x20000; blue = 0x24000; green = (port80 & 0x10) ? 0x2C000 : 0x28000;
            } else {
                mem = ((ma << 2) + uint32_t(ra << 5)) & 0x1FFF;
                red = 0x2C000; blue = 0x28000; green = (port80 & 0x10) ? 0x38000 : 0x3C000;
            }
            for (int x = 0; x < cols; x++) {
                uint32_t m = (mem + uint32_t(x)) & (is128() ? 0x3FFF : 0x1FFF);
                uint8_t rb = ram[red + m], bb = ram[blue + m], gb = ram[green + m];
                for (int b = 7; b >= 0; b--) {
                    uint32_t c = PALETTE[((bb >> b) & 1) << 2 | ((gb >> b) & 1) << 1 | ((rb >> b) & 1)];
                    if (wide) *out++ = c; else { *out++ = c; *out++ = c; }
                }
            }
        }
    }
}

// ------------------------------------------------------------------ running

int Lynx::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    const int ft = frameT();
    // the 6845's frame: VSYNC at the start of character row R7, for R3's high nibble of lines
    int ras = (crtc[9] & 0x1F) + 1;
    int total = (crtc[4] + 1) * ras + crtc[5];
    if (total < 100) total = 312;
    int vsLine = (crtc[7] & 0x7F) * ras;
    int vsLen = (crtc[3] >> 4) ? (crtc[3] >> 4) : 16;
    int vsAt = int(int64_t(ft) * vsLine / total);
    bool vsDone = vsAt >= ft;
    int n = std::min(maxSamples, SAMPLE_RATE / 50);
    int64_t samplesDone = 0;
    while (cpu.t < ft) {
        int32_t t0 = cpu.t;
        if (!vsDone && cpu.t >= vsAt) { vsDone = true; vsyncLeft = int(int64_t(ft) * vsLen / total); }
        bool intLine = vsyncLeft > 0 || !(lines[0] & 0x40);      // VSYNC, or ESC (the break key) held
        if (intLine && cpu.iff1 && !cpu.eiDelay) cpu.interrupt(0xFF);
        else cpu.step();
        int dt = cpu.t - t0;
        if (vsyncLeft > 0) vsyncLeft -= dt;
        fdc.tick(dt);
        if (tapeOn && motorOn()) tapeCyc += dt;
        // sound: the DAC, sampled
        int64_t want = int64_t(cpu.t) * n / ft;
        while (samplesDone < want && samplesDone < n) audio[samplesDone++] = int16_t((int(dac) - 32) * 600);
    }
    while (samplesDone < n) audio[samplesDone++] = int16_t((int(dac) - 32) * 600);
    cpu.t -= ft;
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ keyboard

void Lynx::setKey(int key, bool down) {
    if (key < 0 || key >= 80) return;
    uint8_t bit = uint8_t(1 << (key & 7));
    if (down) lines[key >> 3] &= uint8_t(~bit); else lines[key >> 3] |= bit;
}

namespace {
struct TypeKey { char c; int key; bool shift; };
// Letters type as capitals unshifted (the Lynx's own way round).
const TypeKey TYPE_KEYS[] = {
    {'\r', 9 * 8 + 3, false}, {'\n', 9 * 8 + 3, false}, {' ', 4 * 8 + 3, false},
    {'1', 0 * 8 + 0, false}, {'2', 2 * 8 + 0, false}, {'3', 1 * 8 + 0, false}, {'4', 1 * 8 + 1, false},
    {'5', 3 * 8 + 0, false}, {'6', 4 * 8 + 0, false}, {'7', 5 * 8 + 0, false}, {'8', 5 * 8 + 1, false},
    {'9', 6 * 8 + 0, false}, {'0', 7 * 8 + 0, false},
    {'!', 0 * 8 + 0, true}, {'"', 2 * 8 + 0, true}, {'#', 1 * 8 + 0, true}, {'$', 1 * 8 + 1, true},
    {'%', 3 * 8 + 0, true}, {'&', 4 * 8 + 0, true}, {'\'', 5 * 8 + 0, true}, {'(', 5 * 8 + 1, true}, {')', 6 * 8 + 0, true},
    {'C', 1 * 8 + 5, false}, {'D', 1 * 8 + 4, false}, {'X', 1 * 8 + 3, false}, {'E', 1 * 8 + 2, false},
    {'A', 2 * 8 + 5, false}, {'S', 2 * 8 + 4, false}, {'Z', 2 * 8 + 3, false}, {'W', 2 * 8 + 2, false}, {'Q', 2 * 8 + 1, false},
    {'F', 3 * 8 + 5, false}, {'G', 3 * 8 + 4, false}, {'V', 3 * 8 + 3, false}, {'T', 3 * 8 + 2, false}, {'R', 3 * 8 + 1, false},
    {'B', 4 * 8 + 5, false}, {'N', 4 * 8 + 4, false}, {'H', 4 * 8 + 2, false}, {'Y', 4 * 8 + 1, false},
    {'J', 5 * 8 + 5, false}, {'M', 5 * 8 + 3, false}, {'U', 5 * 8 + 2, false},
    {'K', 6 * 8 + 5, false}, {',', 6 * 8 + 3, false}, {'<', 6 * 8 + 3, true}, {'O', 6 * 8 + 2, false}, {'I', 6 * 8 + 1, false},
    {';', 7 * 8 + 5, false}, {'+', 7 * 8 + 5, true}, {'.', 7 * 8 + 3, false}, {'>', 7 * 8 + 3, true}, {'L', 7 * 8 + 2, false}, {'P', 7 * 8 + 1, false},
    {':', 8 * 8 + 5, false}, {'*', 8 * 8 + 5, true}, {'/', 8 * 8 + 3, false}, {'?', 8 * 8 + 3, true},
    {'[', 8 * 8 + 2, false}, {'^', 8 * 8 + 2, true}, {'@', 8 * 8 + 1, false}, {'\\', 8 * 8 + 1, true},
    {'-', 8 * 8 + 0, false}, {'=', 8 * 8 + 0, true}, {']', 9 * 8 + 1, false},
};
}

void Lynx::typeStep() {
    if (typeWait > 0) { typeWait--; return; }
    if (typeKey >= 0) {
        setKey(typeKey, false);
        if (typeShift) setKey(KEY_SHIFT, false);
        typeKey = -1; typeWait = 2;
        return;
    }
    while (!typeQueue.empty()) {
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        bool lower = c >= 'a' && c <= 'z';
        if (lower) c = char(c - 32);
        for (auto& k : TYPE_KEYS) {
            if (k.c != c) continue;
            typeKey = k.key; typeShift = k.shift || lower;
            if (typeShift) setKey(KEY_SHIFT, true);
            setKey(typeKey, true);
            typeWait = 3;
            return;
        }
    }
}

// ------------------------------------------------------------------ tapes and discs

// A .TAP as the signal on tape: for each file, the lead-in, A5h, the name in
// quotes (if it has one), a second lead-in and A5h, then the file itself.
std::vector<uint8_t> Lynx::makeTape(const uint8_t* b, size_t n, std::string& firstName, char& firstType) const {
    std::vector<uint8_t> s;
    auto bit = [&](bool one) { int k = one ? 4 : 2; s.insert(s.end(), size_t(k), 1); s.insert(s.end(), size_t(k), 0); };
    auto byte = [&](uint8_t v) { for (int i = 7; i >= 0; i--) bit((v >> i) & 1); };
    auto lead = [&]() { for (int i = 0; i < 555; i++) byte(0); byte(0xA5); };
    s.insert(s.end(), 4000, 0);
    size_t i = 0;
    firstName.clear(); firstType = 0;
    while (i < n) {
        lead();
        while (i < n && b[i] == 0xA5) i++;
        if (i < n && b[i] == 0x22) {
            std::string name;
            byte(b[i++]);
            while (i < n && b[i] != 0x22) { name += char(b[i]); byte(b[i++]); }
            if (i < n) byte(b[i++]);
            if (firstName.empty() && !firstType) { firstName = name; firstType = i < n ? char(b[i]) : 'B'; }
            lead();
        }
        if (i >= n) break;
        size_t size = 0;
        switch (b[i]) {
            case 'A': size = i + 4 < n ? 5 + size_t(b[i + 3] | b[i + 4] << 8) + 12 : n - i; break;
            case 'B': size = i + 2 < n ? 3 + size_t(b[i + 1] | b[i + 2] << 8) + 3 : n - i; break;
            case 'M': size = i + 2 < n ? 3 + size_t(b[i + 1] | b[i + 2] << 8) + 7 : n - i; break;
            default: size = n - i; break;
        }
        for (size_t k = 0; k < size && i < n; k++) byte(b[i++]);
        while (i < n && b[i] == 0) i++;
        s.insert(s.end(), 2000, 0);
    }
    return s;
}

bool Lynx::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "tap") {
        std::string name; char type = 'B';
        tape = makeTape(data, len, name, type);
        tapeCyc = 0; tapeOn = true;
        if (autoStart) {
            reset();
            tapeOn = true;
            // after the sign-on, LOAD "name" (MLOAD for machine code)
            typeQueue = std::string(type == 'M' ? "MLOAD \"" : "LOAD \"") + name + "\"\r";
            typeWait = 100;
        }
        return true;
    }
    if (ext == "ldf") {
        if (model == 48) { model = 96; }
        if (!driveLoad(0, data, len, ext, err)) return false;
        if (autoStart) {
            reset();
            typeQueue = "XROM\rEXT DIR\r";
            typeWait = 100;
        }
        return true;
    }
    err = "The Lynx takes .TAP tapes and .LDF discs";
    return false;
}

bool Lynx::driveLoad(int d, const uint8_t* data, size_t len, const std::string&, std::string& err) {
    if (d < 0 || d > 1) { err = "The Lynx has two drives"; return false; }
    WdDisk k;
    if (len == 204800) { k.tracks = 40; k.sides = 1; }
    else if (len == 409600) { k.tracks = 40; k.sides = 2; }
    else if (len == 819200) { k.tracks = 80; k.sides = 2; }
    else { err = "Not a Lynx disc image (200K, 400K or 800K)"; return false; }
    k.sectors = 10; k.secSize = 512; k.firstSector = 1;
    k.data.assign(data, data + len);
    disks[d] = std::move(k);
    return true;
}

std::vector<uint8_t> Lynx::driveImage(int d) { return d >= 0 && d < 2 ? disks[d].data : std::vector<uint8_t>{}; }

void Lynx::driveEject(int d) { if (d >= 0 && d < 2) disks[d] = WdDisk(); }

// ------------------------------------------------------------------ options and state

void Lynx::setOption(int id, int value) {
    if (id == OPT_MODEL && (value == 48 || value == 96 || value == 128) && value != model) {
        model = value;
        reset();
    }
}

int Lynx::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return driveLoaded(0);
        case OPT_DISK_MODIFIED: return driveModified(0);
    }
    return 0;
}

std::vector<uint8_t> Lynx::saveState() {
    StateWriter w;
    w.u8('L'); w.u8('Y'); w.u8('N'); w.u8(1);
    w.u8(MACHINE_LYNX);
    w.u8(uint8_t(model));
    w.cpu(cpu);
    w.u8(bankData); w.u8(port58); w.u8(port80);
    w.u8(crtcSel); w.bytes(crtc, sizeof crtc);
    w.u32(uint32_t(vsyncLeft));
    w.u8(dac);
    w.u32(uint32_t(tapeCyc)); w.u8(tapeOn);
    w.u8(fdc.track); w.u8(fdc.sector);
    w.bytes(ram.data(), ram.size());
    return w.v;
}

bool Lynx::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'L' || r.u8() != 'Y' || r.u8() != 'N' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_LYNX) return false;
    int m = r.u8();
    if (m != 48 && m != 96 && m != 128) return false;
    if (m != model) { model = m; reset(); }
    r.cpu(cpu);
    uint8_t bd = r.u8(); port58 = r.u8(); port80 = r.u8();
    crtcSel = r.u8(); r.bytes(crtc, sizeof crtc);
    vsyncLeft = int(r.u32());
    dac = r.u8();
    tapeCyc = int64_t(r.u32()); tapeOn = r.u8();
    fdc.track = r.u8(); fdc.sector = r.u8();
    r.bytes(ram.data(), ram.size());
    if (is128()) bank128(bd); else bank48(bd);
    return r.ok;
}
