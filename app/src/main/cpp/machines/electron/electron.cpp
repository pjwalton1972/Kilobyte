// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "electron.h"
#include "../../core/state.h"
#include "../../core/uef.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
const uint16_t MODE_LEN[8] = {0x5000, 0x5000, 0x5000, 0x4000, 0x2800, 0x2800, 0x2000, 0x2000};
// Logical colours set by each pair of palette registers.
const uint8_t PAL_GROUP[4][4] = {{0, 2, 8, 10}, {4, 6, 12, 14}, {5, 7, 13, 15}, {1, 3, 9, 11}};
inline bool textMode(int m) { return m == 3 || m >= 6; }
inline int dispLines(int m) { return textMode(m) ? 250 : 256; }
}

Electron::Electron(const uint8_t* roms, size_t romLen) : cpu(this) {
    cpu.exact = true;
    memset(os, 0xFF, sizeof os);
    memset(basic, 0xFF, sizeof basic);
    if (romLen >= 0x4000) memcpy(os, roms, 0x4000);
    if (romLen >= 0x8000) memcpy(basic, roms + 0x4000, 0x4000);
    memset(adfsRom, 0xFF, sizeof adfsRom); memset(dfsRom, 0xFF, sizeof dfsRom);
    if (romLen >= 0xC000) { memcpy(adfsRom, roms + 0x8000, 0x4000); haveAdfs = true; }
    if (romLen >= 0x10000) { memcpy(dfsRom, roms + 0xC000, 0x4000); haveDfs = true; }
    memset(plus1Rom, 0xFF, sizeof plus1Rom);
    if (romLen >= 0x11000 && roms[0x10000 + 7] != 0xFF) { memcpy(plus1Rom, roms + 0x10000, 0x1000); havePlus1 = true; }
    // After the Plus 1: PRES ADFS 1.13 and 1.15, then ACP's Advanced 1770 DFS 2.00 (each 16K, optional).
    auto choice = [&](size_t off) {
        std::vector<uint8_t> v;
        if (romLen >= off + 0x4000 && roms[off + 7] != 0xFF) v.assign(roms + off, roms + off + 0x4000);
        return v;
    };
    if (haveAdfs) adfsChoices[0].assign(adfsRom, adfsRom + 0x4000);
    if (haveDfs) dfsChoices[0].assign(dfsRom, dfsRom + 0x4000);
    adfsChoices[1] = choice(0x11000); adfsChoices[2] = choice(0x15000); dfsChoices[1] = choice(0x19000);
    for (int i = 0; i < 8; i++)
        colours[i] = 0xFF000000u | ((i & 1) ? 0xFF0000u : 0) | ((i & 2) ? 0x00FF00u : 0) | ((i & 4) ? 0x0000FFu : 0);
    for (auto& p : fb) p = 0xFF000000u;
    powerOn();
}

void Electron::powerOn() {
    memset(ram, 0, sizeof ram);
    isr = 0x02; ier = 0;
    addrLo = addrHi = 0;
    ctrl = 0; soundDiv = 0;
    memset(pal, 0, sizeof pal);
    romSel = 0; intRom = 10; extRom = false; adcBusy = -1;
    fc = 0; lineDone = 0;
    rowAddr = screenAddr = 0x3000; rowLine = 0; frameMode = 6;
    memset(keyCols, 0, sizeof keyCols);
    tapePos = 0; tapeTimer = 0; byteTime = CLOCK / 120;
    typeQueue.clear(); typeTimer = 0;
    frameCount = 0;
    fdc.reset(); plus3Ctrl = 0; nmiLast = false; fdc.drive = nullptr; fdc.stepCycles = 12000; fdc.settleCycles = 4000;
    cpu.reset();
    updateIrq();
}

void Electron::reset() {
    powerOn();
}

// ------------------------------------------------------------------ memory

void Electron::ramWait() {
    int x = fc % LINE, line = fc / LINE;
    int m = mode();
    if (line < dispLines(m) && x < 80 && m < 4) fc += 80 - x;   // the ULA has the RAM for the picture
    else if (fc & 1) fc++;                                      // otherwise RAM runs at 1 MHz
}

