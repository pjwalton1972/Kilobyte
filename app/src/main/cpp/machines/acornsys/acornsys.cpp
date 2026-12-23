// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "acornsys.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>

namespace {

constexpr int SECTOR = 256, TRACK = 10 * SECTOR, MOST = 80 * TRACK;
constexpr uint32_t RGB[8] = {0xFF000000, 0xFFFF0000, 0xFF00FF00, 0xFFFFFF00, 0xFF0000FF, 0xFFFF00FF, 0xFF00FFFF, 0xFFFFFFFF};

}  // namespace

AcornSystem::AcornSystem(const uint8_t* roms, size_t len) : cpu(this) {
    std::vector<uint8_t> r(ROM_LEN, 0);
    memcpy(r.data(), roms, std::min(len, r.size()));
    const uint8_t* p = r.data();
    memcpy(dos3, p, 0x1000); memcpy(dos5, p + 0x1000, 0x1000); memcpy(chars, p + 0x2000, 0x800);
    memcpy(basic, p + 0x2800, 0x1000); memcpy(fp, p + 0x3800, 0x1000); memcpy(font, p + 0x4800, FONT);
    fdc.image = &disc[0];
    fdc.sector = [this](int d, int t, int side, int s) {
        if (!ok(d) || disc[d].empty() || side || t >= 80 || s >= 10) return -1;
        fdc.image = &disc[d];
        busyDrive = d;
        return t * TRACK + s * SECTOR;
    };
    fdc.ready = [this](int d) { return ok(d) && !disc[d].empty(); };
    fdc.written = [this] { modified[busyDrive] = true; };
    powerOn();
}

void AcornSystem::powerOn() {
    for (size_t i = 0; i < sizeof ram; i++) ram[i] = (i & 0x80) ? 0xFF : 0x00;
    // System BASIC and its floating point routines, as if they'd been loaded from
    // their disc already: GO C2B2 starts it. (It's RAM: other programs can go there.)
    memcpy(ram + 0xC000, basic, 0x1000);
    memcpy(ram + 0xD000, fp, 0x1000);
    reset();
}

void AcornSystem::reset() {
    memset(insOut, 0, sizeof insOut); memset(insDdr, 0, sizeof insDdr);
    via.reset();
    vib.reset();
    vib.inA = 0x7F;                        // PA7: the printer isn't busy
    fdc.reset();
    held.clear();
    keyDown = shift = ctrl = rept = false;
    repeatWait = repeatStep = 0;
    typeStage = 0;
    cpu.irqLine = false;
    cpu.reset();
}

// ------------------------------------------------------------------ memory

uint8_t AcornSystem::keyPort() {
    portReads++;
    // (With no key down the code lines rest high. The DOS looks at bit 6 as it starts:
    // SPACE, held during BREAK, has it low, and runs the disc's BOOT file.)
    return keyDown ? uint8_t((keyCode & 0x7F) | (strobe() ? 0 : 0x80)) : 0xFF;
}

uint8_t AcornSystem::insPins(int p) {
    uint8_t in = p ? keyPort() : 0xFF;
    return uint8_t((in & ~insDdr[p]) | (insOut[p] & insDdr[p]));
}

