// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "dragon.h"
#include "mc6847_font.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

// ------------------------------------------------------------------ 6821 PIA

uint8_t Pia6821::read(int r) {
    switch (r & 3) {
        case 0:
            if (!(cra & 0x04)) return ddra;
            cra &= 0x3F;                                    // reading the data clears the flags
            return uint8_t((ora & ddra) | (inA & ~ddra));
        case 1: return cra;
        case 2:
            if (!(crb & 0x04)) return ddrb;
            crb &= 0x3F;
            return uint8_t((orb & ddrb) | (inB & ~ddrb));
        default: return crb;
    }
}

void Pia6821::write(int r, uint8_t v) {
    switch (r & 3) {
        case 0: if (cra & 0x04) ora = v; else ddra = v; break;
        case 1: cra = uint8_t((cra & 0xC0) | (v & 0x3F)); break;
        case 2: if (crb & 0x04) orb = v; else ddrb = v; break;
        default: crb = uint8_t((crb & 0xC0) | (v & 0x3F)); break;
    }
}

void Pia6821::setCA1(bool level) {
    if (level != ca1 && level == bool(cra & 0x02)) cra |= 0x80;   // active edge per CRA bit 1
    ca1 = level;
}

void Pia6821::setCB1(bool level) {
    if (level != cb1 && level == bool(crb & 0x02)) crb |= 0x80;
    cb1 = level;
}

// ------------------------------------------------------------------ Dragon

namespace {
enum { GREEN, YELLOW, BLUE, RED, BUFF, CYAN, MAGENTA, ORANGE, BLACK, DKGREEN, DKORANGE };
const uint32_t COLOURS[11] = {0xFF14E414, 0xFFF2F24A, 0xFF2222C8, 0xFFC82222, 0xFFF0F0E0, 0xFF22D4A0,
                              0xFFD838D8, 0xFFF08020, 0xFF0C0C0C, 0xFF0A3A0A, 0xFF4A2408};
// Bytes per line and lines per address step, by SAM display mode.
const int SAM_BYTES[8] = {32, 16, 32, 16, 32, 16, 32, 32};
const int SAM_LINES[8] = {12, 3, 3, 2, 2, 1, 1, 1};
}

Dragon::Dragon(const uint8_t* roms, size_t romLen, bool isCoco) : coco(isCoco), cpu(this) {
    memset(rom32, 0xFF, sizeof rom32);
    memset(rom64a, 0xFF, sizeof rom64a);
    memset(rom64b, 0xFF, sizeof rom64b);
    if (romLen >= 0x4000) memcpy(rom32, roms, 0x4000);
    if (!coco && romLen >= 0xC000) {
        memcpy(rom64a, roms + 0x4000, 0x4000);
        memcpy(rom64b, roms + 0x8000, 0x4000);
        have64 = true;
    }
    // then the disk system's ROM (8K): DragonDOS after the Dragon 64 ROMs, Disk BASIC after the CoCo's
    size_t dosAt = coco ? 0x4000 : 0xC000;
    if (romLen >= dosAt + 0x2000) dosRom.assign(roms + dosAt, roms + dosAt + 0x2000);
    for (int i = 0; i < 11; i++) palette[i] = COLOURS[i];
    for (auto& p : fb) p = 0xFF000000u;
    findTraps();
    powerOn();
}

const uint8_t* Dragon::basicRom() const {
    if (model != MODEL_64) return rom32;
    return (pia1.outB() & 0x04) ? rom64a : rom64b;        // PIA1 PB2 picks the 32K or 64K BASIC
}

void Dragon::powerOn() {
    memset(ram, 0, sizeof ram);
    pia0 = Pia6821();
    pia1 = Pia6821();
    acia.setup(&serial, clockHz());
    acia.reset();
    fdc.reset(); dskCtrl = 0; nmiLast = false; fdc.drive = nullptr;
    fdc.cyclesPerByte = 28; fdc.stepCycles = 5000; fdc.settleCycles = 2000;
    sam = 0;
    cyc = 0; lineDone = 0;
    typeQueue.clear(); typeTimer = 0;
    frames = 0;
    cpu.reset();
}

void Dragon::reset() {
    tapePos = 0;
    powerOn();
}

// ------------------------------------------------------------------ memory

