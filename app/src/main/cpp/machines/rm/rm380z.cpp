// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "rm380z.h"
#include "rmdisk.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr int LINE_T = 256;                  // 64 us at 4 MHz
constexpr int LINES = 312;
constexpr int FRAME_T = LINE_T * LINES;      // 50.08 Hz
constexpr uint32_t PAL[3] = {0xFF000000, 0xFFC0C0C0, 0xFFFFFFFF};
}

Rm380z::Rm380z(const uint8_t* rom, size_t romLen) : cpu(this) {
    size_t o = 0;
    auto take = [&](uint8_t* d, size_t n) { if (o < romLen) memcpy(d, rom + o, std::min(n, romLen - o)); o += n; };
    take(cos, sizeof cos);
    take(cosExt, sizeof cosExt);
    take(rom1c, sizeof rom1c);
    take(chargen, sizeof chargen);
    fdc.indexCycles = 800000;                  // 300 rpm at 4 MHz
    reset();
}

void Rm380z::reset() {
    cpu.reset();
    port0 = 0; kbd = 0; port1 = 0; fbfd = 0; fbfe = 0; scroll = 0;
    charRow = charSel = 0;
    eighty = true;
    nmiCount = 0;
    memset(chars, 0x80, sizeof chars);
    memset(attrs, 0, sizeof attrs);
    memset(udc, 0, sizeof udc);
    fdc.reset();
    fdc.drive = nullptr;
    selected = -1;
    speaker = false;
}

// ------------------------------------------------------------------ memory

uint8_t Rm380z::read(uint16_t a) {
    if (a >= 0xE000) {
        if (a < 0xF000) return cos[a - 0xE000];
        if (a < 0xF600) return vramRead(a - 0xF000);
        if (a < 0xFA00) return cosExt[a - 0xF600];
        if (a < 0xFB00) return ramFA[a - 0xFA00];
        if (a < 0xFC00) return portRead(a & 0xFF);
        return ramFC[a - 0xFC00];
    }
    if (portsHigh()) return ram[a];
    // COS's start-up map: its ROM at 0000h, the ports at 1BFCh, more ROM at
    // 1C00h, and the first row of RAM moved up to 4000h.
    if (a < 0x1000) return cos[a];
    if (a >= 0x1BFC && a < 0x1C00) return portRead(0xFC + (a & 3));
    if (a >= 0x1C00 && a < 0x1E00) return rom1c[a - 0x1C00];
    if (a >= 0x4000) return ram[a - 0x4000];
    return ram[a];
}

void Rm380z::write(uint16_t a, uint8_t v) {
    if (a >= 0xE000) {
        if (a < 0xF000) return;
        if (a < 0xF600) { vramWrite(a - 0xF000, v); return; }
        if (a < 0xFA00) return;
        if (a < 0xFB00) { ramFA[a - 0xFA00] = v; return; }
        if (a < 0xFC00) { portWrite(a & 0xFF, v); return; }
        ramFC[a - 0xFC00] = v;
        return;
    }
    if (portsHigh()) { ram[a] = v; return; }
    if (a < 0x1000) return;
    if (a >= 0x1BFC && a < 0x1C00) { portWrite(0xFC + (a & 3), v); return; }
    if (a >= 0x1C00 && a < 0x1E00) return;
    if (a >= 0x4000) { ram[a - 0x4000] = v; return; }
    ram[a] = v;
}

uint8_t Rm380z::in(uint16_t port) {
    int p = port & 0xFF;
    if ((p & 0xDC) == 0xC0) return uint8_t(fdc.read(p & 3) ^ 0xFF);   // FD1771 (its bus is inverted)
    return 0xFF;
}

void Rm380z::out(uint16_t port, uint8_t v) {
    int p = port & 0xFF;
    if ((p & 0xDC) == 0xC0) { fdc.write(p & 3, uint8_t(v ^ 0xFF)); return; }
    if ((p & 0xDC) == 0xC4) {
        // disc control: bit 0 drive 0, bit 1 drive 1, bit 4 the side
        selected = (v & 1) ? 0 : (v & 2) ? 1 : -1;
        fdc.drive = selected >= 0 ? &disks[selected] : nullptr;
        fdc.side = (v >> 4) & 1;
        bool eight = selected >= 0 && disks[selected].tracks >= 77;
        fdc.cyclesPerByte = eight ? 128 : 256;
        return;
    }
}

// ------------------------------------------------------------------ ports at FBFCh

