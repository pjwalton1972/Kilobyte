// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "atom.h"
#include "../../core/state.h"
#include "../../core/uef.h"
#include "../dragon/mc6847_font.h"
#include <algorithm>
#include <cstring>

namespace {

// MC6847 colours: green, yellow, blue, red, buff, cyan, magenta, orange, then black,
// dark green and dark orange for text backgrounds.
const uint32_t COLOURS[11] = {0xFF14E414, 0xFFF2F24A, 0xFF2222C8, 0xFFC82222, 0xFFF0F0E0, 0xFF22D4A0,
                              0xFFD040D0, 0xFFF08020, 0xFF0C0C0C, 0xFF003C00, 0xFF5A2800};
enum { GREEN = 0, BUFF = 4, ORANGE = 7, BLACK = 8, DKGREEN = 9, DKORANGE = 10 };

// Characters typed by the autostart: matrix position, and whether SHIFT is needed.
struct KeyPos { char c; int key; bool shift; };
constexpr int K(int row, int bit) { return row * 8 + bit; }
const KeyPos KEYMAP[] = {
    {'3', K(0, 1), false}, {'#', K(0, 1), true}, {'-', K(0, 2), false}, {'=', K(0, 2), true},
    {'2', K(1, 1), false}, {'"', K(1, 1), true}, {',', K(1, 2), false}, {'<', K(1, 2), true},
    {'1', K(2, 1), false}, {'!', K(2, 1), true}, {';', K(2, 2), false}, {'+', K(2, 2), true},
    {'0', K(3, 1), false}, {':', K(3, 2), false}, {'*', K(3, 2), true},
    {'9', K(4, 2), false}, {')', K(4, 2), true}, {'8', K(5, 2), false}, {'(', K(5, 2), true},
    {'7', K(6, 2), false}, {'\'', K(6, 2), true}, {'\r', K(6, 1), false},
    {'6', K(7, 2), false}, {'&', K(7, 2), true}, {'@', K(7, 3), false},
    {'5', K(8, 2), false}, {'%', K(8, 2), true}, {'/', K(8, 3), false}, {'?', K(8, 3), true},
    {' ', K(9, 0), false}, {'4', K(9, 2), false}, {'$', K(9, 2), true}, {'.', K(9, 3), false}, {'>', K(9, 3), true},
    {'G', K(0, 3), false}, {'Q', K(0, 4), false}, {'F', K(1, 3), false}, {'P', K(1, 4), false}, {'Z', K(1, 5), false},
    {'E', K(2, 3), false}, {'O', K(2, 4), false}, {'Y', K(2, 5), false}, {'D', K(3, 3), false}, {'N', K(3, 4), false},
    {'X', K(3, 5), false}, {'C', K(4, 3), false}, {'M', K(4, 4), false}, {'W', K(4, 5), false}, {'B', K(5, 3), false},
    {'L', K(5, 4), false}, {'V', K(5, 5), false}, {'A', K(6, 3), false}, {'K', K(6, 4), false}, {'U', K(6, 5), false},
    {'J', K(7, 4), false}, {'T', K(7, 5), false}, {'I', K(8, 4), false}, {'S', K(8, 5), false}, {'H', K(9, 4), false},
    {'R', K(9, 5), false},
};

// 8271 parameter counts by command (low 6 bits); -1 = not supported.
int paramsFor(int c) {
    switch (c) {
        case 0x0A: case 0x0E: case 0x12: case 0x16: case 0x1E: return 2;
        case 0x0B: case 0x0F: case 0x13: case 0x17: case 0x1B: case 0x1F: return 3;
        case 0x23: return 5;
        case 0x29: case 0x3D: return 1;
        case 0x2C: return 0;
        case 0x35: return 4;
        case 0x3A: return 2;
        default: return -1;
    }
}

constexpr int SECTORS = 10, SECTOR_SIZE = 256, TRACK_BYTES = SECTORS * SECTOR_SIZE;
constexpr int BYTE_CYCLES = 64;          // FM at 125 kbit/s

}  // namespace