uint8_t Dragon::read(uint16_t a) {
    if (a < 0x8000) return ram[a];
    if (a >= 0xFF00) {
        if (a >= 0xFFF0) return basicRom()[a - 0xC000];               // vectors from the BASIC ROM
        if (a < 0xFF20) {
            if (!coco && model == MODEL_64 && (a & 0x1C) == 0x04) {                      // ACIA
                if (!aciaHere()) return (a & 3) == 1 ? 0x10 : 0x00;
                uint8_t v = acia.read(a & 3);
                aciaIrq();
                return v;
            }
            updateInputs();
            uint8_t v = pia0.read(a & 3);
            cpu.irqLine = pia0.irq() || (!coco && aciaHere() && acia.irq());
            return v;
        }
        if (a < 0xFF40) {
            uint8_t v = pia1.read(a & 3);
            cpu.firqLine = pia1.irq();
            return v;
        }
        if (dosOn()) {
            if (!coco && (a & 0xFFFC) == 0xFF40) { uint8_t v = fdc.read(a & 3); fdcLines(); return v; }
            if (coco && (a & 0xFFFC) == 0xFF48) { uint8_t v = fdc.read(a & 3); fdcLines(); return v; }
        }
        if (coco && (a & 0xFFFC) == 0xFF68 && aciaHere()) {                          // RS-232 Pak
            uint8_t v = acia.read(a & 3);
            aciaIrq();
            return v;
        }
        return 0xFF;
    }
    if (allRam()) return ram[a];
    if (a < 0xC000) return basicRom()[a - 0x8000];
    if (dosOn() && a < 0xE000) return dosRom[a - 0xC000];
    size_t off = a - 0xC000;
    return off < cart.size() ? cart[off] : 0xFF;
}

void Dragon::write(uint16_t a, uint8_t v) {
    if (a >= 0xFF00) {
        if (a >= 0xFFC0 && a < 0xFFE0) {
            int bit = (a - 0xFFC0) >> 1;
            if (a & 1) sam |= uint16_t(1 << bit); else sam &= uint16_t(~(1 << bit));
            return;
        }
        if (a < 0xFF20) {
            if (!coco && model == MODEL_64 && (a & 0x1C) == 0x04) {
                if (aciaHere()) { acia.write(a & 3, v); aciaIrq(); }
                return;
            }
            pia0.write(a & 3, v);
            cpu.irqLine = pia0.irq() || (!coco && aciaHere() && acia.irq());
            return;
        }
        if (a < 0xFF40) {
            pia1.write(a & 3, v); cpu.firqLine = pia1.irq();
            recordDac();
            return;
        }
        if (dosOn()) {
            if (!coco && (a & 0xFFFC) == 0xFF40) {
                if ((a & 3) == 0 && (v & 0x80)) fdc.side = (v >> 1) & 1;          // the 2797's side select output
                fdc.write(a & 3, v); fdcLines(); return;
            }
            if (!coco && (a & 0xFFF8) == 0xFF48) { fdcControl(v); return; }
            if (coco && (a & 0xFFF8) == 0xFF40) { fdcControl(v); return; }
            if (coco && (a & 0xFFFC) == 0xFF48) { fdc.write(a & 3, v); fdcLines(); return; }
        }
        if (coco && (a & 0xFFFC) == 0xFF68 && aciaHere()) { acia.write(a & 3, v); aciaIrq(); }
        return;
    }
    if (a < 0x8000 || allRam()) ram[a] = v;
}

// The Dragon 64's ACIA shares the IRQ line with PIA 0; the CoCo RS-232 Pak
// pulls the cartridge port's CART line, which is PIA 1's CB1 (FIRQ).
void Dragon::aciaIrq() {
    bool a = aciaHere() && acia.irq();
    if (coco) {
        pia1.setCB1(!a);
        cpu.firqLine = pia1.irq();
    } else {
        cpu.irqLine = pia0.irq() || a;
    }
}

void Dragon::updateInputs() {
    uint8_t strobe = pia0.outB();
    uint8_t rows = 0x7F;
    for (int c = 0; c < 8; c++) {
        if (strobe & (1 << c)) continue;
        for (int r = 0; r < 7; r++) if (keys[r] & (1 << c)) rows &= uint8_t(~(1 << r));
    }
    if (joy & JOY_FIRE) rows &= ~0x01;                    // right joystick fire button
    // Joystick comparator: the selected pot against the 6-bit DAC.
    int dac = (pia1.outA() >> 2) & 0x3F;
    int sel = (pia0.ca2() ? 1 : 0) | (pia0.cb2() ? 2 : 0);
    int value = 32;
    if (sel == 0) value = (joy & JOY_LEFT) ? 0 : (joy & JOY_RIGHT) ? 63 : 32;
    else if (sel == 1) value = (joy & JOY_UP) ? 0 : (joy & JOY_DOWN) ? 63 : 32;
    pia0.inA = uint8_t(rows | (value > dac ? 0x80 : 0));
}