uint8_t AcornSystem::read(uint16_t a) {
    if (a >= 0xF000) return (model == 5 ? dos5 : dos3)[a & 0xFFF];
    if (a >= 0x2000) return a < 0xE000 ? ram[a] : 0;
    if (a < 0x400) return ram[a];
    if (a >= 0xE00 && a < 0x1000) {
        if (model == 5) {
            if ((a & 15) == 1 || (a & 15) == 15) via.inA = keyPort();
            return via.read(a & 15);
        }
        if (a & 0x80) return insRam[a & 0x7F];
        int r = a & 0x7F;
        if (r < 0x10) return (insPins(r >> 3) >> (r & 7)) & 1 ? 0x80 : 0;
        return r == 0x20 ? insPins(0) : r == 0x21 ? insPins(1) : 0;
    }
    if (a >= 0xC00 && a < 0xD00) return vib.read(a & 15);
    if (a >= 0xA00 && a < 0xC00) return a & 4 ? fdc.read(4) : (a & 0x1F8) ? 0 : fdc.read(a & 3);
    if (model == 5) {
        if (a >= 0x1000 && a < 0x1800) return ram[a];
        if (a >= 0x1840 && a < 0x1880) return (a & 1) && crtcSel >= 12 && crtcSel < 18 ? crtc[crtcSel] : 0;
    } else {
        if (a < 0x800) return ram[a];
        if (a == 0x801) return crtcSel >= 12 && crtcSel < 18 ? crtc[crtcSel] : 0;
    }
    return 0;                              // an empty slot: the DOS looks for cards this way
}

void AcornSystem::write(uint16_t a, uint8_t v) {
    if (a >= 0x2000) { if (a < 0xE000) ram[a] = v; return; }
    if (a < 0x400) { ram[a] = v; return; }
    if (a >= 0xE00 && a < 0x1000) {
        if (model == 5) { via.write(a & 15, v); return; }
        if (a & 0x80) { insRam[a & 0x7F] = v; return; }
        int r = a & 0x7F;
        if (r < 0x20) {
            uint8_t bit = uint8_t(1 << (r & 7)), &o = insOut[(r >> 3) & 1];
            if (r & 0x10) o |= bit; else o &= uint8_t(~bit);
        } else if (r < 0x22) insOut[r & 1] = v;
        else if (r < 0x24) insDdr[r & 1] = v;
        return;
    }
    if (a >= 0xC00 && a < 0xD00) {
        bool strobed = !vib.ca2High();
        vib.write(a & 15, v);
        if ((a & 15) == 12 && strobed && vib.ca2High()) { printer.put(vib.outA() & 0x7F); vib.flagCA1(); }
        return;
    }
    if (a >= 0xA00 && a < 0xC00) { if (a & 4) fdc.write(4, v); else if (!(a & 0x1F8)) fdc.write(a & 3, v); return; }
    bool sel = false, reg = false;
    if (model == 5) {
        if (a >= 0x1000 && a < 0x1800) { ram[a] = v; return; }
        if (a >= 0x1840 && a < 0x1880) { sel = !(a & 1); reg = a & 1; }
    } else {
        if (a < 0x800) { ram[a] = v; return; }
        sel = a == 0x800; reg = a == 0x801;
    }
    if (sel) crtcSel = v & 31;
    if (reg && crtcSel < 16) {
        static const uint8_t MASK[16] = {0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x1F, 0x7F, 0x7F, 0xFF, 0x1F, 0x7F, 0x1F, 0x3F, 0xFF, 0x3F, 0xFF};
        crtc[crtcSel] = v & MASK[crtcSel];
    }
}

// ------------------------------------------------------------------ the picture