Atom::Atom(const uint8_t* roms, size_t len) : cpu(this) {
    memset(rom, 0xFF, sizeof rom);
    memcpy(rom, roms, std::min(len, sizeof rom));
    memset(nfsRom, 0xFF, sizeof nfsRom);
    if (len >= sizeof rom + sizeof nfsRom) {
        memcpy(nfsRom, roms + sizeof rom, sizeof nfsRom);
        for (uint8_t b : nfsRom) if (b != 0 && b != 0xFF) { hasNfs = true; break; }
    }
    powerOn();
}

void Atom::powerOn() {
    // Static RAM powers up with junk; BASIC checks #2900 to decide on a cold start.
    for (size_t i = 0; i < sizeof ram; i++) ram[i] = uint8_t((i & 0x80) ? 0xFF : 0x00);
    reset();
}

void Atom::reset() {
    cpu.reset();
    via.reset();
    via.inA = 0x7F;                        // PA7: the printer not busy
    ppiA = 0; ppiC = 0;
    fdcStatus = 0; fdcResult = 0; fdcParamCount = fdcParamNeed = 0; fdcXferLeft = 0; fdcDoneTimer = 0;
    fdcWriting = fdcFormatting = false;
    typeStage = 0; typeKey = -1;
    memset(keys, 0, sizeof keys);
    adlc.reset(); econetSub = 0;
}

void Atom::setOption(int id, int value) {
    if (id != OPT_ECONET) return;
    uint8_t st = uint8_t(value < 0 || value > 254 ? 0 : value);
    if (st == econetStation) return;
    econetStation = st;
    adlc.station = st;
    if (st) Econet::net().attach(&adlc); else Econet::net().detach(&adlc);
    reset();
}

int Atom::getOption(int id) const {
    if (id == OPT_TAPE_MODIFIED) return tapeDirty ? 1 : 0;
    switch (id) {
        case OPT_MODEL: return 1;
        case OPT_ECONET: return econetStation;
        case OPT_DISK_LOADED: return disk.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return diskDirty ? 1 : 0;
        case OPT_DRIVE_BUSY: return motorFrames > 0 ? 1 : 0;
        default: return 0;
    }
}

void Atom::setKey(int key, bool down) {
    if (key == KEY_BREAK) {
        if (down && !breakHeld) reset();
        breakHeld = down;
        return;
    }
    if (key >= 0 && key < 96) keys[key] = down;
}

uint8_t Atom::keyColumns(int row) const {
    uint8_t v = 0xFF;
    if (row < 10) for (int b = 0; b < 6; b++) if (keys[row * 8 + b]) v &= uint8_t(~(1 << b));
    if (keys[KEY_CTRL]) v &= ~0x40;
    if (keys[KEY_SHIFT]) v &= ~0x80;
    return v;
}

// ------------------------------------------------------------------ memory

uint8_t Atom::read(uint16_t a) {
    if (a < 0xA000) {
        if ((a & 0xFFF8) == 0x0A00) return fdcRead(a & 7);
        return ram[a];
    }
    if (a >= 0xC000) return rom[a - 0xC000];
    if (a >= 0xB000 && a < 0xB400) {
        switch (a & 3) {
            case 0: return ppiA;
            case 1: return keyColumns(ppiA & 15);
            case 2: {
                bool tone = (cycleCount / 208) & 1;          // 2.4 kHz
                return uint8_t((ppiC & 0x0F) | (tone ? 0x10 : 0) | 0x20 | (keys[KEY_REPT] ? 0 : 0x40) |
                               (fieldSync ? 0x80 : 0));
            }
            default: return 0xFF;
        }
    }
    if (a >= 0xB800 && a < 0xBC00) return via.read(a & 15);
    if (econetStation) {
        if (a >= 0xB400 && a < 0xB800) return (a & 4) ? econetStation : adlc.read(a & 3);
        if (a < 0xB000 && hasNfs) return nfsRom[a & 0xFFF];
    }
    return 0xFF;                                             // empty utility ROM socket at #A000
}