// ------------------------------------------------------------------ video

void Dragon::renderLine(int y) {
    uint32_t* out = fb + (TOP + y) * W;
    uint8_t vdg = pia1.outB();
    bool graphics = vdg & 0x80, css = vdg & 0x08, ext = vdg & 0x10;
    int gm = (vdg >> 4) & 7;
    uint32_t border = graphics ? palette[css ? BUFF : GREEN] : palette[BLACK];
    for (int x = 0; x < 32; x++) { out[x] = border; out[W - 1 - x] = border; }
    out += 32;
    int v = samV();
    uint16_t addr = uint16_t(videoBase() + (y / SAM_LINES[v]) * SAM_BYTES[v]);
    if (!graphics) {
        int row = y % 12;
        uint32_t fg = palette[css ? ORANGE : GREEN], bg = palette[css ? DKORANGE : DKGREEN];
        for (int i = 0; i < 32; i++) {
            uint8_t c = ram[uint16_t(addr + i)];
            if (ext) {
                // Semigraphics 6: two colours from CSS, 2 x 3 blocks.
                uint32_t col = palette[(css ? 4 : 0) + ((c >> 6) & 3)];
                int third = row / 4;
                bool l = c & (0x20 >> (third * 2)), r = c & (0x10 >> (third * 2));
                for (int p = 0; p < 4; p++) *out++ = l ? col : palette[BLACK];
                for (int p = 0; p < 4; p++) *out++ = r ? col : palette[BLACK];
            } else if (c & 0x80) {
                // Semigraphics 4: eight colours, 2 x 2 blocks.
                uint32_t col = palette[(c >> 4) & 7];
                bool top = row < 6;
                bool l = c & (top ? 0x08 : 0x02), r = c & (top ? 0x04 : 0x01);
                for (int p = 0; p < 4; p++) *out++ = l ? col : palette[BLACK];
                for (int p = 0; p < 4; p++) *out++ = r ? col : palette[BLACK];
            } else {
                uint8_t g = MC6847_FONT[c & 0x3F][row];
                bool inv = c & 0x40;
                for (int p = 7; p >= 0; p--) *out++ = (((g >> p) & 1) != inv) ? fg : bg;
            }
        }
        return;
    }
    bool colour = !(gm & 1);
    int bpl = (gm == 0 || gm == 1 || gm == 3 || gm == 5) ? 16 : 32;
    if (colour) {
        const int set = css ? BUFF : GREEN;
        int pw = 256 / (bpl * 4);
        for (int i = 0; i < bpl; i++) {
            uint8_t b = ram[uint16_t(addr + i)];
            for (int p = 0; p < 4; p++) {
                uint32_t col = palette[set + ((b >> (6 - p * 2)) & 3)];
                for (int k = 0; k < pw; k++) *out++ = col;
            }
        }
    } else {
        uint32_t on = palette[css ? BUFF : GREEN], off = palette[BLACK];
        int pw = 256 / (bpl * 8);
        if (coco && gm == 7 && css) {
            // NTSC artifact colours: in the 256-dot mode, odd and even dots on
            // their own show as blue and orange-red.
            static const uint32_t ART[4] = {0xFF0C0C0C, 0xFF3070FF, 0xFFFF6A1A, 0xFFF0F0E0};
            for (int i = 0; i < bpl; i++) {
                uint8_t b = ram[uint16_t(addr + i)];
                for (int p = 6; p >= 0; p -= 2) {
                    uint32_t col = ART[(b >> p) & 3];
                    *out++ = col; *out++ = col;
                }
            }
            return;
        }
        for (int i = 0; i < bpl; i++) {
            uint8_t b = ram[uint16_t(addr + i)];
            for (int p = 7; p >= 0; p--) {
                uint32_t col = ((b >> p) & 1) ? on : off;
                for (int k = 0; k < pw; k++) *out++ = col;
            }
        }
    }
}