uint8_t Rm380z::portRead(int off) {
    switch (off) {
        case 0xFC: return kbd;
        case 0xFD:
            if (port0 & 0x08) {
                // the character generator, a row of a character
                if (charSel >= 128) return udc[(charSel & 0x7F) * 16 + (charRow & 15)];
                return chargen[charSel * 16 + (charRow & 15)];
            }
            return 0;
        case 0xFE: {
            uint8_t v = port1;
            int t = int(now() % FRAME_T);
            if (t / LINE_T >= 240) v |= 0x40;            // frame blanking
            if (t % LINE_T >= 160) v |= 0x80;            // line blanking
            return v;
        }
        default: return 0xFF;
    }
}

void Rm380z::portWrite(int off, uint8_t v) {
    switch (off) {
        case 0xFC:
            // bit 0 low clears the keyboard latch, bit 1 high resets the
            // front panel's step counter, bit 5 80 columns, bit 6 attributes,
            // bit 7 the normal map (RAM from 0000h)
            if (!(v & 1)) { kbd = 0; port1 &= ~1; }
            if (v & 2) nmiCount = 0;
            port0 = v;
            eighty = v & 0x20;
            break;
        case 0xFD:
            if (port0 & 0x08) {
                if (charSel >= 128) udc[(charSel & 0x7F) * 16 + (charRow & 15)] = v;
            } else {
                if (!(port0 & 0x10)) scroll = v & 0x1F;
                speaker = v & 0x40;
                fbfd = v;
            }
            break;
        case 0xFE:
            if (!(port0 & 0x04)) charRow = v;
            else if (port0 & 0x08) charSel = v;
            fbfe = v;
            break;
        default: break;
    }
}

// ------------------------------------------------------------------ video

bool Rm380z::rowCol(int off, int& row, int& col) const {
    if (eighty) { col = off & 0x7F; row = (off >> 7) | ((fbfe & 0x0F) << 1); }
    else { col = off & 0x3F; row = off >> 6; }
    if (row >= 24 || col >= (eighty ? 80 : 40)) return false;
    row = (row + scroll) % 24;
    return true;
}

uint8_t Rm380z::vramRead(int off) {
    int r, c;
    if (!rowCol(off, r, c)) return 0;
    return (port0 & 0x40) ? attrs[r][c] : chars[r][c];
}

void Rm380z::vramWrite(int off, uint8_t v) {
    int r, c;
    if (!rowCol(off, r, c)) return;
    if (port0 & 0x40) attrs[r][c] = v;
    else { chars[r][c] = v; attrs[r][c] = 0; }
}

void Rm380z::render() {
    const int cols = eighty ? 80 : 40, cw = eighty ? 1 : 2;
    for (int i = 0; i < W * H; i++) fb[i] = PAL[0];
    for (int row = 0; row < 24; row++) {
        int vr = (row + scroll) % 24;
        for (int col = 0; col < cols; col++) {
            uint8_t ch = chars[vr][col], at = attrs[vr][col];
            bool under = at & 2, dim = at & 4, rev = at & 8;
            int pos = (ch & 0x7F) * 16;
            for (int r = 0; r < 10; r++, pos++) {
                if (under && r == 8) pos += 2;
                uint8_t bits = ch < 128 ? chargen[pos & 0x7FF] : udc[pos & 0x7FF];
                uint32_t* line = fb + (row * 10 + r) * W + col * 8 * cw;
                for (int x = 0; x < 8; x++, bits <<= 1) {
                    int v = (bits & 0x80) ? 2 : 0;
                    if (rev) v = v ? 0 : 1;
                    if (dim && v) v = 1;
                    for (int k = 0; k < cw; k++) line[x * cw + k] = PAL[v];
                }
            }
        }
    }
}