uint8_t Electron::readKeys(uint16_t a) const {
    uint8_t v = 0;
    for (int c = 0; c < 14; c++) if (!(a & (1 << c))) v |= keyCols[c];
    return v & 0x0F;
}

// The joystick is a switched one on the analogue port: full scale for left
// and up, nothing for right and down, as the BBC reads it.
uint8_t Electron::adcChannel(int ch) const {
    if (ch == 0) return (joy & JOY_LEFT) ? 0xFF : (joy & JOY_RIGHT) ? 0x00 : 0x80;
    if (ch == 1) return (joy & JOY_UP) ? 0xFF : (joy & JOY_DOWN) ? 0x00 : 0x80;
    return 0x80;
}

uint8_t Electron::read(uint16_t a) {
    if (a < 0x8000) { ramWait(); fc++; return ram[a]; }
    fc++;
    if (a < 0xC000) {
        if (!extRom) return (intRom & 2) ? basic[a & 0x3FFF] : readKeys(a);
        size_t off = size_t(romSel) * 0x4000 + (a & 0x3FFF);
        if (romSel < 2 && off < cart.size()) return cart[off];
        if (plus3 && romSel == 4 && haveAdfs) return adfsRom[a & 0x3FFF];
        if (plus3 && romSel == 5 && haveDfs) return dfsRom[a & 0x3FFF];
        if (havePlus1 && romSel == 12) return plus1Rom[a & 0x0FFF];
        return uint8_t(a >> 8);
    }
    if ((a & 0xFF00) == 0xFE00) {
        switch (a & 0x0F) {
            case 0: { uint8_t v = isr | 0x80; isr &= ~0x02; return v; }
            case 4:
                isr &= ~0x10; updateIrq(); return tapeLatch;
            default: return 0xFE;
        }
    }
    if (plus3 && (a & 0xFFFC) == 0xFCC4) { uint8_t v = fdc.read(a & 3); plus3Lines(); return v; }
    if (plus3 && a == 0xFCC0) return 0xFF;                  // the control latch reads as pulled up (ADFS checks for that)
    if (havePlus1 && a == 0xFC70) { adcBusy = -1; return adcValue; }
    if (havePlus1 && a == 0xFC72) {
        // Bit 7 printer busy (never), bit 6 conversion done (low), bits 4-5 fire buttons (low when pressed).
        uint8_t v = 0x0F | ((joy & JOY_FIRE) ? 0 : 0x10) | 0x20;
        if (adcBusy != 0) v |= 0x40;
        return v;
    }
    if (a >= 0xFC00 && a < 0xFF00) return uint8_t(a >> 8);
    return os[a & 0x3FFF];
}