// A row of teletext: each byte of the font holds how bright a dot is, 0 to 30.
void AcornSystem::teletextRow(uint32_t* px, int row, int ma) {
    // Double height characters take their lower halves from the next row, so a
    // row's part in them depends on the rows above.
    bool lower = false;
    for (int r = 0; r < row; r++) {
        bool any = false;
        for (int c = 0; c < crtc[1] && c < 40; c++) any = any || (ram[0x400 + ((ma - (row - r) * crtc[1] + c) & 0x3FF)] & 0x7F) == 13;
        lower = any && !lower;
    }
    int col = 7, bg = 0, bank = 0, heldBank = 0;
    bool gfx = false, sep = false, dbl = false, flash = false, hold = false, flashOn = (frames & 63) >= 16;
    uint8_t heldCh = 0x20;
    for (int c = 0; c < crtc[1] && c < 40; c++) {
        uint8_t ch = ram[0x400 + ((ma + c) & 0x3FF)] & 0x7F, show = ch;
        int showBank = bank, showCol = col;
        bool showDbl = dbl, showFlash = flash, holdEnds = false;
        if (ch < 0x20) {
            if (ch == 9) flash = showFlash = false;
            else if (ch == 12) { if (dbl) heldCh = 0x20; dbl = showDbl = false; }
            else if (ch == 28) bg = 0;
            else if (ch == 29) bg = col;
            else if (ch == 25) { sep = false; if (gfx) bank = 1; }
            else if (ch == 26) { sep = true; if (gfx) bank = 2; }
            else if (ch == 24) showCol = col = bg;
            else if (ch == 30) hold = true;
            else if (ch == 31) holdEnds = true;
            if (hold && gfx) { show = heldCh; showBank = heldBank; } else show = 0x20;
            if (ch >= 1 && ch <= 7) { gfx = false; col = ch; bank = 0; heldCh = 0x20; }
            else if (ch >= 17 && ch <= 23) { gfx = true; col = ch & 7; bank = sep ? 2 : 1; }
            else if (ch == 8) flash = true;
            else if (ch == 13) { if (!dbl) heldCh = 0x20; dbl = true; }
        } else if (gfx && (ch & 0x20)) { heldCh = ch; heldBank = bank; }
        if ((showFlash && !flashOn) || (lower && !showDbl)) show = 0x20;
        if (show < 0x20) show = 0x20;
        uint32_t f = RGB[showCol & 7], b = RGB[bg & 7];
        for (int y = 0; y < 10; y++) {
            const uint8_t* g = font + (showBank * 96 + show - 0x20) * 160 + (showDbl ? (y >> 1) + (lower ? 5 : 0) : y) * 16;
            uint32_t* o = px + y * W3 + c * 16;
            for (int x = 0; x < 16; x++) {
                int k = std::min<int>(g[x], 30);
                uint32_t v = 0xFF000000;
                for (int s = 0; s < 24; s += 8) {
                    int p = (b >> s) & 0xFF, q = (f >> s) & 0xFF;
                    v |= uint32_t(p + (q - p) * k / 30) << s;
                }
                o[x] = v;
            }
        }
        if (holdEnds) hold = false;
    }
}

void AcornSystem::render(uint32_t* px) {
    const int w = width();
    std::fill(px, px + w * H, 0xFF000000u);
    const bool eighty = model == 5;
    const int cols = std::min<int>(crtc[1], eighty ? 80 : 40), cell = eighty ? 6 : 16;
    const int lines = (crtc[8] & 3) == 3 ? (crtc[9] + 2) / 2 : crtc[9] + 1, step = (crtc[8] & 3) == 3 ? 2 : 1;
    const int rows = std::min<int>(crtc[6], lines ? 250 / lines : 0);
    const int start = (crtc[12] << 8) | crtc[13], cursor = ((crtc[14] << 8) | crtc[15]) & 0x3FFF;
    const int blink = (crtc[10] >> 5) & 3;
    const bool cursorOn = blink == 0 || (blink == 2 && (frames & 8)) || (blink == 3 && (frames & 16));
    for (int r = 0; r < rows; r++) {
        int ma = start + r * crtc[1];
        uint32_t* o = px + (TOP + r * lines) * w + (eighty ? LEFT5 : LEFT3);
        if (!eighty) teletextRow(o, r, ma);
        else for (int c = 0; c < cols; c++) {
            const uint8_t* g = chars + (ram[0x1000 + ((ma + c) & 0x7FF)] & 0x7F) * 16;
            for (int y = 0; y < lines; y++) for (int x = 0; x < 6; x++) o[y * w + c * 6 + x] = (g[y & 15] >> (7 - x)) & 1 ? 0xFFFFFFFFu : 0xFF000000u;
        }
        int at = (cursor - ma) & 0x3FFF;
        if (cursorOn && at < cols)
            for (int y = 0; y < lines; y++) {
                if (y * step < (crtc[10] & 31) || y * step > crtc[11]) continue;
                for (int x = 0; x < cell; x++) o[y * w + at * cell + x] ^= 0x00FFFFFF;
            }
    }
}