void Atom::write(uint16_t a, uint8_t v) {
    if (a < 0xA000) {
        if ((a & 0xFFF8) == 0x0A00) { fdcWrite(a & 7, v); return; }
        ram[a] = v;
        return;
    }
    if (a >= 0xB000 && a < 0xB400) {
        switch (a & 3) {
            case 0: ppiA = v; break;
            case 2: ppiC = uint8_t((ppiC & 0xF0) | (v & 0x0F)); break;
            case 3:
                if (!(v & 0x80)) {
                    int b = (v >> 1) & 7;
                    if (b < 4) { if (v & 1) ppiC |= uint8_t(1 << b); else ppiC &= uint8_t(~(1 << b)); }
                }
                break;
        }
        return;
    }
    if (a >= 0xB800 && a < 0xBC00) {
        via.write(a & 15, v);
        // the printer: port A's byte (PA0-PA6), strobed by CA2 as it's written; ACK back on CA1
        if ((a & 15) == 1) { printer.put(uint8_t(v & 0x7F)); via.flagCA1(); }
    }
    if (econetStation && a >= 0xB400 && a < 0xB800 && !(a & 4)) adlc.write(a & 3, v);
}

// ------------------------------------------------------------------ video

void Atom::border(int line) {
    bool graphics = ppiA & 0x10, css = ppiC & 0x08;
    uint32_t c = graphics ? COLOURS[css ? BUFF : GREEN] : COLOURS[BLACK];
    for (int x = 0; x < W; x++) fb[line * W + x] = c;
}

void Atom::renderLine(int y) {
    uint32_t* out = fb + (TOP + y) * W;
    bool graphics = ppiA & 0x10, css = ppiC & 0x08;
    int gm = (ppiA >> 5) & 7;
    uint32_t bd = graphics ? COLOURS[css ? BUFF : GREEN] : COLOURS[BLACK];
    for (int x = 0; x < 32; x++) { out[x] = bd; out[W - 1 - x] = bd; }
    out += 32;
    const uint8_t* vram = ram + 0x8000;
    if (!graphics) {
        int row = y % 12;
        const uint8_t* line = vram + (y / 12) * 32;
        uint32_t fg = COLOURS[css ? ORANGE : GREEN], bg = COLOURS[css ? DKORANGE : DKGREEN];
        for (int i = 0; i < 32; i++) {
            uint8_t c = line[i];
            if (c & 0x80) {
                // Semigraphics 4: colour from bits 4-6, 2 x 2 blocks.
                uint32_t col = COLOURS[(c >> 4) & 7];
                bool top = row < 6;
                bool l = c & (top ? 0x08 : 0x02), r = c & (top ? 0x04 : 0x01);
                for (int p = 0; p < 4; p++) *out++ = l ? col : COLOURS[BLACK];
                for (int p = 0; p < 4; p++) *out++ = r ? col : COLOURS[BLACK];
            } else {
                uint8_t g = MC6847_FONT[c & 0x3F][row];
                bool inv = c & 0x40;
                for (int p = 7; p >= 0; p--) *out++ = (((g >> p) & 1) != inv) ? fg : bg;
            }
        }
        return;
    }
    static const int LINES_PER_ROW[8] = {3, 3, 3, 2, 2, 1, 1, 1};
    bool colour = !(gm & 1);
    int bpl = (gm == 0 || gm == 1 || gm == 3 || gm == 5) ? 16 : 32;
    if (gm == 0) bpl = 16;
    const uint8_t* line = vram + (y / LINES_PER_ROW[gm]) * bpl;
    if (line + bpl > ram + sizeof ram) line = vram;
    if (colour) {
        const int set = css ? BUFF : GREEN;
        int pw = 256 / (bpl * 4);
        for (int i = 0; i < bpl; i++) {
            uint8_t b = line[i];
            for (int p = 0; p < 4; p++) {
                uint32_t col = COLOURS[(set + ((b >> (6 - p * 2)) & 3)) & 7];
                for (int k = 0; k < pw; k++) *out++ = col;
            }
        }
    } else {
        uint32_t on = COLOURS[css ? BUFF : GREEN], off = COLOURS[BLACK];
        int pw = 256 / (bpl * 8);
        for (int i = 0; i < bpl; i++) {
            uint8_t b = line[i];
            for (int p = 7; p >= 0; p--) {
                uint32_t col = ((b >> p) & 1) ? on : off;
                for (int k = 0; k < pw; k++) *out++ = col;
            }
        }
    }
}