std::string Rm380z::screenText() const {
    std::string s;
    const int cols = eighty ? 80 : 40;
    for (int row = 0; row < 24; row++) {
        std::string l;
        for (int c = 0; c < cols; c++) {
            uint8_t ch = chars[(row + scroll) % 24][c];
            l += (ch >= 32 && ch < 127) ? char(ch) : ' ';
        }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ running

int Rm380z::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    const double perT = double(SAMPLE_RATE) / CLOCK;
    int n = 0;
    while (cpu.t < FRAME_T) {
        int32_t t0 = cpu.t;
        cpu.step();
        // one wait state on every memory cycle: about a quarter more time
        cpu.t += (cpu.t - t0 + 2) / 4;
        int dt = cpu.t - t0;
        // the front panel's single step: an NMI on the eighth instruction
        // while bit 1 of port 0 is low
        if (!(port0 & 2) && ++nmiCount == 8) cpu.nmi();
        fdc.tick(dt);
        sampleAcc += dt * perT;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            level += ((speaker ? 6000.0 : -6000.0) - level) * 0.5;
            if (n < maxSamples) audio[n++] = int16_t(level);
        }
    }
    cpu.t -= FRAME_T;
    base += FRAME_T;
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ keyboard

void Rm380z::keyIn(uint8_t c) { kbd = c; port1 |= 1; }

void Rm380z::setKey(int key, bool down) {
    if (key == KEY_SHIFT) { shift = down; return; }
    if (key == KEY_CTRL) { ctrl = down; return; }
    if (!down) return;
    if (key == KEY_CAPS) { caps = !caps; return; }
    if (key >= KEY_UP && key <= KEY_LEFT) {
        static const uint8_t codes[4] = {0x0B, 0x0A, 0x09, 0x08};
        keyIn(codes[key - KEY_UP]);
        return;
    }
    if (key < 0 || key >= 0x80) return;
    int c = key;
    if (c >= 'A' && c <= 'Z') { if (!(shift || caps)) c += 32; }
    else if (c >= 'a' && c <= 'z') { if (shift || caps) c -= 32; }
    else if (shift) {
        static const char from[] = "1234567890-=`[]\\;',./", to[] = "!\"#$%^&*()_+~{}|:@<>?";
        if (const char* p = strchr(from, c)) c = to[p - from];
    }
    if (ctrl) c &= 0x1F;
    keyIn(uint8_t(c));
}

void Rm380z::typeStep() {
    if (typeWait > 0) { typeWait--; return; }
    if (typeQueue.empty() || (port1 & 1)) return;
    char c = typeQueue[0];
    typeQueue.erase(0, 1);
    if (c == '\n') c = '\r';
    keyIn(uint8_t(c));
    typeWait = 2;
}

// ------------------------------------------------------------------ discs

bool Rm380z::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d > 1) { err = "The 380Z has two drives"; return false; }
    WdDisk k;
    int mode;
    if (!rmdisk::load(k, data, len, ext, mode, err)) return false;
    disks[d] = std::move(k);
    imdMode[d] = mode;
    return true;
}

std::vector<uint8_t> Rm380z::driveImage(int d) {
    if (d < 0 || d > 1) return {};
    return rmdisk::save(disks[d], imdMode[d]);
}

void Rm380z::driveEject(int d) {
    if (d < 0 || d > 1) return;
    disks[d] = WdDisk();
    imdMode[d] = -1;
}

bool Rm380z::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) {
        reset();
        // COS's B command boots CP/M from drive 0
        typeQueue = "B";
        typeWait = 75;
    }
    return true;
}

// ------------------------------------------------------------------ options and state

void Rm380z::setOption(int id, int value) {
    (void)id; (void)value;
}

int Rm380z::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return 1;
        case OPT_DISK_LOADED: return disks[0].present();
        case OPT_DISK_MODIFIED: return disks[0].dirty;
        case OPT_DRIVE_BUSY: return fdc.busy();
        default: return 0;
    }
}

std::vector<uint8_t> Rm380z::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_RM380Z);
    w.cpu(cpu);
    w.bytes(ram, sizeof ram); w.bytes(ramFA, sizeof ramFA); w.bytes(ramFC, sizeof ramFC);
    w.bytes(&chars[0][0], sizeof chars); w.bytes(&attrs[0][0], sizeof attrs); w.bytes(udc, sizeof udc);
    w.u8(port0); w.u8(kbd); w.u8(port1); w.u8(fbfd); w.u8(fbfe); w.u8(scroll);
    w.u8(charRow); w.u8(charSel); w.u8(eighty); w.u32(uint32_t(nmiCount));
    w.u32(uint32_t(base)); w.u32(uint32_t(base >> 32));
    w.u8(fdc.track); w.u8(fdc.sector); w.u8(uint8_t(fdc.headTrack)); w.u8(uint8_t(selected + 1)); w.u8(uint8_t(fdc.side));
    return w.v;
}

bool Rm380z::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1 || r.u8() != MACHINE_RM380Z) return false;
    r.cpu(cpu);
    r.bytes(ram, sizeof ram); r.bytes(ramFA, sizeof ramFA); r.bytes(ramFC, sizeof ramFC);
    r.bytes(&chars[0][0], sizeof chars); r.bytes(&attrs[0][0], sizeof attrs); r.bytes(udc, sizeof udc);
    port0 = r.u8(); kbd = r.u8(); port1 = r.u8(); fbfd = r.u8(); fbfe = r.u8(); scroll = r.u8();
    charRow = r.u8(); charSel = r.u8(); eighty = r.u8(); nmiCount = int(r.u32());
    base = r.u32(); base |= uint64_t(r.u32()) << 32;
    fdc.track = r.u8(); fdc.sector = r.u8(); fdc.headTrack = r.u8(); selected = r.u8() - 1; fdc.side = r.u8();
    fdc.drive = selected >= 0 ? &disks[selected] : nullptr;
    return r.ok;
}