void Electron::write(uint16_t a, uint8_t v) {
    if (a < 0x8000) { ramWait(); fc++; ram[a] = v; return; }
    fc++;
    if (plus3 && (a & 0xFFFC) == 0xFCC4) { fdc.write(a & 3, v); plus3Lines(); return; }
    if (plus3 && a == 0xFCC0) { plus3Control(v); return; }
    if (havePlus1 && a == 0xFC70) { adcValue = adcChannel(v & 3); adcBusy = 80; return; }   // about 40 microseconds
    if (havePlus1 && a == 0xFC71) { printer.put(v); return; }
    if ((a & 0xFF00) != 0xFE00) return;
    int r = a & 0x0F;
    switch (r) {
        case 0: ier = v; updateIrq(); break;
        case 4:
            if ((ctrl & 6) == 4 && (ctrl & 0x40)) {           // a byte to the cassette (motor on)
                if (tapeEvents.empty() || outClock - lastOut > int64_t(byteTime) * 2) {
                    int64_t n = lastOut ? (outClock - lastOut) / std::max(1, int(byteTime)) : 600;
                    tapeEvents.insert(tapeEvents.end(), size_t(std::min<int64_t>(std::max<int64_t>(n, 60), 600)), uint16_t(0x100));
                }
                tapeEvents.push_back(v);
                tapePos = tapeEvents.size();
                lastOut = outClock;
                tapeDirty = true;
                isr &= ~0x20;
                txTimer = int32_t(CLOCK / 120);
                updateIrq();
            }
            break;
        case 2: addrLo = v & 0xE0; break;
        case 3: addrHi = v & 0x3F; break;
        case 5:
            if (v & 0x10) isr &= ~0x04;
            if (v & 0x20) isr &= ~0x08;
            if (v & 0x40) isr &= ~0x40;
            updateIrq();
            // The ULA only takes ROM 0-7 when an internal ROM (8-11) isn't paged
            // (the OS pages 12 first), as on the real machine.
            if ((romSel & 0x0C) != 8 || (v & 0x08)) {
                romSel = v & 0x0F;
                if ((romSel & 0x0C) == 8) { extRom = false; intRom = romSel; }
                else extRom = true;
            }
            break;
        case 6: soundDiv = v; break;
        case 7: ctrl = v; break;
        default:
            if (r >= 8) {
                const uint8_t* g = PAL_GROUP[(r >> 1) & 3];
                if (!(r & 1)) {
                    // Even register: blue for all four colours, green for the last two.
                    pal[g[0]] &= ~4; pal[g[1]] &= ~4; pal[g[2]] &= ~6; pal[g[3]] &= ~6;
                    if (!(v & 0x10)) pal[g[0]] |= 4;
                    if (!(v & 0x20)) pal[g[1]] |= 4;
                    if (!(v & 0x40)) pal[g[2]] |= 4;
                    if (!(v & 0x80)) pal[g[3]] |= 4;
                    if (!(v & 0x04)) pal[g[2]] |= 2;
                    if (!(v & 0x08)) pal[g[3]] |= 2;
                } else {
                    // Odd register: red for all four, green for the first two.
                    pal[g[0]] &= ~3; pal[g[1]] &= ~3; pal[g[2]] &= ~1; pal[g[3]] &= ~1;
                    if (!(v & 0x01)) pal[g[0]] |= 1;
                    if (!(v & 0x02)) pal[g[1]] |= 1;
                    if (!(v & 0x04)) pal[g[2]] |= 1;
                    if (!(v & 0x08)) pal[g[3]] |= 1;
                    if (!(v & 0x10)) pal[g[0]] |= 2;
                    if (!(v & 0x20)) pal[g[1]] |= 2;
                }
            }
            break;
    }
}

// ------------------------------------------------------------------ video, sound, tape

void Electron::renderLine(int line) {
    uint32_t* out = fb + (8 + line) * W + 64;
    int m = mode();
    if (line >= dispLines(m) || (textMode(m) && rowLine >= 8)) {
        for (int x = 0; x < 640; x++) out[x] = 0xFF000000u;
        return;
    }
    int cols = m < 4 ? 80 : 40;
    uint16_t len = MODE_LEN[m];
    int x = 0;
    for (int c = 0; c < cols; c++) {
        uint32_t ad = rowAddr + rowLine + c * 8;
        if (ad & 0x8000) ad -= len;
        uint8_t b = ram[ad & 0x7FFF];
        switch (m) {
            case 0: case 3:
                for (int i = 0; i < 8; i++, b <<= 1) out[x++] = colours[pal[(b & 0x80) ? 8 : 0]];
                break;
            case 1:
                for (int i = 0; i < 4; i++, b <<= 1) { uint32_t k = colours[pal[((b & 0x80) ? 8 : 0) | ((b & 0x08) ? 2 : 0)]]; out[x++] = k; out[x++] = k; }
                break;
            case 2:
                for (int i = 0; i < 2; i++, b <<= 1) {
                    uint32_t k = colours[pal[((b & 0x80) ? 8 : 0) | ((b & 0x20) ? 4 : 0) | ((b & 0x08) ? 2 : 0) | ((b & 0x02) ? 1 : 0)]];
                    for (int j = 0; j < 4; j++) out[x++] = k;
                }
                break;
            case 5:
                for (int i = 0; i < 4; i++, b <<= 1) {
                    uint32_t k = colours[pal[((b & 0x80) ? 8 : 0) | ((b & 0x08) ? 2 : 0)]];
                    for (int j = 0; j < 4; j++) out[x++] = k;
                }
                break;
            default:      // 4, 6
                for (int i = 0; i < 8; i++, b <<= 1) { uint32_t k = colours[pal[(b & 0x80) ? 8 : 0]]; out[x++] = k; out[x++] = k; }
                break;
        }
    }
}

