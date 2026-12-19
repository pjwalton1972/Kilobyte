// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "oric.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
// The ROMs' tape routines, for loading .TAP files at once (as in Oricutron's
// ROM patch files): cassette sync and read byte, with where they return.
struct TapeTraps { uint16_t sync, syncEnd, readByte, readEnd; bool setCarry; int zeroAddr; uint16_t writeByte; };
const TapeTraps TRAPS_ATMOS = {0xE735, 0xE759, 0xE6C9, 0xE6FB, true, 0x02B1, 0xE65E};
const TapeTraps TRAPS_ORIC1 = {0xE696, 0xE6B9, 0xE630, 0xE65B, false, -1, 0xE5C6};
}

Oric::Oric(const uint8_t* roms, size_t romLen) : cpu(this) {
    memset(romAtmos, 0xFF, sizeof romAtmos);
    memset(rom1, 0xFF, sizeof rom1);
    if (romLen >= 0x4000) memcpy(romAtmos, roms, 0x4000);
    if (romLen >= 0x8000) memcpy(rom1, roms + 0x4000, 0x4000);
    if (romLen >= 0xA000) mdRom.assign(roms + 0x8000, roms + 0xA000);
    for (int i = 0; i < 8; i++)
        colours[i] = 0xFF000000u | ((i & 1) ? 0xFF0000u : 0) | ((i & 2) ? 0x00FF00u : 0) | ((i & 4) ? 0x0000FFu : 0);
    for (auto& p : fb) p = 0xFF000000u;
    ay.setClock(1000000.0, SAMPLE_RATE);
    powerOn();
}

void Oric::powerOn() {
    // Real RAM powers up holding a pattern, not zeros; Sedoric's loader checksums it
    memset(ram, 0, sizeof ram);
    for (int i = 0; i < 0x9800; i++) ram[i] = (i & 0x80) ? 0xFF : 0x00;
    memset(keys, 0, sizeof keys);
    via.reset();
    fdc.reset(); fdc.stepCycles = 6000; fdc.settleCycles = 2000; mdControl(0);
    ay.reset();
    hires = false;
    cyc = 0; lineDone = 0;
    typeQueue.clear(); typeTimer = 0;
    frames = 0;
    cpu.reset();
}

void Oric::reset() {
    tapePos = 0;
    powerOn();
}

// ------------------------------------------------------------------ memory, VIA, AY

void Oric::updateKeySense() {
    int row = via.orb & 7;
    bool sense = (keys[row] & uint8_t(~ay.regs[14])) != 0;
    via.inB = sense ? 0xFF : 0xF7;
}

void Oric::ayBus() {
    bool bc1 = via.ca2High(), bdir = via.cb2High();
    if (bdir && bc1) ay.select(via.ora);
    else if (bdir) { ay.write(via.ora); if (ay.selected() == 14) updateKeySense(); }
    else if (bc1) via.inA = ay.read();
}

uint8_t Oric::read(uint16_t a) {
    if (a >= 0xC000) {
        if (microdisc) {
            if (!(md314 & 0x02)) {                                                // ROMDIS: BASIC off
                if (!(md314 & 0x80) && a >= 0xE000) return mdRom[a - 0xE000];  // the EPROM
                return ram[a];                                                    // overlay RAM
            }
        }
        return rom()[a - 0xC000];
    }
    if (microdisc && (a & 0xFFF0) == 0x0310) {
        if (a < 0x0314) { uint8_t v = fdc.read(a & 3); cpu.irqLine = via.irq() || (fdc.intrq && (md314 & 1)); return v; }
        if (a < 0x0318) return (fdc.intrq && (md314 & 1)) ? 0x7F : 0xFF;
        return fdc.drq ? 0x7F : 0xFF;
    }
    if ((a & 0xFF00) == 0x0300) {
        updateKeySense();
        uint8_t v = via.read(a & 15);
        cpu.irqLine = via.irq();
        return v;
    }
    return ram[a];
}