// ------------------------------------------------------------------ 8271 (disc pack)

long Atom::fdcOffset(int track, int sector) const {
    return (long(track) * SECTORS + sector) * SECTOR_SIZE;
}

void Atom::fdcInt(bool on) {
    if (on && !(fdcStatus & 0x08)) cpu.nmi();                 // INT drives the 6502's NMI
    if (on) fdcStatus |= 0x08; else fdcStatus &= ~0x08;
}

uint8_t Atom::fdcRead(int reg) {
    switch (reg) {
        case 0: return fdcStatus;
        case 1:
            fdcStatus &= ~0x10;
            fdcInt(false);
            return fdcResult;
        case 4:
            fdcStatus &= ~0x04;
            fdcInt(false);
            return fdcData;
        default: return 0xFF;
    }
}

void Atom::fdcWrite(int reg, uint8_t v) {
    switch (reg) {
        case 0:                                                   // command
            fdcCmd = v;
            fdcParamCount = 0;
            fdcParamNeed = paramsFor(v & 0x3F);
            fdcStatus = uint8_t((fdcStatus & ~0x10) | 0x80);
            fdcInt(false);
            if (fdcParamNeed <= 0) fdcExecute();
            break;
        case 1:                                                   // parameter
            if (fdcParamCount < 5) fdcParams[fdcParamCount++] = v;
            if (fdcParamCount >= fdcParamNeed) fdcExecute();
            break;
        case 2:                                                   // reset
            if (v & 1) {
                fdcStatus = 0; fdcXferLeft = 0; fdcDoneTimer = 0; fdcParamCount = 0;
                fdcWriting = fdcFormatting = false;
            }
            break;
        case 4:                                                   // data (CPU to disk)
            fdcData = v;
            if (fdcXferLeft > 0 && fdcWriting && (fdcStatus & 0x04)) {
                fdcStatus &= ~0x04;
                fdcInt(false);
                if (!fdcFormatting) {
                    long off = fdcOffset(fdcTrack[0], fdcSector) + fdcBytePos;
                    if (off >= 0 && off < long(disk.size()) && disk[off] != v) { disk[off] = v; diskDirty = true; }
                }
                fdcBytePos++;
                if (fdcBytePos >= fdcSecSize) { fdcBytePos = 0; fdcSector++; }
                fdcXferLeft--;
                fdcXferTimer = BYTE_CYCLES;
                if (fdcXferLeft == 0) {
                    if (fdcFormatting) {
                        // Format: the ID bytes are taken; the track is filled with E5.
                        long off = fdcOffset(fdcTrack[0], 0);
                        for (int i = 0; i < TRACK_BYTES && off + i < long(disk.size()); i++) disk[off + i] = 0xE5;
                        diskDirty = true;
                    }
                    fdcDoneTimer = 200;
                }
            }
            break;
    }
}

void Atom::fdcFinish(uint8_t result) {
    fdcResult = result;
    fdcStatus = uint8_t((fdcStatus & ~0x84) | 0x10);
    fdcXferLeft = 0;
    fdcWriting = fdcFormatting = false;
    fdcInt(true);
}