void Electron::tapeLine() {
    outClock += LINE;
    if ((ctrl & 6) == 4 && (ctrl & 0x40)) {                 // cassette output, motor on
        if (txTimer > 0) { txTimer -= LINE; if (txTimer <= 0) { isr |= 0x20; updateIrq(); } }
        else if (!(isr & 0x20)) { isr |= 0x20; updateIrq(); }
        return;
    }
    if (!tapeDeckPlay || !(ctrl & 0x40) || (ctrl & 6) != 0) return;

    tapeTimer -= LINE;
    if (tapeTimer > 0) return;
    // Fast loading: don't run ahead of a loader that hasn't taken the last byte
    // yet: the ULA's, or (while the OS reads a block header) the OS's own buffer
    // byte at &BD, which its foreground code collects (&C0 bit 7 = waiting).
    // After a header, the OS checks it before it takes data (&C2 back to 0, then 4).
    bool waiting = (isr & 0x10) || (ram[0xC2] == 3 && (ram[0xC0] & 0x80)) || (ram[0xC2] == 0 && lastState == 3);
    if (fastTape && waiting && tapeStall < byteTime * 2) {
        tapeStall += LINE;
        tapeTimer = LINE;
        return;
    }
    tapeStall = 0;
    tapeTimer += fastTape ? std::max(400, byteTime / 10) : byteTime;
    while (tapePos < tapeEvents.size()) {
        uint16_t e = tapeEvents[tapePos++];
        if (e >= 0x300) { byteTime = CLOCK / std::max(1, int(e & 0xFF)); continue; }
        if (e < 0x100) {
            lastState = ram[0xC2];
            tapeLatch = uint8_t(e);
            isr = (isr | 0x10) & ~0x40;
        } else if (e == 0x100) {
            isr |= 0x40;
        }
        updateIrq();
        break;
    }
}

void Electron::endOfLine(int line) {
    if (line < 256) renderLine(line);
    // Next character row.
    int m = mode();
    if (line < dispLines(m)) {
        rowLine++;
        if (rowLine >= (textMode(m) ? 10 : 8)) {
            rowLine = 0;
            rowAddr += m < 4 ? 640 : 320;
            if (rowAddr & 0x8000) rowAddr -= MODE_LEN[m];
        }
    }
    if (line + 1 == 99) { isr |= 0x08; updateIrq(); }                  // real-time clock, 50 Hz
    if (line + 1 == dispLines(m)) { isr |= 0x04; updateIrq(); }        // end of the picture
    tapeLine();
    // Sound: the ULA counts a 62.5 kHz clock to n and flips the output: 1 MHz / (32 * (n + 1)).
    const double perLine = 44100.0 * LINE / CLOCK;
    sampleAcc += perLine;
    bool on = (ctrl & 6) == 2;
    double f = 1000000.0 / (32.0 * (soundDiv + 1));
    while (sampleAcc >= 1.0) {
        sampleAcc -= 1.0;
        double x = 0;
        if (on) {
            phase += f / 44100.0;
            phase -= std::floor(phase);
            x = phase < 0.5 ? 6000 : -6000;
        }
        double y = x - dcIn + 0.997 * dcOut;
        dcIn = x; dcOut = y;
        if (audioOut && audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, y)));
    }
}

// ------------------------------------------------------------------ keyboard and typing

void Electron::setKey(int key, bool down) {
    if (key == KEY_BREAK) {
        if (down && !breakHeld) cpu.reset();
        breakHeld = down;
        return;
    }
    if (key < 0 || key >= 56) return;
    int c = key >> 2, r = key & 3;
    if (down) keyCols[c] |= 1 << r; else keyCols[c] &= ~(1 << r);
}

