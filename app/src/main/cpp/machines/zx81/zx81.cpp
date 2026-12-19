// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "zx81.h"
#include <algorithm>
#include <cstring>

static constexpr uint32_t WHITE = 0xFFF0F0F0, BLACK = 0xFF101010;
// Where the picture sits: the first character of a line is fetched this many
// T-states after the line's sync, the top text line this many lines after vsync.
static constexpr int XOFF = 84, YOFF = 33;

Zx81::Zx81(const uint8_t* r, size_t len) : cpu(this) {
    zxPrinter.paper = &printer;
    memset(rom, 0xFF, sizeof rom);
    memcpy(rom, r, std::min(len, sizeof rom));
    std::fill(fb, fb + W * H, WHITE);
    powerOn();
}

void Zx81::powerOn() {
    memset(ram, 0, sizeof ram);
    reset();
}

void Zx81::reset() {
    cpu = Z80(this);
    cpu.reset();
    nmiOn = vsync = false;
    lineCtr = 0;
    beamLine = 0;
    frameT = 0;
    hsyncT = 0;
    nextHsync = LINE_T;
    typeState = 0;
}

void Zx81::setOption(int id, int value) {
    if (id == OPT_MODEL) {
        int m = value == MODEL_1K ? MODEL_1K : MODEL_16K;
        if (m != model) { model = m; powerOn(); }
    }
}

int Zx81::getOption(int id) const {
    if (id == OPT_TAPE_MODIFIED) return savedP.empty() ? 0 : 1;
    if (id == OPT_MODEL) return model;
    return 0;
}

void Zx81::setKey(int key, bool down) {
    if (key < 0 || key >= 40) return;
    int row = key / 5, bit = key % 5;
    if (down) keys[row] &= ~(1 << bit); else keys[row] |= 1 << bit;
}

// ------------------------------------------------------------ memory and ports

uint8_t Zx81::read(uint16_t a) {
    uint16_t m = a & 0x7FFF;                    // A15 is ignored: $8000+ mirrors $0000+
    if (m < 0x4000) return rom[m & 0x1FFF];
    return ram[(m - 0x4000) & ramMask()];
}

void Zx81::write(uint16_t a, uint8_t v) {
    uint16_t m = a & 0x7FFF;
    if (m >= 0x4000) ram[(m - 0x4000) & ramMask()] = v;
}

// The display file is run at its address + $8000. Any character (bit 6 clear)
// fetched up there is drawn instead of executed: the processor sees a NOP.
uint8_t Zx81::fetchOpcode(uint16_t a) {
    uint8_t v = read(a);
    if (!(a & 0x8000) || (v & 0x40)) return v;
    int x = (cpu.t - hsyncT) * 2 - XOFF;
    int y = beamLine - YOFF;
    if (y >= 0 && y < H) {
        uint8_t pat = read(uint16_t((cpu.I << 8) | ((v & 0x3F) << 3) | lineCtr));
        if (v & 0x80) pat = ~pat;
        uint32_t* o = fb + y * W;
        for (int i = 0; i < 8; i++) {
            int xx = x + i;
            if (xx >= 0 && xx < W) o[xx] = (pat & (0x80 >> i)) ? BLACK : WHITE;
        }
    }
    return 0x00;
}

uint8_t Zx81::in(uint16_t port) {
    if ((port & 0xFF) == 0xFB) return zxPrinter.in();          // the ZX Printer
    if (port & 1) return 0xFF;
    // Reading the keyboard also starts the vertical sync (when the NMI
    // generator is off), resetting the character line counter.
    if (!nmiOn) { vsync = true; lineCtr = 0; }
    uint8_t v = 0x1F;
    for (int r = 0; r < 8; r++) if (!(port & (0x100 << r))) v &= keys[r];
    return v | 0x40 | 0x80;                     // 50 Hz, no tape signal
}

void Zx81::out(uint16_t port, uint8_t v) {
    if ((port & 0xFF) == 0xFB) zxPrinter.out(v);              // the ZX Printer
    if (vsync) {
        // Vertical sync ends: a new picture starts. Short sync pulses come from
        // keyboard reads in between (FAST mode); only a full frame is shown.
        vsync = false;
        if (beamLine >= 250) frameDone = true;
        beamLine = 0;
        lineCtr = 0;
    }
    if (!(port & 1)) nmiOn = true;              // OUT $FE: NMI generator on (SLOW mode)
    else if (!(port & 2)) nmiOn = false;        // OUT $FD: off
}