void Dragon::endOfLine(int line) {
    int y = line - TOP;
    if (y >= 0 && y < 192) renderLine(y);
    else if (line < H) {
        uint8_t vdg = pia1.outB();
        uint32_t border = (vdg & 0x80) ? palette[(vdg & 0x08) ? BUFF : GREEN] : palette[BLACK];
        for (int x = 0; x < W; x++) fb[line * W + x] = border;
    }
    // Horizontal sync on PIA0 CA1; field sync on CB1 (low from the end of the picture).
    pia0.setCA1(false);
    pia0.setCA1(true);
    if (line == TOP + 192) pia0.setCB1(false);
    if (line == lines() - 1) pia0.setCB1(true);
    if (!cart.empty()) { pia1.setCB1(false); pia1.setCB1(true); }   // the CART line
    cpu.irqLine = pia0.irq() || (!coco && aciaHere() && acia.irq());
    cpu.firqLine = pia1.irq();
    // Sound: the 6-bit DAC (through the analogue mux) and the single-bit output.
    const double perLine = double(SAMPLE_RATE) * LINE / clockHz();
    sampleAcc += perLine;
    while (sampleAcc >= 1.0) {
        sampleAcc -= 1.0;
        double x = 0;
        if (pia1.cb2() && (pia1.crb & 0x30) == 0x30) {
            int sel = (pia0.ca2() ? 1 : 0) | (pia0.cb2() ? 2 : 0);
            if (sel == 0) x += ((pia1.outA() >> 2) & 0x3F) * 400.0;
        }
        if ((pia1.ddrb & 0x02) && (pia1.orb & 0x02)) x += 8000.0;
        double o = x - dcIn + 0.997 * dcOut;
        dcIn = x; dcOut = o;
        if (audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, o)));
    }
}

// ------------------------------------------------------------------ tape

namespace {
int findPattern(const uint8_t* rom, const char* pat) {
    // pat: hex bytes, "??" for any
    std::vector<int> bytes;
    for (const char* p = pat; *p; ) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (p[0] == '?') bytes.push_back(-1);
        else { unsigned v; sscanf(p, "%2x", &v); bytes.push_back(int(v)); }
        p += 2;
    }
    for (int i = 0; i + int(bytes.size()) <= 0x4000; i++) {
        bool ok = true;
        for (size_t k = 0; k < bytes.size() && ok; k++) if (bytes[k] >= 0 && rom[i + k] != bytes[k]) ok = false;
        if (ok) return 0x8000 + i;
    }
    return -1;
}
}

// The cassette output: the DAC (PIA 1 port A bits 2-7) with the motor (CA2) on.
void Dragon::recordDac() {
    bool motor = (pia1.cra & 0x38) == 0x38;
    if (!motor) {
        if (recMotor) { recMotor = false; flushRecording(); }
        return;
    }
    if (!recMotor) { recMotor = true; recRise = 0; }
    uint8_t dac = uint8_t((pia1.outA() >> 2) & 0x3F);
    if (recLastDac < 32 && dac >= 32) {                       // a rising crossing: one cycle has gone
        int64_t now = int64_t(frames) * frameCycles() + cyc;
        if (recRise) recBits.push_back(now - recRise < clockHz() / 1800 ? 1 : 0);
        recRise = now;
    }
    recLastDac = dac;
}

// Bits to bytes (least significant first), lined up on the leader's 55s and
// the 3C sync after them, on the end of the tape.
void Dragon::flushRecording() {
    std::vector<uint8_t> bits;
    bits.swap(recBits);
    recRise = 0;
    if (bits.size() < 64) return;
    auto byteAt = [&](size_t i) { uint8_t b = 0; for (int k = 0; k < 8; k++) b |= uint8_t(bits[i + k] << k); return b; };
    size_t start = SIZE_MAX;
    for (size_t i = 0; i + 40 <= bits.size() && start == SIZE_MAX; i++) {
        if (byteAt(i) != 0x55 || byteAt(i + 8) != 0x55) continue;
        // follow the leader to its sync byte: that fixes the alignment
        size_t j = i;
        while (j + 8 <= bits.size() && byteAt(j) == 0x55) j += 8;
        if (j + 8 <= bits.size() && byteAt(j) == 0x3C) start = i;
    }
    if (start == SIZE_MAX) return;
    for (size_t i = start; i + 8 <= bits.size(); i += 8) tape.push_back(byteAt(i));
    tapePos = tape.size();
    tapeDirty = true;
}