namespace {
// Character -> key code (column * 4 + row), with SHIFT if needed.
int charKey(char ch, bool& shift) {
    shift = false;
    static const char* KEYS[14] = {"\x01\x01\x01 ", "\x01\x01\r\x01", "-\x01:\x01", "0P;/", "9OL.", "8IK,", "7UJM", "6YHN",
                                   "5TGB", "4RFV", "3EDC", "2WSX", "1QAZ", "\x01\x01\x01\x01"};
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    switch (ch) {
        case '"': shift = true; ch = '2'; break;
        case '*': shift = true; ch = ':'; break;
        case '+': shift = true; ch = ';'; break;
        case '=': shift = true; ch = '-'; break;
        case '!': shift = true; ch = '1'; break;
        case '<': shift = true; ch = ','; break;
        case '>': shift = true; ch = '.'; break;
        case '?': shift = true; ch = '/'; break;
        case '\n': ch = '\r'; break;
    }
    for (int c = 0; c < 14; c++) for (int r = 0; r < 4; r++) if (KEYS[c][r] == ch) return c * 4 + r;
    return -1;
}
}

void Electron::typeStep() {
    if (typeQueue.empty() || frameCount < typeAtFrame) return;
    bool sh;
    int k = charKey(typeQueue[0], sh);
    if (typeTimer == 0) { if (sh) setKey(KEY_SHIFT, true); if (k >= 0) setKey(k, true); }
    if (typeTimer == 3) { if (k >= 0) setKey(k, false); if (sh) setKey(KEY_SHIFT, false); }
    if (++typeTimer >= 6) { typeTimer = 0; typeQueue.erase(0, 1); }
}

// ------------------------------------------------------------------ frame

int Electron::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    typeStep();
    // The picture starts at the address set in the ULA.
    if (lineDone == 0) {
        screenAddr = uint16_t((addrLo << 1) | (addrHi << 9));
        if (!screenAddr) screenAddr = 0x8000 - MODE_LEN[mode()];
        rowAddr = screenAddr; rowLine = 0;
    }
    while (fc < FRAME) {
        int f0 = fc;
        cpu.step();
        if (plus3) { fdc.tick(fc - f0); plus3Lines(); }
        if (adcBusy > 0) adcBusy = std::max(0, adcBusy - (fc - f0));
        while (lineDone < LINES && fc >= (lineDone + 1) * LINE) endOfLine(lineDone++);
    }
    while (lineDone < LINES) endOfLine(lineDone++);
    fc -= FRAME;
    lineDone = 0;
    frameCount++;
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ loading

// ------------------------------------------------------------------ Plus 3

void Electron::plus3Control(uint8_t v) {
    plus3Ctrl = v;
    int d = (v & 1) ? 0 : (v & 2) ? 1 : -1;
    fdc.drive = (d >= 0 && disks[d].present()) ? &disks[d] : nullptr;
    fdc.side = (v >> 2) & 1;
    fdc.cyclesPerByte = (v & 8) ? 128 : 64;                 // single density: 64 us a byte at 2 MHz
}

// DRQ or INTRQ: NMI (its handler moves each byte).
void Electron::plus3Lines() {
    bool n = fdc.drq || fdc.intrq;
    if (n && !nmiLast) cpu.nmi();
    nmiLast = n;
}