std::string AcornSystem::textForTest() const {
    std::string s;
    int start = (crtc[12] << 8) | crtc[13];
    for (int r = 0; r < crtc[6]; r++) {
        std::string l;
        for (int c = 0; c < crtc[1]; c++) {
            uint8_t v = (model == 5 ? ram[0x1000 + ((start + r * crtc[1] + c) & 0x7FF)] : ram[0x400 + ((start + r * crtc[1] + c) & 0x3FF)]) & 0x7F;
            l += v < 0x20 || v == 0x7F ? ' ' : char(v);
        }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ the keyboard

uint8_t AcornSystem::ascii(int key) const {
    if (key >= 0xC0 && key < 0xE0) return uint8_t(key & 0x1F);
    if (key < 0x20 || key == 0x20 || key == 0x7F) return uint8_t(key);
    uint8_t c = uint8_t(key);
    if (key >= 'A' && key <= 'Z') {
        if (ctrl) return c & 0x1F;
        return (caps || shift) ? c : uint8_t(c | 0x20);
    }
    if (shift) {
        static const char PAIRS[] = "1!2\"3#4$5%6&7'8(9):*-=;+,<.>/?^~@`[{]}\\|";
        for (const char* p = PAIRS; *p; p += 2) if (*p == key) c = uint8_t(p[1]);
    }
    return ctrl ? uint8_t(c & 0x1F) : c;
}

void AcornSystem::setKey(int key, bool down) {
    if (key == KEY_BREAK) { if (down && !breakHeld) reset(); breakHeld = down; return; }
    if (key == KEY_SHIFT) { shift = down; return; }
    if (key == KEY_CTRL) { ctrl = down; return; }
    if (key == KEY_CAPS) { if (down) caps = !caps; return; }
    if (key == KEY_REPT) { rept = down; return; }
    if (key < 0 || key > 0xDF) return;
    auto it = std::find(held.begin(), held.end(), key);
    if (down) {
        if (it != held.end()) return;
        held.push_back(key);
        keyCode = ascii(key);
        keyDown = false;                    // a new key makes a new strobe, after a look without one
        repeatWait = 0;
    } else if (it != held.end()) {
        held.erase(it);
        if (held.empty()) keyDown = false;
    }
    if (model == 5) via.setCA1(!strobe());
}

// Each frame: the strobe of a new key, and the encoder's repeat after half a second.
void AcornSystem::keyFrame() {
    if (!held.empty()) {
        keyDown = true;
        repeatWait++;
        repeatStep = repeatWait > 25 || (rept && repeatWait > 4) ? repeatStep + 1 : 0;
    } else if (typeStage != 1) { keyDown = false; repeatStep = 0; }
    if (model == 5) via.setCA1(!strobe());
}

// Typing: the next key only goes down once the software has looked and seen none.
void AcornSystem::typeStep() {
    if (typeWait > 0) { typeWait--; return; }
    if (typeStage == 1) { if (portReads > 0) { keyDown = false; typeStage = 2; portReads = 0; typeWait = 1; } return; }
    if (typeQueue.empty()) { typeStage = 0; return; }
    if (typeStage == 2 && portReads == 0) return;
    if (fdc.busy() && (fdc.status & 0x80)) return;
    keyCode = uint8_t(typeQueue[0]) & 0x7F;
    typeQueue.erase(0, 1);
    keyDown = true; repeatStep = 0;
    typeStage = 1; portReads = 0; typeWait = 1;
}

// ------------------------------------------------------------------ running

int AcornSystem::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    if (typeStage || !typeQueue.empty()) typeStep(); 
    if (!typeStage) keyFrame();
    const int perFrame = model == 5 ? 40000 : 20000, half = model == 5 ? 1 : 2;
    int left = perFrame;
    while (left > 0) {
        cpu.irqLine = vib.irq() || (model == 5 && via.irq());
        int c = cpu.step();
        left -= c;
        bool was = fdc.irq();
        for (int i = c * half; i > 0; i--) {
            fdc.tick();
            if (fdc.irq() && !was) cpu.nmi();
            was = fdc.irq();
        }
        if (model == 5) { viaHalf += c; via.tick(viaHalf >> 1); vib.tick(viaHalf >> 1); viaHalf &= 1; }
        else vib.tick(c);
    }
    frames++;
    render(pixels);
    sampleAcc += double(SAMPLE_RATE) / 50;                // (there's nothing to hear: neither has a speaker)
    int n = std::min(int(sampleAcc), maxSamples);
    sampleAcc -= int(sampleAcc);
    memset(audio, 0, size_t(n) * sizeof *audio);
    return n;
}

bool AcornSystem::driveLoad(int d, const uint8_t* data, size_t len, const std::string&, std::string& err) {
    if (!ok(d)) { err = "The Acorn System has two drives"; return false; }
    if (len < 2 * SECTOR || len > size_t(MOST)) { err = "Not an Acorn DOS disc: a single-sided .SSD of 40 or 80 tracks"; return false; }
    disc[d].assign(data, data + len);
    modified[d] = false;
    return true;
}

bool AcornSystem::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) {
        // Start the disc's !BOOT or its only program; otherwise show what's on it.
        auto& img = disc[0];
        int files = img[0x105] / 8;
        std::string cmd = "CAT\r";
        for (int i = 0; i < files && i < 31; i++) {
            std::string name;
            for (int k = 0; k < 7; k++) { char c = char(img[size_t(8 + i * 8 + k)] & 0x7F); if (c > ' ') name += c; }
            const uint8_t* at = &img[size_t(0x108 + i * 8)];
            bool program = (at[2] | at[3] << 8) == 0xC2B2 && at[1] < 0xC0;          // SAVEd by System BASIC
            if (files == 1 || name == "!BOOT") cmd = program ? "GO C2B2\rLOAD \"" + name + "\"\rRUN\r" : name + "\r";
        }
        powerOn();
        typeQueue = cmd;
        typeWait = 50;
    }
    return true;
}