void Oric::write(uint16_t a, uint8_t v) {
    if (a >= 0xC000) { if (microdisc && !(md314 & 0x02)) ram[a] = v; return; }
    if (microdisc && (a & 0xFFF0) == 0x0310) {
        if (a < 0x0314) fdc.write(a & 3, v);
        else if (a < 0x0318) mdControl(v);
        return;
    }
    if ((a & 0xFF00) == 0x0300) {
        int r = a & 15;
        uint8_t pb = via.orb;
        via.write(r, v);
        if (r == 1 || r == 15 || r == 12) ayBus();
        if (r == 0 || r == 2) updateKeySense();
        // the printer: PB4 low strobes port A's byte into it, and its ACK comes back on CA1
        if (r == 0 && (pb & 0x10) && !(via.orb & 0x10) && (via.ddrb & 0x10)) { printer.put(via.ora); via.flagCA1(); }
        cpu.irqLine = via.irq();
        return;
    }
    ram[a] = v;
}

// ------------------------------------------------------------------ video

void Oric::renderLine(int y) {
    uint32_t* out = fb + (8 + y) * W + 8;
    int ink = 7, paper = 0;
    bool alt = false, dbl = false, blink = false;
    for (int b = 0; b < 40; b++) {
        bool hiresCell = hires && y < 200;
        uint16_t addr = hiresCell ? uint16_t(0xA000 + y * 40 + b) : uint16_t(0xBB80 + (y >> 3) * 40 + b);
        uint8_t c = ram[addr];
        int pattern = 0;
        if ((c & 0x60) == 0) {
            // A serial attribute: it shows as paper and changes what follows.
            switch (c & 0x18) {
                case 0x00: ink = c & 7; break;
                case 0x08: alt = c & 1; dbl = c & 2; blink = c & 4; break;
                case 0x10: paper = c & 7; break;
                case 0x18: hires = c & 4; break;
            }
        } else if (hiresCell) {
            pattern = c & 0x3F;
        } else {
            int line = dbl ? (y >> 1) & 7 : y & 7;
            uint16_t base = (hires ? 0x9800 : 0xB400) + (alt ? 0x400 : 0);
            pattern = ram[uint16_t(base + (c & 0x7F) * 8 + line)] & 0x3F;
        }
        if (blink && !(frames & 0x10)) pattern = 0;
        uint32_t fg = colours[(c & 0x80) ? ink ^ 7 : ink], bg = colours[(c & 0x80) ? paper ^ 7 : paper];
        if ((c & 0x60) == 0) fg = bg;
        for (int i = 5; i >= 0; i--) *out++ = (pattern >> i) & 1 ? fg : bg;
    }
}

// ------------------------------------------------------------------ tape