void Atom::fdcExecute() {
    int c = fdcCmd & 0x3F;
    int drive = (fdcCmd & 0x80) ? 1 : 0;
    bool ready = drive == 0 && !disk.empty();
    int tracks = int(disk.size() / TRACK_BYTES);
    motorFrames = 25;
    switch (c) {
        case 0x2C: {                                              // read drive status
            fdcResult = uint8_t((ready ? 0x04 : 0) | (fdcTrack[0] == 0 ? 0x02 : 0) | 0x80);
            fdcStatus = uint8_t((fdcStatus & ~0x80) | 0x10);
            return;
        }
        case 0x35:                                                // specify
            fdcStatus &= ~0x80;
            return;
        case 0x3A:                                                // write special register
            fdcSpecial[fdcParams[0]] = fdcParams[1];
            if (fdcParams[0] == 0x12) fdcTrack[0] = fdcParams[1];
            if (fdcParams[0] == 0x1A) fdcTrack[1] = fdcParams[1];
            fdcStatus &= ~0x80;
            return;
        case 0x3D:                                                // read special register
            fdcResult = fdcParams[0] == 0x12 ? uint8_t(fdcTrack[0]) : fdcParams[0] == 0x1A ? uint8_t(fdcTrack[1])
                                                                     : fdcSpecial[fdcParams[0]];
            fdcStatus = uint8_t((fdcStatus & ~0x80) | 0x10);
            return;
        case 0x29:                                                // seek
            if (!ready) { fdcFinish(0x10); return; }
            fdcTrack[0] = fdcParams[0];
            fdcDoneTimer = 400;
            return;
        default: break;
    }
    if (!ready) { fdcFinish(0x10); return; }
    int track = fdcParams[0];
    fdcTrack[0] = track;
    if (c == 0x23) {                                              // format
        int count = fdcParams[2] & 0x1F;
        if (track >= tracks) { fdcFinish(0x18); return; }
        fdcFormatting = fdcWriting = true;
        fdcXferLeft = count * 4;
        fdcSector = 0; fdcBytePos = 0; fdcSecSize = 4;
        fdcXferTimer = BYTE_CYCLES;
        return;
    }
    int sector = fdcParams[1];
    int count = 1, size = 128;
    if (fdcParamNeed >= 3) { count = fdcParams[2] & 0x1F; size = 128 << ((fdcParams[2] >> 5) & 7); }
    if (count == 0) count = 1;
    if (c == 0x1F || c == 0x1E) { fdcDoneTimer = 400; return; }    // verify
    if (c == 0x1B) {                                              // read ID: four bytes per sector
        if (track >= tracks) { fdcFinish(0x18); return; }
        fdcWriting = false; fdcFormatting = true;
        fdcXferLeft = count * 4; fdcBytePos = 0; fdcSector = 0;
        fdcXferTimer = 400;
        return;
    }
    if (track >= tracks || sector + (count * size + SECTOR_SIZE - 1) / SECTOR_SIZE > SECTORS) { fdcFinish(0x18); return; }
    fdcSector = sector; fdcBytePos = 0; fdcSecSize = SECTOR_SIZE;
    fdcXferLeft = count * size;
    fdcWriting = (c & 0x1C) == 0x08 || (c & 0x1C) == 0x0C;      // write data / write deleted
    fdcFormatting = false;
    fdcXferTimer = 400;
}

void Atom::fdcTick(int cycles) {
    if (fdcDoneTimer > 0) {
        fdcDoneTimer -= cycles;
        if (fdcDoneTimer <= 0) { fdcDoneTimer = 0; fdcFinish(0); }
        return;
    }
    if (fdcXferLeft <= 0 || fdcWriting) {
        // Writing: ask for the next byte once the CPU has supplied the last one.
        if (fdcXferLeft > 0 && fdcWriting && !(fdcStatus & 0x04)) {
            fdcXferTimer -= cycles;
            if (fdcXferTimer <= 0) { fdcStatus |= 0x04; fdcInt(true); }
        }
        return;
    }
    if (fdcStatus & 0x04) return;                                 // the CPU hasn't taken the last byte
    fdcXferTimer -= cycles;
    if (fdcXferTimer > 0) return;
    fdcXferTimer = BYTE_CYCLES;
    if (fdcFormatting) {                                          // read ID
        int k = fdcBytePos & 3;
        fdcData = k == 0 ? uint8_t(fdcTrack[0]) : k == 1 ? 0 : k == 2 ? uint8_t(fdcSector) : 1;
        if (++fdcBytePos % 4 == 0) fdcSector = (fdcSector + 1) % SECTORS;
    } else {
        long off = fdcOffset(fdcTrack[0], fdcSector) + fdcBytePos;
        fdcData = off < long(disk.size()) ? disk[off] : 0xE5;
        if (++fdcBytePos >= fdcSecSize) { fdcBytePos = 0; fdcSector++; }
    }
    fdcStatus |= 0x04;
    fdcInt(true);
    if (--fdcXferLeft == 0) { fdcFormatting = false; fdcDoneTimer = 200; }
}