void AcornSystem::setOption(int id, int value) {
    if (id == OPT_MODEL && (value == 3 || value == 5) && value != model) { model = value; powerOn(); }
}

int AcornSystem::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return driveLoaded(0);
        case OPT_DISK_MODIFIED: return modified[0];
        case OPT_DRIVE_BUSY: return fdc.busy();
        case OPT_LEDS: return caps ? 2 : 0;
        default: return 0;
    }
}

// ------------------------------------------------------------------ state

std::vector<uint8_t> AcornSystem::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_ACORNSYS); w.u8(uint8_t(model));
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.bytes(ram, sizeof ram);
    w.bytes(insOut, 2); w.bytes(insDdr, 2); w.bytes(insRam, sizeof insRam);
    w.u8(crtcSel); w.bytes(crtc, sizeof crtc);
    w.u8(caps);
    via.save(w); vib.save(w);
    std::vector<uint8_t> f;
    fdc.save(f);
    w.u32(uint32_t(f.size())); w.bytes(f.data(), f.size());
    return w.v;
}

bool AcornSystem::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1 || r.u8() != MACHINE_ACORNSYS) return false;
    int mdl = r.u8();
    if (mdl != 3 && mdl != 5) return false;
    model = mdl;
    reset();
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    r.bytes(ram, sizeof ram);
    r.bytes(insOut, 2); r.bytes(insDdr, 2); r.bytes(insRam, sizeof insRam);
    crtcSel = r.u8(); r.bytes(crtc, sizeof crtc);
    caps = r.u8();
    via.load(r); vib.load(r);
    uint32_t n = r.u32();
    if (!r.ok || r.i + n > r.n || !fdc.load(r.p + r.i, n)) return false;
    typeQueue.clear();
    return true;
}