void Zx81::hsync() {
    hsyncT = nextHsync;
    nextHsync += LINE_T;
    if (!vsync) lineCtr = (lineCtr + 1) & 7;
    beamLine++;
    if (nmiOn) cpu.nmi();
}

// ------------------------------------------------------------ frame

int Zx81::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    frameDone = false;
    int32_t start = cpu.t;
    while (!frameDone && cpu.t - start < LINE_T * LINES * 2) {
        if (programPending && cpu.PC == 0x0347) {
            // The ROM is about to read a program from tape: put it in memory instead.
            if (model != MODEL_1K) expandDisplay(program);
            for (size_t i = 0; i < program.size() && 0x4009 + i < 0x4000u + ramMask() + 1; i++) write(uint16_t(0x4009 + i), program[i]);
            programPending = false;
            cpu.PC = 0x0207;
        }
        if (cpu.PC == 0x031E) {
            // ROM OUT-BYTE: the byte at (HL) to tape. Collected instead of sent.
            saveBuf.push_back(read(cpu.HL));
            cpu.PC = uint16_t(read(cpu.SP) | (read(uint16_t(cpu.SP + 1)) << 8));
            cpu.SP = uint16_t(cpu.SP + 2);
            continue;
        }
        if (cpu.PC == 0x0207 && !saveBuf.empty()) { savedP.swap(saveBuf); saveBuf.clear(); }   // SAVE finished
        cpu.step();
        // The INT line is A6 of the refresh address: it ends each line of the display.
        if (!(cpu.R & 0x40) && cpu.iff1 && !cpu.eiDelay) {
            cpu.interrupt();
            hsyncT = cpu.t;                    // the ULA starts the line's sync here
            nextHsync = cpu.t + LINE_T;
            if (!vsync) lineCtr = (lineCtr + 1) & 7;
            beamLine++;
        }
        while (cpu.t >= nextHsync) hsync();
    }
    if (frameDone) {
        memcpy(pixels, fb, sizeof fb);
        std::fill(fb, fb + W * H, WHITE);
    } else {
        memcpy(pixels, fb, sizeof fb);         // FAST mode: no picture is being made
    }
    // Keep the T-state counter small.
    int32_t base = cpu.t;
    cpu.t -= base; hsyncT -= base; nextHsync -= base;
    int n = std::min(maxSamples, int(44100 / 50));
    std::fill(audio, audio + n, 0);
    return n;
}

// ------------------------------------------------------------ typing / loading

void Zx81::typeText(const std::string& s) {
    static const char* ROWS[8] = {"\001zxcv", "asdfg", "qwert", "12345", "09876", "poiuy", "\nlkjh", " .mnb"};
    for (char ch : s) {
        bool shift = false;
        char c = ch;
        if (c == '"') { c = 'p'; shift = true; }
        if (c >= 'A' && c <= 'Z') c += 32;
        for (int r = 0; r < 8; r++) {
            const char* p = strchr(ROWS[r], c);
            if (c && p) { typeQueue.push_back({r * 5 + int(p - ROWS[r]), shift}); break; }
        }
    }
}

void Zx81::typeStep() {
    if (typeQueue.empty()) return;
    if (typeDelay > 0) { typeDelay--; return; }
    auto [k, shift] = typeQueue.front();
    if (typeState == 0) {
        if (shift) setKey(KEY_SHIFT, true);
        setKey(k, true);
        typeState = 1; typeTimer = 6;
    } else if (--typeTimer <= 0) {
        if (typeState == 1) {
            setKey(k, false);
            setKey(KEY_SHIFT, false);
            typeState = 2; typeTimer = 6;
        } else {
            typeState = 0;
            typeQueue.erase(typeQueue.begin());
        }
    }
}