// ------------------------------------------------------------------ tape

bool Atom::tapeTrap() {
    uint16_t pc = cpu.PC;
    if (pc == 0xFC7C) {
        // Write one byte (*SAVE): it goes on the end of the tape, into the block checksum as the ROM does.
        tape.push_back(cpu.A);
        tapePos = tape.size();
        tapeDirty = true;
        ram[0xDC] = uint8_t(ram[0xDC] + cpu.A);
        uint8_t lo = ram[0x100 + uint8_t(cpu.S + 1)], hi = ram[0x100 + uint8_t(cpu.S + 2)];
        cpu.S += 2;
        cpu.PC = uint16_t(((hi << 8) | lo) + 1);
        return true;
    }
    if (pc == 0xFB8E) {
        // Wait for a block: go straight to the next "****" on the tape (rewinding once).
        auto find = [&](size_t from) -> long {
            for (size_t p = from; p + 4 <= tape.size(); p++)
                if (tape[p] == '*' && tape[p + 1] == '*' && tape[p + 2] == '*' && tape[p + 3] == '*') return long(p);
            return -1;
        };
        long p = find(tapePos);
        if (p < 0) p = find(0);
        if (p < 0) return false;
        tapePos = size_t(p);
        cpu.P |= M6502::FV;
        cpu.PC = 0xFBB4;
        return true;
    }
    if (pc == 0xFBEE) {
        // Read one byte: return it, adding it to the block checksum as the ROM does.
        uint8_t v = tapePos < tape.size() ? tape[tapePos++] : 0;
        int sum = ram[0xDC] + v;
        ram[0xDC] = uint8_t(sum);
        cpu.A = v;
        cpu.P = uint8_t((cpu.P & ~(M6502::FN | M6502::FZ | M6502::FC)) | (v & 0x80) | (v ? 0 : M6502::FZ) |
                        (sum > 0xFF ? M6502::FC : 0));
        uint8_t lo = ram[0x100 + uint8_t(cpu.S + 1)], hi = ram[0x100 + uint8_t(cpu.S + 2)];
        cpu.S += 2;
        cpu.PC = uint16_t(((hi << 8) | lo) + 1);
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ autostart typing

bool Atom::keyFor(char c, int& key, bool& shift) {
    if (c >= 'a' && c <= 'z') c = char(c - 32);
    for (auto& k : KEYMAP) if (k.c == c) { key = k.key; shift = k.shift; return true; }
    return false;
}

void Atom::typeStep() {
    if (typeDelay > 0) { typeDelay--; return; }
    if (typeStage == 1) {                                         // release
        if (typeKey >= 0) keys[typeKey] = false;
        if (typeShift) keys[KEY_SHIFT] = false;
        typeDelay = typeKey == 6 * 8 + 1 ? 25 : 3;          // give RETURN time for the line to run
        typeKey = -1; typeStage = 0;
        return;
    }
    while (!typeQueue.empty()) {
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        int k; bool sh;
        if (!keyFor(c, k, sh)) continue;
        typeKey = k; typeShift = sh;
        if (sh) keys[KEY_SHIFT] = true;
        keys[k] = true;
        typeStage = 1; typeDelay = 3;
        return;
    }
}

// ------------------------------------------------------------------ frame

int Atom::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    if (typeStage || !typeQueue.empty()) typeStep();
    const double perCycle = double(SAMPLE_RATE) / CLOCK;
    int lineCycles = 0;
    for (int line = 0; line < LINES; line++) {
        fieldSync = line < 192;                     // high through the picture, low in the blanking
        while (lineCycles < LINE) {
            if ((!tape.empty() || cpu.PC == 0xFC7C) && tapeTrap()) { lineCycles += 6; continue; }
            cpu.irqLine = via.irq() || adlc.irq();
            int c = cpu.step();
            lineCycles += c;
            cycleCount += c;
            via.tick(c);
            fdcTick(c);
            if (econetStation && (econetSub += c) >= 8) {      // 16 cycles at 2 MHz
                econetSub -= 8;
                adlc.tick(16);
                Econet::net().tick(16);
                adlc.takeInterrupt();
            }
            speakerSum += (ppiC & 0x04) ? c : 0;
            speakerCycles += c;
            sampleAcc += c * perCycle;
            while (sampleAcc >= 1.0) {
                sampleAcc -= 1.0;
                double x = speakerCycles ? speakerSum / speakerCycles * 12000.0 : 0;
                speakerSum = 0; speakerCycles = 0;
                double o = x - dcIn + 0.995 * dcOut;
                dcIn = x; dcOut = o;
                if (audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, o)));
            }
        }
        lineCycles -= LINE;
        if (line < 192) renderLine(line);
    }
    for (int y = 0; y < TOP; y++) { border(y); border(H - 1 - y); }
    if (motorFrames > 0) motorFrames--;
    frames++;
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ loading