bool Oric::tapeTrap() {
    const TapeTraps& t = model == MODEL_ATMOS ? TRAPS_ATMOS : TRAPS_ORIC1;
    if (cpu.PC == t.writeByte) {
        // the ROM's "put a byte to tape" (A): it goes on the end of the tape
        tape.push_back(cpu.A);
        tapePos = tape.size();
        tapeDirty = true;
        uint8_t lo = ram[0x100 | uint8_t(cpu.S + 1)], hi = ram[0x100 | uint8_t(cpu.S + 2)];
        cpu.S += 2;
        cpu.PC = uint16_t((lo | (hi << 8)) + 1);
        return true;
    }
    if (tape.empty()) return false;
    if (cpu.PC == t.sync) {
        while (tapePos < tape.size() && tape[tapePos] != 0x16) tapePos++;
        if (tapePos >= tape.size()) return false;           // nothing more: let the ROM wait
        cpu.PC = t.syncEnd;
        return true;
    }
    if (cpu.PC == t.readByte && tapePos < tape.size()) {
        uint8_t v = tape[tapePos++];
        cpu.A = v;
        cpu.P = uint8_t((cpu.P & ~(M6502::FZ | M6502::FC)) | (v == 0 ? M6502::FZ : 0) | (t.setCarry ? M6502::FC : 0));
        ram[0x2F] = v;
        if (t.zeroAddr >= 0) ram[t.zeroAddr] = 0;
        cpu.PC = t.readEnd;
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ keyboard

void Oric::setKey(int key, bool down) {
    if (key < 0 || key >= 64) return;
    if (down) keys[key >> 3] |= 1 << (key & 7); else keys[key >> 3] &= ~(1 << (key & 7));
    updateKeySense();
}

namespace {
int charKey(char ch, bool& shift) {
    static const char* ROWS[8] = {"7N5V\x01" "1X3", "JTRF\x01\x01QD", "M6B4\x01Z2C", "K9;-\x01\x01\\'",
                                  " ,.\x01\x01\x01\x01\x01", "UIOP\x01\x01][", "YHGE\x01" "ASW", "8L0/\x01\r\x01="};
    shift = false;
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    switch (ch) {
        case '"': shift = true; ch = '\''; break;
        case '#': shift = true; ch = '3'; break;
        case ':': shift = true; ch = ';'; break;
        case '\n': ch = '\r'; break;
    }
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) if (ROWS[r][c] == ch && ch != 1) return r * 8 + c;
    return -1;
}
}

void Oric::typeStep() {
    if (typeQueue.empty() || frames < typeAtFrame) return;
    if (typeQueue[0] == '\x01') { typeQueue.erase(0, 1); typeAtFrame = frames + 50; return; }   // a pause
    bool sh;
    int k = charKey(typeQueue[0], sh);
    if (typeTimer == 0) { if (sh) setKey(KEY_LSHIFT, true); if (k >= 0) setKey(k, true); }
    if (typeTimer == 3) { if (k >= 0) setKey(k, false); if (sh) setKey(KEY_LSHIFT, false); }
    if (++typeTimer >= 6) { typeTimer = 0; typeQueue.erase(0, 1); }
}

// ------------------------------------------------------------------ frame

int Oric::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    typeStep();
    const double perLine = double(SAMPLE_RATE) * LINE / CLOCK;
    while (cyc < FRAME) {
        if (tapeTrap()) continue;
        int n = cpu.step();
        via.tick(n);
        if (microdisc) fdc.tick(n);
        cpu.irqLine = via.irq() || (microdisc && fdc.intrq && (md314 & 1));
        cyc += n;
        while (lineDone < LINES && cyc >= (lineDone + 1) * LINE) {
            int y = lineDone - FIRST_LINE;
            if (y >= 0 && y < 224) renderLine(y);
            sampleAcc += perLine;
            while (sampleAcc >= 1.0) {
                sampleAcc -= 1.0;
                double x = ay.sample() * 24000.0;
                double o = x - dcIn + 0.997 * dcOut;
                dcIn = x; dcOut = o;
                if (audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, o)));
            }
            lineDone++;
        }
    }
    cyc -= FRAME;
    lineDone = 0;
    frames++;
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ loading

// ------------------------------------------------------------------ Microdisc

void Oric::mdControl(uint8_t v) {
    md314 = v;
    int d = (v >> 5) & 3;
    fdc.drive = disks[d].present() ? &disks[d] : nullptr;
    fdc.side = (v >> 4) & 1;
    fdc.cyclesPerByte = (v & 0x08) ? 64 : 32;
}