bool Electron::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "ssd" || ext == "dsd" || ext == "adf" || ext == "adl") {
        bool adfs = ext == "adf" || ext == "adl";
        if (!(adfs ? haveAdfs : haveDfs)) { err = "The Plus 3 ROMs are missing"; return false; }
        WdDisk k;
        k.data.assign(data, data + len);
        k.firstSector = 0; k.secSize = 256;
        k.sectors = adfs ? 16 : 10;
        k.sides = (ext == "dsd" || ext == "adl") ? 2 : 1;
        k.tracks = int(len / (256 * k.sectors * k.sides));
        if (k.tracks == 0 || k.tracks > 84) { err = "That isn't an Electron disc image"; return false; }
        disks[0] = std::move(k);
        plus3 = true;
        if (autoStart) {
            powerOn();
            typeQueue = adfs ? "*ADFS\r*CAT\r" : "*DISC\r*CAT\r";
            typeAtFrame = 150;
        } else plus3Control(plus3Ctrl);
        return true;
    }
    if (ext == "uef") {
        std::vector<uint16_t> ev;
        if (!uefParse(data, len, ev, err)) return false;
        tapeEvents = std::move(ev);
        tapeDirty = false;
        tapePos = 0; tapeTimer = 0; byteTime = CLOCK / 120;
        tapeDeckPlay = true;
        if (autoStart) {
            powerOn();
            int exec = uefFirstExec(tapeEvents);
            bool basicProg = exec < 0 || (exec >= 0x8000 && exec < 0xC000);
            typeQueue = basicProg ? "CHAIN\"\"\r" : "*RUN\r";
            typeAtFrame = 60;
        }
        return true;
    }
    if (ext == "rom" || ext == "bin") {
        if (len < 0x2000 || len > 0x8000) { err = "A cartridge ROM should be 8K to 32K"; return false; }
        cart.assign(0x8000, 0xFF);
        if (len <= 0x2000) { memcpy(cart.data(), data, len); memcpy(cart.data() + 0x2000, data, len); }   // 8K mirrored
        else memcpy(cart.data(), data, len);
        if (len <= 0x4000) memcpy(cart.data() + 0x4000, cart.data(), 0x4000);
        powerOn();
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

void Electron::pickPlus3Roms() {
    if (!adfsChoices[adfsPick].empty()) { memcpy(adfsRom, adfsChoices[adfsPick].data(), 0x4000); haveAdfs = true; }
    if (!dfsChoices[dfsPick].empty()) { memcpy(dfsRom, dfsChoices[dfsPick].data(), 0x4000); haveDfs = true; }
}

void Electron::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) fastTape = value != 0;
    if (id == OPT_ELK_ADFS && value >= 0 && value < 3 && !adfsChoices[value].empty() && value != adfsPick) {
        adfsPick = value; pickPlus3Roms(); reset();
    }
    if (id == OPT_ELK_DFS && value >= 0 && value < 2 && !dfsChoices[value].empty() && value != dfsPick) {
        dfsPick = value; pickPlus3Roms(); reset();
    }
}

int Electron::getOption(int id) const {
    if (id == OPT_TAPE_MODIFIED) return tapeDirty ? 1 : 0;
    switch (id) {
        case OPT_FAST_LOAD: return fastTape ? 1 : 0;
        case OPT_MODEL: return 1;
        case OPT_ELK_ADFS: return adfsChoices[1].empty() && adfsChoices[2].empty() ? -1 : adfsPick;
        case OPT_ELK_DFS: return dfsChoices[1].empty() ? -1 : dfsPick;
        case OPT_DISK_LOADED: return disks[0].present();
        case OPT_DISK_MODIFIED: return disks[0].dirty;
        case OPT_DRIVE_BUSY: return plus3 && fdc.busy();
        default: return 0;
    }
}

// ------------------------------------------------------------------ snapshots

std::vector<uint8_t> Electron::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_ELECTRON);
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending);
    w.bytes(ram, sizeof ram);
    w.u8(isr); w.u8(ier); w.u8(addrLo); w.u8(addrHi); w.u8(ctrl); w.u8(soundDiv);
    w.bytes(pal, sizeof pal);
    w.u8(romSel); w.u8(intRom); w.u8(extRom); w.u8(tapeLatch);
    w.u32(uint32_t(fc)); w.u32(uint32_t(lineDone));
    w.u16(rowAddr); w.u8(uint8_t(rowLine));
    w.u32(uint32_t(tapePos)); w.u32(uint32_t(tapeTimer)); w.u32(uint32_t(byteTime));
    return w.v;
}

bool Electron::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_ELECTRON) return false;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8();
    r.bytes(ram, sizeof ram);
    isr = r.u8(); ier = r.u8(); addrLo = r.u8(); addrHi = r.u8(); ctrl = r.u8(); soundDiv = r.u8();
    r.bytes(pal, sizeof pal);
    romSel = r.u8(); intRom = r.u8(); extRom = r.u8(); tapeLatch = r.u8();
    fc = int(r.u32()); lineDone = int(r.u32());
    rowAddr = r.u16(); rowLine = r.u8();
    tapePos = std::min<size_t>(r.u32(), tapeEvents.size()); tapeTimer = int32_t(r.u32()); byteTime = int32_t(r.u32());
    memset(keyCols, 0, sizeof keyCols);
    typeQueue.clear();
    return r.ok;
}