// A program saved on a 1K machine has a collapsed display file (just the line
// ends). With the RAM pack the ROM expects all 24 lines of 32 characters and
// would print over the variables, so fill the lines out with spaces first.
void Zx81::expandDisplay(std::vector<uint8_t>& p) {
    auto get = [&](int a) { return int(p[a - 0x4009]) | (int(p[a - 0x4008]) << 8); };
    auto put = [&](int a, int v) { p[a - 0x4009] = uint8_t(v); p[a - 0x4008] = uint8_t(v >> 8); };
    if (p.size() < 0x403C - 0x4009) return;
    int dfile = get(0x400C), vars = get(0x4010);
    if (dfile < 0x4009 || vars <= dfile || vars - 0x4009 > int(p.size())) return;
    if (vars - dfile >= 793) return;                   // already full
    std::vector<uint8_t> full;
    full.push_back(0x76);
    int a = dfile + 1;
    for (int line = 0; line < 24; line++) {
        int n = 0;
        while (a < vars && p[a - 0x4009] != 0x76 && n < 32) { full.push_back(p[a - 0x4009]); a++; n++; }
        while (a < vars && p[a - 0x4009] != 0x76) a++;  // (shouldn't happen)
        if (a < vars) a++;                              // this line's end
        for (; n < 32; n++) full.push_back(0x00);
        full.push_back(0x76);
    }
    int grow = int(full.size()) - (vars - dfile);
    if (grow <= 0) return;
    p.erase(p.begin() + (dfile - 0x4009), p.begin() + (vars - 0x4009));
    p.insert(p.begin() + (dfile - 0x4009), full.begin(), full.end());
    // Move every pointer past the display file along.
    for (int sv : {0x4010, 0x4012, 0x4014, 0x4016, 0x4018, 0x401A, 0x401C, 0x4029}) {
        int v = get(sv);
        if (v > dfile) put(sv, v + grow);
    }
    put(0x400E, dfile + 1);                            // print position: top left
}

bool Zx81::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext != "p" && ext != "81" && ext != "p81") { err = "Unsupported file type: ." + ext; return false; }
    size_t off = 0;
    if (ext == "p81") {
        // A name first, in the ZX81's character set, its last character marked with bit 7.
        while (off < len && !(data[off] & 0x80)) off++;
        off++;
    }
    if (len < off + 0x20) { err = "That program file is too short"; return false; }
    program.assign(data + off, data + len);
    if (program.size() > 0x4000 - 9) program.resize(0x4000 - 9);
    if (program.size() + 9 > size_t(ramMask() + 1) && model == MODEL_1K) {
        model = MODEL_16K;                     // too big for 1K: fit the RAM pack
    }
    programPending = true;
    if (autoStart) {
        powerOn();
        // LOAD "" (J in keyword mode, then SHIFT+P twice), NEWLINE.
        typeQueue.clear();
        typeDelay = 180;                       // the ROM clears and checks memory first
        typeText("j\"\"\n");
    }
    return true;
}

// ------------------------------------------------------------ save states

std::vector<uint8_t> Zx81::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_ZX81);
    w.u8(uint8_t(model));
    w.u8(cpu.A); w.u8(cpu.F); w.u16(cpu.BC); w.u16(cpu.DE); w.u16(cpu.HL);
    w.u8(cpu.A_); w.u8(cpu.F_); w.u16(cpu.BC_); w.u16(cpu.DE_); w.u16(cpu.HL_);
    w.u16(cpu.IX); w.u16(cpu.IY); w.u16(cpu.SP); w.u16(cpu.PC); w.u16(cpu.WZ);
    w.u8(cpu.I); w.u8(cpu.R); w.u8(cpu.iff1); w.u8(cpu.iff2); w.u8(cpu.halted); w.u8(cpu.im);
    w.u32(uint32_t(cpu.t)); w.u32(uint32_t(hsyncT)); w.u32(uint32_t(nextHsync));
    w.bytes(ram, sizeof ram);
    w.u8(nmiOn); w.u8(vsync); w.u8(uint8_t(lineCtr)); w.u16(uint16_t(beamLine));
    return w.v;
}

bool Zx81::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_ZX81) return false;
    model = r.u8() == MODEL_1K ? MODEL_1K : MODEL_16K;
    cpu.A = r.u8(); cpu.F = r.u8(); cpu.BC = r.u16(); cpu.DE = r.u16(); cpu.HL = r.u16();
    cpu.A_ = r.u8(); cpu.F_ = r.u8(); cpu.BC_ = r.u16(); cpu.DE_ = r.u16(); cpu.HL_ = r.u16();
    cpu.IX = r.u16(); cpu.IY = r.u16(); cpu.SP = r.u16(); cpu.PC = r.u16(); cpu.WZ = r.u16();
    cpu.I = r.u8(); cpu.R = r.u8(); cpu.iff1 = r.u8(); cpu.iff2 = r.u8(); cpu.halted = r.u8(); cpu.im = r.u8();
    cpu.t = (int32_t)r.u32(); hsyncT = (int32_t)r.u32(); nextHsync = (int32_t)r.u32();
    r.bytes(ram, sizeof ram);
    nmiOn = r.u8(); vsync = r.u8(); lineCtr = r.u8() & 7; beamLine = r.u16();
    memset(keys, 0x1F, sizeof keys);
    typeQueue.clear();
    programPending = false;
    return r.ok;
}