// ------------------------------------------------------------------ disks

void Dragon::fdcControl(uint8_t v) {
    dskCtrl = v;
    int d;
    if (coco) {
        d = (v & 1) ? 0 : (v & 2) ? 1 : (v & 4) ? 2 : (v & 0x40) ? 3 : -1;
        fdc.side = 0;
    } else {
        d = v & 3;
    }
    fdc.drive = (d >= 0 && disks[d].present()) ? &disks[d] : nullptr;
    fdcLines();
}

// INTRQ to NMI (when the control register lets it through); DRQ to the
// cartridge port's CART line on the Dragon (PIA 1 CB1: FIRQ).
void Dragon::fdcLines() {
    bool nmi = fdc.intrq && (dskCtrl & 0x20);
    if (nmi && !nmiLast) cpu.nmi();
    nmiLast = nmi;
    if (!coco) { pia1.setCB1(fdc.drq); cpu.firqLine = pia1.irq(); }
}

// .VDK (a header saying the tracks and sides) or a plain sector dump (.DSK,
// with a JVC header if its size isn't a whole number of sectors): 18 sectors
// of 256 bytes a track.
bool Dragon::insertDisk(const uint8_t* d, size_t len, std::string& err) {
    WdDisk k;
    k.data.assign(d, d + len);
    k.sectors = 18; k.secSize = 256; k.firstSector = 1;
    if (len >= 12 && d[0] == 'd' && d[1] == 'k') {
        k.headerBytes = d[2] | (d[3] << 8);
        k.tracks = d[8]; k.sides = std::max(1, int(d[9]));
    } else {
        k.headerBytes = int(len % 256);
        if (k.headerBytes >= 1) k.sectors = d[0] ? d[0] : 18;
        if (k.headerBytes >= 2) k.sides = d[1] ? d[1] : 1;
        long total = long(len - k.headerBytes) / (256L * k.sectors);
        if (k.headerBytes < 2) k.sides = (!coco && total == 80) || total > 84 ? 2 : 1;
        k.tracks = int(total / k.sides);
    }
    if (k.tracks <= 0 || k.tracks > 84) { err = "That isn't a Dragon/CoCo disk image (.VDK or .DSK)"; return false; }
    disks[0] = std::move(k);
    diskMode = true;
    fdcControl(dskCtrl);
    return true;
}

void Dragon::findTraps() {
    // The ROM's tape routines, found by their code (the same on the 32 and 64).
    const uint8_t* r = (model == MODEL_64) ? rom64a : rom32;
    if (coco) {
        // Color BASIC calls its bit reader directly; its bit counter is at &82, not &83.
        trapBlockIn = findPattern(r, "1A 50 8D ?? 9E 7E 4F 8D ?? 46 81 3C");
        trapLeader = findPattern(r, "1A 50 8D ?? 0F 82 8D");
        trapByteIn = findPattern(r, "86 08 97 82 8D ?? 46 0A 82 26 F9 39");
    } else {
        trapBlockIn = findPattern(r, "1A 50 8D ?? 9E 7E 4F BD 80 27 46 81 3C");
        trapLeader = findPattern(r, "1A 50 8D ?? 0F 83 8D");
        trapByteIn = findPattern(r, "86 08 97 83 8D ?? 46 0A 83 26 F9 39");
    }
}