namespace {

// Build kernel tape blocks for one file (as the Atom's *SAVE writes them).
void atomBlocks(std::vector<uint8_t>& out, const std::string& name, int load, int exec, const uint8_t* d, size_t len) {
    size_t blocks = std::max<size_t>(1, (len + 255) / 256);
    for (size_t b = 0; b < blocks; b++) {
        size_t start = b * 256, n = std::min<size_t>(256, len - std::min(len, start));
        if (n == 0) n = 1;
        std::vector<uint8_t> blk = {'*', '*', '*', '*'};
        for (char c : name.substr(0, 13)) blk.push_back(uint8_t(c));
        blk.push_back(0x0D);
        uint8_t flags = 0x40 | (b + 1 < blocks ? 0x80 : 0) | (b > 0 ? 0x20 : 0);
        int addr = load + int(start);
        blk.insert(blk.end(), {flags, uint8_t(b >> 8), uint8_t(b), uint8_t(n - 1), uint8_t(exec >> 8), uint8_t(exec),
                               uint8_t(addr >> 8), uint8_t(addr)});
        for (size_t i = 0; i < n; i++) blk.push_back(start + i < len ? d[start + i] : 0);
        uint8_t sum = 0;
        for (uint8_t v : blk) sum = uint8_t(sum + v);
        blk.push_back(sum);
        out.insert(out.end(), blk.begin(), blk.end());
    }
}

// ATM files: 16-byte name, load, exec and length (little-endian), then the data.
// .TAP archives are ATM files one after another.
bool parseAtm(const uint8_t* d, size_t len, std::vector<uint8_t>& out, int& firstExec, int& firstLoad) {
    size_t p = 0;
    bool any = false;
    while (p + 22 <= len) {
        std::string name;
        for (int i = 0; i < 16 && d[p + i]; i++) {
            char c = char(d[p + i]);
            if (c < 0x20 || c > 0x7E) return false;
            name += c;
        }
        int load = d[p + 16] | (d[p + 17] << 8), exec = d[p + 18] | (d[p + 19] << 8), n = d[p + 20] | (d[p + 21] << 8);
        if (p + 22 + n > len) return false;
        if (!any) { firstExec = exec; firstLoad = load; }
        atomBlocks(out, name, load, exec, d + p + 22, size_t(n));
        any = true;
        p += 22 + size_t(n);
    }
    return any;
}

}  // namespace