// MFM_DISK (raw tracks, as most Oric disks are) or a plain sector dump.
bool Oric::insertDisk(const uint8_t* d, size_t len, std::string& err) {
    WdDisk k;
    k.data.assign(d, d + len);
    if (len >= 256 && memcmp(d, "MFM_DISK", 8) == 0) {
        auto le32 = [&](int o) { return int(d[o] | (d[o + 1] << 8) | (d[o + 2] << 16) | (d[o + 3] << 24)); };
        k.rawSides = std::max(1, le32(8)); k.rawTracks = le32(12); k.rawGeometry = le32(16);
        k.rawTrackLen = 6400; k.rawTrackBase = 256;
        if (k.rawTracks <= 0 || k.rawTracks > 90) { err = "That MFM disk image is damaged"; return false; }
        k.parseRaw();
    } else if (len >= 256 && memcmp(d, "ORICDISK", 8) == 0) {
        auto le32 = [&](int o) { return int(d[o] | (d[o + 1] << 8) | (d[o + 2] << 16) | (d[o + 3] << 24)); };
        k.sides = std::max(1, le32(8)); k.tracks = le32(12); k.sectors = le32(16);
        k.secSize = 256; k.firstSector = 1; k.headerBytes = 256;
        if (k.sectors <= 0 || k.sectors > 32) { err = "That Oric disk image is damaged"; return false; }
    } else { err = "That isn't an Oric disk image (MFM_DISK or ORICDISK)"; return false; }
    disks[0] = std::move(k);
    microdisc = true;
    return true;
}

bool Oric::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "dsk") {
        if (mdRom.empty()) { err = "The Microdisc ROM is missing"; return false; }
        if (!insertDisk(data, len, err)) return false;
        if (autoStart) powerOn();                            // the Microdisc boots its disk
        else mdControl(md314);
        return true;
    }
    if (ext != "tap") { err = "Unsupported file type: ." + ext; return false; }
    if (len < 16 || data[0] != 0x16) { err = "That isn't an Oric tape (.TAP)"; return false; }
    tape.assign(data, data + len);
    tapePos = 0;
    tapeDirty = false;
    if (autoStart) {
        powerOn();
        // The first file's header: type, auto-run flag, start address.
        size_t p = 0;
        while (p < len && data[p] == 0x16) p++;
        bool autorun = true, basic = true;
        uint16_t start = 0x0501;
        if (p + 9 < len && data[p] == 0x24) {
            const uint8_t* h = data + p + 1;
            basic = h[2] == 0x00;
            autorun = h[3] != 0;
            start = uint16_t((h[6] << 8) | h[7]);
        }
        typeQueue = "CLOAD\"\"\r";
        if (!autorun) {
            char cmd[24];
            if (basic) snprintf(cmd, sizeof cmd, "\x01RUN\r");
            else snprintf(cmd, sizeof cmd, "\x01" "CALL#%04X\r", start);
            typeQueue += cmd;
        }
        typeAtFrame = 120;
    }
    return true;
}

void Oric::setOption(int id, int value) {
    if (id == OPT_MODEL) {
        int m = value == MODEL_ORIC1 ? MODEL_ORIC1 : MODEL_ATMOS;
        if (m != model) { model = m; powerOn(); }
    }
}

int Oric::getOption(int id) const {
    if (id == OPT_TAPE_MODIFIED) return tapeDirty ? 1 : 0;
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return disks[0].present();
        case OPT_DISK_MODIFIED: return disks[0].dirty;
        case OPT_DRIVE_BUSY: return microdisc && fdc.busy();
        default: return 0;
    }
}

// ------------------------------------------------------------------ snapshots

std::vector<uint8_t> Oric::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_ORIC);
    w.u8(uint8_t(model));
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending);
    w.bytes(ram, sizeof ram);
    via.save(w);
    w.u8(ay.selected());
    w.bytes(ay.regs, 16);
    w.u8(hires);
    w.u32(uint32_t(cyc)); w.u32(uint32_t(lineDone));
    w.u32(uint32_t(tapePos));
    return w.v;
}

bool Oric::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_ORIC) return false;
    model = r.u8();
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8();
    r.bytes(ram, sizeof ram);
    via.load(r);
    uint8_t sel = r.u8();
    uint8_t regs[16];
    r.bytes(regs, 16);
    for (int i = 0; i < 16; i++) ay.writeReg(i, regs[i]);
    ay.select(sel);
    hires = r.u8();
    cyc = int(r.u32()); lineDone = int(r.u32());
    tapePos = std::min<size_t>(r.u32(), tape.size());
    memset(keys, 0, sizeof keys);
    typeQueue.clear();
    return r.ok;
}