bool Dragon::tapeTrap() {
    if (tape.empty() || allRam() || (model == MODEL_64 && !(pia1.outB() & 0x04))) return false;
    int pc = cpu.PC;
    if (pc == trapLeader) {
        // Motor on, leader found.
        cpu.CC |= M6809::CC_I | M6809::CC_F;
        int v = coco ? 0x82 : 0x83;
        ram[v] = 0; ram[v + 1] = 0;
        cpu.A = 0;
        rts();
        return true;
    }
    if (pc == trapBlockIn) {
        cpu.CC |= M6809::CC_I | M6809::CC_F;
        while (tapePos < tape.size() && tape[tapePos] != 0x3C) tapePos++;
        uint8_t err = 1;
        if (tapePos + 3 <= tape.size()) {
            tapePos++;
            uint8_t type = tape[tapePos++], len = tape[tapePos++];
            ram[0x7C] = type; ram[0x7D] = len;
            uint8_t sum = uint8_t(type + len);
            uint16_t x = uint16_t((ram[0x7E] << 8) | ram[0x7F]);
            err = 0;
            for (int i = 0; i < len; i++) {
                uint8_t b = tapePos < tape.size() ? tape[tapePos++] : 0;
                write(x, b);
                if (read(x) != b) err = 2;
                x++;
                sum = uint8_t(sum + b);
            }
            uint8_t chk = tapePos < tape.size() ? tape[tapePos++] : uint8_t(~sum);
            if (!err && chk != sum) err = 1;
            ram[0x80] = sum;
            cpu.X = x;
        }
        ram[0x81] = err;
        cpu.A = err;                                       // STA <CasIOErrorCode: flags follow
        cpu.CC = uint8_t((cpu.CC & ~(M6809::CC_N | M6809::CC_Z | M6809::CC_V)) | (err ? 0 : M6809::CC_Z));
        rts();
        return true;
    }
    if (pc == trapByteIn && tapePos < tape.size()) {
        cpu.A = tape[tapePos++];
        ram[coco ? 0x82 : 0x83] = 0;
        rts();
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ keyboard, typing

void Dragon::setKey(int key, bool down) {
    if (key < 0 || key >= 56) return;
    if (down) keys[key >> 3] |= 1 << (key & 7); else keys[key >> 3] &= ~(1 << (key & 7));
}

namespace {
int charKey(char ch, bool& shift, bool coco) {
    static const char* DRAGON_ROWS[7] = {"01234567", "89:;,-./", "@ABCDEFG", "HIJKLMNO", "PQRSTUVW", "XYZ\x01\x01\x01\x01 ", "\r\x01\x01\x01\x01\x01\x01\x01"};
    static const char* COCO_ROWS[7] = {"@ABCDEFG", "HIJKLMNO", "PQRSTUVW", "XYZ\x01\x01\x01\x01 ", "01234567", "89:;,-./", "\r\x01\x01\x01\x01\x01\x01\x01"};
    const char* const* ROWS = coco ? COCO_ROWS : DRAGON_ROWS;
    static const char* SHIFTED = "!\"#$%&'()*+=<>?";
    static const char* BASE = "123456789:;-,./";
    shift = false;
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch == '\n') ch = '\r';
    for (int i = 0; SHIFTED[i]; i++) if (SHIFTED[i] == ch) { shift = true; ch = BASE[i]; break; }
    for (int r = 0; r < 7; r++) for (int c = 0; c < 8; c++) if (ROWS[r][c] == ch && ch != 1) return r * 8 + c;
    return -1;
}
}

void Dragon::typeStep() {
    if (typeQueue.empty() || frames < typeAtFrame) return;
    if (typeQueue[0] == '\x01') { typeQueue.erase(0, 1); typeAtFrame = frames + 60; return; }   // a pause
    bool sh;
    int k = charKey(typeQueue[0], sh, coco);
    if (typeTimer == 0) { if (sh) setKey(KEY_SHIFT, true); if (k >= 0) setKey(k, true); }
    if (typeTimer == 3) { if (k >= 0) setKey(k, false); if (sh) setKey(KEY_SHIFT, false); }
    if (++typeTimer >= 6) {
        typeTimer = 0;
        if (typeQueue[0] == '\r') typeAtFrame = frames + (coco ? 30 : 15);     // let BASIC take the line
        typeQueue.erase(0, 1);
    }
}

// ------------------------------------------------------------------ frame

int Dragon::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    typeStep();
    const int frame = frameCycles(), nLines = lines();
    while (cyc < frame) {
        if (tapeTrap()) continue;
        // CoCo Disk BASIC: with HALT enabled the CPU waits for the controller's DRQ.
        if (coco && dosOn() && (dskCtrl & 0x80) && !fdc.drq && fdc.busy()) {
            cyc += 4; fdc.tick(4); fdcLines();
            while (lineDone < nLines && cyc >= (lineDone + 1) * LINE) endOfLine(lineDone++);
            continue;
        }
        int used = cpu.step();
        cyc += used;
        if (dosOn()) { fdc.tick(used); fdcLines(); }
        if (serial.enabled) {
            bool was = acia.irq();
            acia.tick(used);
            if (acia.irq() != was) aciaIrq();
        }
        while (lineDone < nLines && cyc >= (lineDone + 1) * LINE) endOfLine(lineDone++);
    }
    while (lineDone < nLines) endOfLine(lineDone++);
    cyc -= frame;
    lineDone = 0;
    frames++;
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ loading

bool Dragon::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "cas") {
        if (len < 16) { err = "That tape is empty"; return false; }
        tape.assign(data, data + len);
        tapePos = 0;
        tapeDirty = false;
        if (autoStart) {
            powerOn();
            // The file header block: name, then type (0 BASIC, 2 machine code).
            size_t p = 0;
            while (p < len && data[p] != 0x3C) p++;
            int type = 0;
            if (p + 3 + 9 < len && data[p + 1] == 0x00) type = data[p + 3 + 8];
            typeQueue = type == 2 ? "CLOADM:EXEC\r" : "CLOAD\r\x01RUN\r";
            typeAtFrame = 90;
        }
        return true;
    }
    if (ext == "vdk" || ext == "dsk") {
        if (dosRom.empty()) { err = "The disk system's ROM is missing"; return false; }
        if (!insertDisk(data, len, err)) return false;
        if (autoStart) {
            cart.clear();
            powerOn();
            typeQueue = "DIR\r";
            typeAtFrame = 120;
        }
        return true;
    }
    if (ext == "rom" || ext == "ccc" || ext == "bin") {
        if (len == 0 || len > 0x4000) { err = "A cartridge should be up to 16K"; return false; }
        cart.assign(data, data + len);
        powerOn();
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

void Dragon::setOption(int id, int value) {
    if (id == OPT_MODEL && !coco) {
        int m = (value == MODEL_64 && have64) ? MODEL_64 : MODEL_32;
        if (m != model) { model = m; findTraps(); powerOn(); }
    }
}

int Dragon::getOption(int id) const {
    switch (id) {
        case OPT_TAPE_MODIFIED: return tapeDirty || (!recMotor && recBits.size() > 64);
        case OPT_MODEL: return coco ? 2 : model;
        case OPT_DISK_LOADED: return disks[0].present();
        case OPT_DISK_MODIFIED: return disks[0].dirty;
        case OPT_DRIVE_BUSY: return dosOn() && fdc.busy();
        default: return 0;
    }
}

// ------------------------------------------------------------------ snapshots

std::vector<uint8_t> Dragon::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(coco ? MACHINE_COCO : MACHINE_DRAGON);
    w.u8(uint8_t(model));
    w.u8(cpu.A); w.u8(cpu.B); w.u8(cpu.DP); w.u8(cpu.CC);
    w.u16(cpu.X); w.u16(cpu.Y); w.u16(cpu.U); w.u16(cpu.S); w.u16(cpu.PC);
    w.u8(cpu.nmiArmed); w.u8(cpu.waiting); w.u8(cpu.syncing);
    w.bytes(ram, sizeof ram);
    w.bytes(reinterpret_cast<const uint8_t*>(&pia0), sizeof pia0);
    w.bytes(reinterpret_cast<const uint8_t*>(&pia1), sizeof pia1);
    w.u16(sam);
    w.u32(uint32_t(cyc)); w.u32(uint32_t(lineDone));
    w.u32(uint32_t(tapePos));
    return w.v;
}

bool Dragon::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != (coco ? MACHINE_COCO : MACHINE_DRAGON)) return false;
    model = r.u8();
    if (model == MODEL_64 && !have64) model = MODEL_32;
    findTraps();
    cpu.A = r.u8(); cpu.B = r.u8(); cpu.DP = r.u8(); cpu.CC = r.u8();
    cpu.X = r.u16(); cpu.Y = r.u16(); cpu.U = r.u16(); cpu.S = r.u16(); cpu.PC = r.u16();
    cpu.nmiArmed = r.u8(); cpu.waiting = r.u8(); cpu.syncing = r.u8();
    r.bytes(ram, sizeof ram);
    r.bytes(reinterpret_cast<uint8_t*>(&pia0), sizeof pia0);
    r.bytes(reinterpret_cast<uint8_t*>(&pia1), sizeof pia1);
    sam = r.u16();
    cyc = int(r.u32()); lineDone = int(r.u32());
    tapePos = std::min<size_t>(r.u32(), tape.size());
    memset(keys, 0, sizeof keys);
    typeQueue.clear();
    cpu.irqLine = pia0.irq() || (!coco && aciaHere() && acia.irq());
    cpu.firqLine = pia1.irq();
    return r.ok;
}