bool Atom::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "dsk" || ext == "40t" || ext == "atd") {
        if (len == 0 || len % TRACK_BYTES != 0 || len > size_t(TRACK_BYTES) * 80) {
            err = "Atom disks are 40-track images of 10 x 256-byte sectors (100K)";
            return false;
        }
        disk.assign(data, data + len);
        diskDirty = false;
        if (autoStart) {
            // DFS-style catalogue: pick the first file, BASIC programs with LOAD + RUN.
            std::string cmd = "*DOS\r";
            int files = disk[0x105] / 8;
            if (files > 0) {
                std::string name;
                for (int i = 0; i < 7; i++) { char c = char(disk[8 + i] & 0x7F); if (c != ' ') name += c; }
                int load = disk[0x108] | (disk[0x109] << 8);
                if (load == 0x2900) cmd += "LOAD\"" + name + "\"\rRUN\r";
                else cmd += "*RUN\"" + name + "\"\r";
            } else cmd += "*CAT\r";
            tape.clear();
            powerOn();
            typeQueue = cmd;
            typeDelay = 60;
        }
        return true;
    }
    std::vector<uint8_t> t;
    int exec = -1, loadAddr = -1;
    std::string firstName;
    if (ext == "uef") {
        std::vector<uint16_t> ev;
        if (!uefParse(data, len, ev, err)) return false;
        for (uint16_t e : ev) if (e < 0x100) t.push_back(uint8_t(e));
        // The first block's header gives the exec address.
        for (size_t p = 0; p + 4 < t.size(); p++) {
            if (t[p] == '*' && t[p + 1] == '*' && t[p + 2] == '*' && t[p + 3] == '*') {
                size_t q = p + 4;
                while (q < t.size() && t[q] != 0x0D) firstName += char(t[q++]);
                if (q + 9 <= t.size()) { exec = (t[q + 5] << 8) | t[q + 6]; loadAddr = (t[q + 7] << 8) | t[q + 8]; }
                break;
            }
        }
    } else if (len >= 4 && memcmp(data, "****", 4) == 0) {
        t.assign(data, data + len);
        size_t q = 4;
        while (q < t.size() && t[q] != 0x0D) firstName += char(t[q++]);
        if (q + 9 <= t.size()) { exec = (t[q + 5] << 8) | t[q + 6]; loadAddr = (t[q + 7] << 8) | t[q + 8]; }
    } else if (!parseAtm(data, len, t, exec, loadAddr)) {
        err = "Not an Acorn Atom tape (UEF, ATM or TAP)";
        return false;
    }
    if (t.empty()) { err = "The tape is empty"; return false; }
    if (firstName.empty())
        for (size_t q = 4; q < t.size() && t[q] != 0x0D && q < 17; q++) firstName += char(t[q]);
    tape = t;
    tapeDirty = false;
    tapePos = 0;
    if (autoStart) {
        powerOn();
        // BASIC programs (loaded to #2900, or run through BASIC at #C2B2) get LOAD + RUN.
        bool basic = exec == 0xC2B2 || loadAddr == 0x2900;
        // (An empty name makes the kernel read headerless data, so use the first file's name.)
        std::string q = "\"" + firstName + "\"\r ";              // the space answers "PLAY TAPE"
        typeQueue = basic ? "LOAD" + q + "\rRUN\r" : "*RUN" + q;
        typeDelay = 60;
    }
    return true;
}

// ------------------------------------------------------------------ state

std::vector<uint8_t> Atom::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_ATOM);
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.bytes(ram, sizeof ram);
    w.u8(ppiA); w.u8(ppiC);
    via.save(w);
    w.u8(uint8_t(fdcTrack[0])); w.u8(uint8_t(fdcTrack[1]));
    w.u32(uint32_t(tapePos));
    return w.v;
}

bool Atom::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_ATOM) return false;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    r.bytes(ram, sizeof ram);
    ppiA = r.u8(); ppiC = r.u8();
    via.load(r);
    fdcTrack[0] = r.u8(); fdcTrack[1] = r.u8();
    tapePos = r.u32();
    fdcStatus = 0; fdcXferLeft = 0; fdcDoneTimer = 0;
    memset(keys, 0, sizeof keys);
    typeQueue.clear(); typeStage = 0;
    return r.ok;
}
