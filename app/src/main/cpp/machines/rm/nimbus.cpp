// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "nimbus.h"
#include "rmdisk.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
constexpr int FRAME_T = Nimbus::CLOCK / 50;
constexpr int LINES = 260;
constexpr int LINE_T = FRAME_T / LINES;
constexpr double IO_RATE = 11059200.0 / 12.0 / Nimbus::CLOCK;   // 8031 machine cycles per CPU cycle
constexpr int KBD_BYTE_T = Nimbus::CLOCK * 10 / 9600;            // one character at 9600 baud

// typing: scan codes for characters (unshifted, shifted)
struct KeyMap { char lo, hi; uint8_t code; };
const KeyMap KEYS[] = {
    {'1', '!', 0x02}, {'2', '"', 0x03}, {'3', 0, 0x04}, {'4', '$', 0x05}, {'5', '%', 0x06}, {'6', '^', 0x07},
    {'7', '&', 0x08}, {'8', '*', 0x09}, {'9', '(', 0x0A}, {'0', ')', 0x0B}, {'-', '_', 0x0C}, {'=', '+', 0x0D},
    {'\b', 0, 0x0E}, {'\t', 0, 0x0F},
    {'q', 'Q', 0x10}, {'w', 'W', 0x11}, {'e', 'E', 0x12}, {'r', 'R', 0x13}, {'t', 'T', 0x14}, {'y', 'Y', 0x15},
    {'u', 'U', 0x16}, {'i', 'I', 0x17}, {'o', 'O', 0x18}, {'p', 'P', 0x19}, {'[', '{', 0x1A}, {']', '}', 0x1B},
    {'\r', 0, 0x1C}, {'a', 'A', 0x1E}, {'s', 'S', 0x1F}, {'d', 'D', 0x20}, {'f', 'F', 0x21}, {'g', 'G', 0x22},
    {'h', 'H', 0x23}, {'j', 'J', 0x24}, {'k', 'K', 0x25}, {'l', 'L', 0x26}, {';', ':', 0x27}, {'\'', '@', 0x28},
    {'#', '~', 0x29}, {'\\', '|', 0x2B}, {'z', 'Z', 0x2C}, {'x', 'X', 0x2D}, {'c', 'C', 0x2E}, {'v', 'V', 0x2F},
    {'b', 'B', 0x30}, {'n', 'N', 0x31}, {'m', 'M', 0x32}, {',', '<', 0x33}, {'.', '>', 0x34}, {'/', '?', 0x35},
    {' ', 0, 0x39}, {27, 0, 0x01},
};
constexpr uint8_t SC_LSHIFT = 0x2A;
}

Nimbus::Nimbus(const uint8_t* rom, size_t romLen) : cpu(this), iocpu(this) {
    // SYS1 holds the odd bytes, SYS2 the even ones
    for (size_t i = 0; i < 0x8000; i++) {
        bios[i * 2 + 1] = i < romLen ? rom[i] : 0xFF;
        bios[i * 2] = 0x8000 + i < romLen ? rom[0x8000 + i] : 0xFF;
    }
    if (romLen > 0x10000) memcpy(hexec, rom + 0x10000, std::min<size_t>(0x1000, romLen - 0x10000));
    if (romLen >= 0x11000 + 32)
        for (int w = 0; w < 16; w++) eeprom[w] = uint16_t(rom[0x11000 + w * 2] | (rom[0x11000 + w * 2 + 1] << 8));
    bool blank = true;
    for (auto w : eeprom) if (w) blank = false;
    if (romLen < 0x11000 + 32 || blank)
        for (auto& w : eeprom) w = 0xFFFF;

    cpu.i186 = true;
    cpu.wordPenalty = 0;                        // a 16-bit bus
    per.memRead = [this](uint32_t a) { return read(a); };
    per.memWrite = [this](uint32_t a, uint8_t v) { write(a, v); };
    per.ioRead = [this](uint16_t p) { return in(p); };
    per.ioWrite = [this](uint16_t p, uint8_t v) { out(p, v); };
    per.slaveAck = [this](int) { return cascadeAck(); };
    sio.clock = [this](int c) { return per.outRate(c); };
    fdc.readyWithoutDrive = true;
    fdc.cyclesPerByte = 256;                    // 250 kbit/s at 8 MHz
    fdc.stepCycles = 24000; fdc.settleCycles = 8000;
    fdc.indexCycles = 1600000;                 // 300 rpm at 8 MHz
    ay.setClock(2000000, SAMPLE_RATE);
    reset();
}

void Nimbus::reset() {
    cpu.reset();
    per.reset();
    iocpu.reset();
    sio.reset();
    fdc.reset();
    ay.reset();
    via.reset();
    mcu80 = 0x07; bankMemory();
    iou92 = 0; reg400 = 0;
    ipc = Ipc();
    extVector = 0; sioLine = false; fdcIntLast = false;
    vx = vy = yline = upmode = mode = 0; colours = 0;
    memset(vmem, 0, sizeof vmem);
    for (auto& c : pal) c = 0xFF000000;
    eeState = 0; p1bits = 0xFF; ee = Ee();
    kbdOut.clear();
    fdc.drive = &disks[0];
}

// ------------------------------------------------------------------ memory

void Nimbus::bankMemory() {
    uint8_t sel = mcu80 & 0x1F;
    if ((sel & 0x07) != 0x07) return;
    // 1 MB: two 512K blocks (the motherboard's and the first on the expansion card)
    const int blockBase[3] = {0, 512, -1}, blockSize[3] = {512, 512, 0};
    for (int b = 0; b < 8; b++) {
        int map;
        switch (sel) {
            case 0x07: map = b < 3 ? b : -1; break;
            case 0x1F: map = b < 4 ? 0 : 1; break;
            case 0x0F: map = b < 4 ? 1 : 0; break;
            case 0x17: map = b < 4 ? 1 : 2; break;
            default: map = -1; break;
        }
        int ofs = sel == 0x07 ? 0 : (b % 4) * 128;
        if (map >= 0 && blockBase[map] >= 0 && ofs < blockSize[map]) region[b] = (blockBase[map] + ofs) * 1024;
        else region[b] = -1;
    }
}

uint8_t Nimbus::read(uint32_t a) {
    a &= 0xFFFFF;
    if (a >= 0xF0000) return bios[a - 0xF0000];
    int r = region[a >> 17];
    return r < 0 ? 0xFF : ram[size_t(r) + (a & 0x1FFFF)];
}

void Nimbus::write(uint32_t a, uint8_t v) {
    a &= 0xFFFFF;
    if (a >= 0xF0000) return;
    int r = region[a >> 17];
    if (r >= 0) ram[size_t(r) + (a & 0x1FFFF)] = v;
}

// ------------------------------------------------------------------ interrupts

void Nimbus::externalInt(uint8_t vector, bool on) {
    if (!on && vector != extVector) return;
    extVector = vector;
    per.extInt(0, on);
}

uint8_t Nimbus::cascadeAck() {
    per.extInt(0, false);
    if (extVector) return extVector;
    bool blocked = false;
    int i = sio.requesting(blocked);
    return i >= 0 ? sio.acknowledge(i) : sio.vectorFor(-1);
}

// ------------------------------------------------------------------ I/O

int Nimbus::fdcDrive() const {
    switch (reg400 & 0x0F) { case 0x02: return 1; case 0x04: return 2; case 0x08: return 3; default: return 0; }
}

uint8_t Nimbus::in(uint16_t port) {
    if (per.inPcb(port)) { uint16_t w = per.read(uint16_t(port & ~1)); return (port & 1) ? uint8_t(w >> 8) : uint8_t(w); }
    if (port < 0x32) { uint16_t w = videoRead(port >> 1); return (port & 1) ? uint8_t(w >> 8) : uint8_t(w); }
    if (port & 1) return 0xFF;                  // the 8-bit devices sit on the low byte lane
    switch (port) {
        case 0x80: return mcu80;
        case 0x92: return iou92;
        case 0xA0: {
            uint8_t v = 0xF0;
            if (joy & JOY_LEFT) v |= 0x01;
            if (joy & JOY_RIGHT) v |= 0x03;
            if (joy & JOY_DOWN) v |= 0x04;
            if (joy & JOY_UP) v |= 0x0C;
            return v;
        }
        case 0xA4: return uint8_t(0xC0 | ((joy & JOY_FIRE) ? 0x20 : 0));
        case 0xC0: {
            uint8_t v = ipc.out;
            ipc.statusIn &= ~0x04; ipc.statusOut &= ~0x04;
            return v;
        }
        case 0xC2: return ipc.statusOut;
        case 0xE0: return ay.read();
        case 0x410: {
            uint8_t v = 0x08;                   // SCSI: nothing there
            v |= (reg400 & 0x20) ? 0x04 : 0;    // motor
            uint64_t t = (base + uint64_t(cycles)) % uint64_t(CLOCK / 5);
            if (t >= 32000) v |= 0x02;          // index pulse (low while the hole passes)
            v |= 0x01;                          // disc not changed
            return v;
        }
        default: break;
    }
    if (port >= 0xF0 && port <= 0xF6) { int o = (port - 0xF0) >> 1; return sio.read(o & 1, o >> 1); }
    if (port >= 0x408 && port <= 0x40E) return fdc.read((port - 0x408) >> 1);
    if (port >= 0x480 && port <= 0x49E) return via.read((port - 0x480) >> 1);
    return 0xFF;
}

void Nimbus::out(uint16_t port, uint8_t v) {
    if (per.inPcb(port)) {
        // a byte write to the peripheral block: the other half stays
        uint16_t w = per.read(uint16_t(port & ~1));
        w = (port & 1) ? uint16_t((w & 0x00FF) | (v << 8)) : uint16_t((w & 0xFF00) | v);
        per.write(uint16_t(port & ~1), w);
        return;
    }
    if (port < 0x32) { if (!(port & 1)) videoWrite(port >> 1, v); return; }
    if (port & 1) return;
    switch (port) {
        case 0x80: mcu80 = v; bankMemory(); return;
        case 0x92: iou92 = v; return;
        case 0xA4: return;
        case 0xC0: case 0xC2:
            ipc.in = v;
            ipc.statusIn |= 0x02;
            if (port == 0xC0) ipc.statusIn &= ~0x01; else ipc.statusIn |= 0x01;
            ipc.statusOut |= 0x02;
            return;
        case 0xE0: ay.select(v); return;
        case 0xE2: ay.write(v); return;
        case 0x400: {
            reg400 = v;
            int d = fdcDrive();
            fdc.drive = d < 2 ? &disks[d] : nullptr;
            fdc.side = (v >> 4) & 1;
            return;
        }
        default: break;
    }
    if (port >= 0xF0 && port <= 0xF6) { int o = (port - 0xF0) >> 1; sio.write(o & 1, o >> 1, v); return; }
    if (port >= 0x408 && port <= 0x40E) {
        fdc.write((port - 0x408) >> 1, v);
        return;
    }
    if (port >= 0x480 && port <= 0x49E) {
        int r = (port - 0x480) >> 1;
        via.write(r, v);
        // the parallel printer, as on the BBC: port A's byte, strobed by CA2 as it's written; ACK on CA1
        if (r == 1) { printer.put(v); via.flagCA1(); }
        return;
    }
}

bool Nimbus::in16(uint16_t port, uint16_t& v) {
    if (port & 1) return false;
    if (per.inPcb(port)) { v = per.read(port); return true; }
    if (port < 0x32) { v = videoRead(port >> 1); return true; }
    v = uint16_t(in(port) | 0xFF00);
    return true;
}

bool Nimbus::out16(uint16_t port, uint16_t v) {
    if (port & 1) return false;
    if (per.inPcb(port)) { per.write(port, v); return true; }
    if (port < 0x32) { videoWrite(port >> 1, v); return true; }
    out(port, uint8_t(v));
    return true;
}

// ------------------------------------------------------------------ the 8031

uint8_t Nimbus::xread(uint16_t a) {
    if (a >= 0x100) return 0xFF;
    uint8_t v = 0;
    if ((a & 1) == 0) { v = ipc.in; ipc.statusOut &= ~0x02; ipc.statusIn &= ~0x02; }
    else v = ipc.statusIn;
    if ((a == 2 || a == 3) && (iou92 & 0x10)) externalInt(0x8C, true);
    return v;
}

void Nimbus::xwrite(uint16_t a, uint8_t v) {
    if (a >= 0x100) return;
    ipc.out = v;
    ipc.statusIn |= 0x04;
    switch (a & 3) {
        case 0: ipc.statusOut |= 0x04; ipc.statusOut &= ~0x01; break;
        case 1: ipc.statusOut |= 0x04 | 0x01; break;
        case 2: ipc.statusOut |= 0x04; ipc.statusOut &= ~0x01; if (iou92 & 0x10) externalInt(0x8F, true); break;
        case 3: ipc.statusOut |= 0x01; if (iou92 & 0x10) externalInt(0x8E, true); break;
    }
}

uint8_t Nimbus::portIn(int p) {
    if (p == 1) return uint8_t((p1bits & ~4) | (ee.dout ? 4 : 0));
    if (p == 3) return 0;
    return 0xFF;
}

void Nimbus::portOut(int p, uint8_t v) {
    if (p != 1) return;
    bool cs = v & 8;
    if (!cs) eeState = 0;
    else if (!(v & 2) || eeState == 2) eeState = 2;
    else if (!(p1bits & 8)) eeState = 1;
    else if (!(v & 1) && (p1bits & 1) && eeState == 1) eeState = 2;
    bool di = (v & 2) && eeState == 2;
    p1bits = v;
    eeLines(cs, v & 1, di);
}

// The 93C06: 16 words; start bit, a 2-bit opcode and a 6-bit address, clocked in on rising edges.
void Nimbus::eeLines(bool cs, bool clk, bool di) {
    if (!cs) {
        if (ee.cs) {
            // a write or erase finishes when CS goes low
            if (ee.phase == 4 && ee.enabled) {
                if (ee.cmd == 1) eeprom[ee.addr] = uint16_t(ee.shift);
                else if (ee.cmd == 3) eeprom[ee.addr] = 0xFFFF;
                else if (ee.cmd == 4) for (auto& w : eeprom) w = 0xFFFF;
                else if (ee.cmd == 5) for (auto& w : eeprom) w = uint16_t(ee.shift);
            }
            ee.phase = 0;
        }
        ee.cs = false; ee.clk = clk; ee.dout = true;
        return;
    }
    if (!ee.cs) {
        // CS rising; a clock edge in the same write is ignored
        ee.cs = true; ee.phase = 0; ee.dout = true; ee.clk = clk;
        return;
    }
    bool rising = clk && !ee.clk;
    ee.clk = clk;
    if (!rising) return;
    switch (ee.phase) {
        case 0:
            if (di) { ee.phase = 1; ee.bits = 0; ee.shift = 0; }
            break;
        case 1:
            ee.shift = (ee.shift << 1) | (di ? 1 : 0);
            // a 2-bit opcode and 6 address bits (the 93C06 uses the low 4)
            if (++ee.bits == 8) {
                int op = int(ee.shift >> 6) & 3;
                int a6 = int(ee.shift) & 63;
                ee.addr = a6 & 15;
                if (op == 2) { ee.phase = 3; ee.outBit = 15; ee.dout = false; }
                else if (op == 1) { ee.cmd = 1; ee.phase = 2; ee.bits = 0; ee.shift = 0; }
                else if (op == 3) { ee.cmd = 3; ee.phase = 4; }
                else {
                    switch (a6 >> 4) {
                        case 3: ee.enabled = true; ee.phase = 5; break;
                        case 0: ee.enabled = false; ee.phase = 5; break;
                        case 2: ee.cmd = 4; ee.phase = 4; break;
                        default: ee.cmd = 5; ee.phase = 2; ee.bits = 0; ee.shift = 0; break;
                    }
                }
            }
            break;
        case 2:
            ee.shift = (ee.shift << 1) | (di ? 1 : 0);
            if (++ee.bits == 16) ee.phase = 4;
            break;
        case 3:
            if (ee.outBit >= 0) { ee.dout = (eeprom[ee.addr] >> ee.outBit) & 1; ee.outBit--; }
            else ee.dout = true;
            break;
        default: break;
    }
}

// ------------------------------------------------------------------ video

uint8_t Nimbus::getPixel(int x, int y) const {
    if (x < 0 || x >= 640 || y < 0 || y >= 250) return 0;
    return (mode & 0x10) ? uint8_t(vmem[y][x] >> 2) : vmem[y][(x * 2) % 640];
}

void Nimbus::setPixel(int x, int y, uint8_t c) {
    if (x < 0 || x >= 640 || y < 0 || y >= 250) return;
    if (upmode & 0x08) vmem[y][x] ^= c; else vmem[y][x] = c;
}

uint16_t Nimbus::readPixelLine(int x, int y, int pixels, int bpp) {
    uint16_t colour = 0;
    x *= pixels;
    int i;
    for (i = 0; i < pixels - 1; i++) {
        colour = uint16_t(colour | getPixel(i + x, y));
        if (bpp == 1) colour = uint16_t(((colour == selectCol(x + i, colours & 0x0F)) ? 1 : 0) << 1);
        else colour = uint16_t(colour << bpp);
    }
    return uint16_t(colour | getPixel(x + i, y));
}

void Nimbus::writePixelLine(int x, int y, uint16_t data, int pixels, int bpp) {
    uint8_t mask = uint8_t((1 << bpp) - 1);
    x *= pixels;
    bool eighty = mode & 0x10;
    for (int i = pixels - 1; i >= 0; i--) {
        uint8_t c;
        if (bpp == 1) c = selectCol(x + i, (data & 1) ? (colours & 0x0F) : ((colours >> 4) & 0x0F));
        else if (eighty) c = uint8_t((data & mask) << 2);
        else c = uint8_t(data & mask);
        if (eighty) setPixel(x + i, y, c); else setPixel40(x + i, y, c);
        data >>= bpp;
    }
}

void Nimbus::movePixelLine(int x, int y, int pixels) {
    x *= pixels;
    if (yline >= 250 || y >= 250) return;
    for (int i = 0; i < pixels; i++) if (x + i < 640) vmem[yline][x + i] = vmem[y][x + i];
}

uint16_t Nimbus::readPixelData(int x, int y) {
    int m = upmode & 7;
    if (mode & 0x10) {
        if (m == 4) return readPixelLine(x, y, 4, 2);
        if (m == 6) return readPixelLine(x, y, 8, 2);
    } else if (m == 6) return readPixelLine(x, y, 4, 4);
    return 0;
}

void Nimbus::writePixelData(int x, int y, uint16_t data) {
    uint8_t fg = colours & 0x0F;
    if (mode & 0x10) {
        switch (upmode & 7) {
            case 0: writePixelLine(x, y, data, 16, 1); break;
            case 1: case 2: writePixelLine(x, y, data, 8, 1); break;
            case 3: case 7: setPixel(x, y, selectCol(x, fg)); break;
            case 4: writePixelLine(x, y, uint16_t((((data >> 8) & 0xFF) & (data & 0xFF)) | (~((data >> 8) & 0xFF) & readPixelLine(x, y, 4, 2))), 4, 2); break;
            case 5: movePixelLine(x, y, 16); break;
            case 6: writePixelLine(x, y, data, 8, 2); break;
        }
    } else {
        switch (upmode & 7) {
            case 0: writePixelLine(x, y, data, 8, 1); break;
            case 1: writePixelLine(x, y, data, 4, 2); break;
            case 2: setPixel40(x, y, fg); break;
            case 3: case 7: setPixel(x, y, fg); break;
            case 4: writePixelLine(x, y, uint16_t((((data >> 8) & 0xFF) & (data & 0xFF)) | (~((data >> 8) & 0xFF) & readPixelLine(x, y, 2, 4))), 2, 4); break;
            case 5: movePixelLine(x, y, 16); break;
            case 6: writePixelLine(x, y, data, 4, 4); break;
        }
    }
}

void Nimbus::changePalette(int bank, uint16_t c) {
    for (int n = bank * 4; n < bank * 4 + 4; n++) {
        int i = (c & 8) >> 3;
        auto p2 = [](int v) { return uint32_t(v * 0x55); };
        uint32_t r = p2((c & 2) | i), g = p2(((c & 4) >> 1) | i), b = p2(((c & 1) << 1) | i);
        pal[n] = 0xFF000000 | (r << 16) | (g << 8) | b;
        c >>= 4;
    }
}

uint16_t Nimbus::videoRead(int off) {
    switch (off) {
        case 0x00: case 0x08: return readPixelData(vx, vy);
        case 0x02: case 0x0A: return readPixelData(vx, ++vy);
        case 0x05: case 0x0D: return readPixelData(++vx, vy);
        case 0x10: return yline;
        case 0x11: return upmode;
        case 0x12: return colours;
        case 0x13: return mode;
        case 0x14: return uint16_t((cycles / LINE_T) % 0x0B);
        case 0x15: return vx;
        case 0x16: return vy;
        default: return 0;
    }
}

void Nimbus::videoWrite(int off, uint16_t data) {
    uint16_t c = data;
    uint16_t fill = uint16_t((colours & 0x0F) * 0x1111);
    switch (off) {
        case 0x00: case 0x08: break;
        case 0x09: c = fill; vx = data; break;
        case 0x01: vx = data; break;
        case 0x02: case 0x0A: vy++; break;
        case 0x0B: c = fill; vx = data; vy++; break;
        case 0x03: vx = data; vy++; break;
        case 0x05: case 0x0D: vx++; break;
        case 0x0E: c = fill; vy = data; break;
        case 0x06: vy = data; break;
        case 0x0F: c = fill; vy = data; vx++; break;
        case 0x07: vy = data; vx++; break;
        case 0x10: yline = data; return;
        case 0x11: upmode = data; return;
        case 0x12: colours = data; return;
        case 0x13: mode = data; return;
        case 0x14: case 0x15: case 0x16: case 0x17: changePalette(off - 0x14, data); return;
        case 0x18: break;
        default: return;
    }
    if (off & 0x08) writePixelData(vx, vy, c);
}

// ------------------------------------------------------------------ keyboard

void Nimbus::setKey(int key, bool down) {
    if (key <= 0 || key > 0x53) return;
    kbdOut.push_back(uint8_t(key | (down ? 0 : 0x80)));
}

void Nimbus::typeStep() {
    if (typeWait > 0) { typeWait--; return; }
    if (typeQueue.empty() || kbdOut.size() > 2) return;
    char ch = typeQueue[0];
    typeQueue.erase(0, 1);
    if (ch == '\n') ch = '\r';
    for (const auto& k : KEYS) {
        if (k.lo == ch) { kbdOut.push_back(k.code); kbdOut.push_back(uint8_t(k.code | 0x80)); break; }
        if (k.hi && k.hi == ch) {
            kbdOut.push_back(SC_LSHIFT); kbdOut.push_back(k.code);
            kbdOut.push_back(uint8_t(k.code | 0x80)); kbdOut.push_back(uint8_t(SC_LSHIFT | 0x80));
            break;
        }
    }
    typeWait = 2;
}

// ------------------------------------------------------------------ running

int Nimbus::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    const double perT = double(SAMPLE_RATE) / CLOCK;
    int n = 0;
    int viaAcc = 0;
    while (cycles < FRAME_T) {
        int dt = cpu.step();
        if (dt <= 0) dt = 1;
        // DMA: the FDC's DRQ goes to channel 1 when the control port lets it
        per.setDrq(1, fdc.drq && (reg400 & 0x80));
        per.runDma();
        per.tick(dt);
        sio.tick(dt);
        fdc.tick(dt);
        if (fdc.intrq != fdcIntLast) {
            fdcIntLast = fdc.intrq;
            if (iou92 & 0x01) externalInt(0x80, fdc.intrq);
        }
        bool blocked = false;
        bool line = sio.requesting(blocked) >= 0;
        if (line != sioLine) { sioLine = line; externalInt(0, line); }
        viaAcc += dt;
        if (viaAcc >= 8) { via.tick(viaAcc / 8); viaAcc %= 8; }
        per.extInt(3, via.irq());
        ioAcc += dt * IO_RATE;
        while (ioAcc >= 1.0) ioAcc -= iocpu.step();
        // the keyboard's characters
        if (!kbdOut.empty()) {
            kbdTimer += dt;
            if (kbdTimer >= KBD_BYTE_T) { kbdTimer = 0; sio.receive(0, kbdOut.front()); kbdOut.pop_front(); }
        } else kbdTimer = 0;
        sampleAcc += dt * perT;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            if (n < maxSamples) audio[n++] = int16_t(ay.sample() * 12000.0f);
        }
        cycles += dt;
    }
    cycles -= FRAME_T;
    base += FRAME_T;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) fb[y * W + x] = pal[vmem[y][x] & 15];
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ discs

bool Nimbus::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d > 1) { err = "The Nimbus has two drives"; return false; }
    WdDisk k;
    int mode2;
    if (!rmdisk::load(k, data, len, ext, mode2, err)) return false;
    disks[d] = std::move(k);
    imdMode[d] = mode2;
    if (fdcDrive() == d) fdc.drive = &disks[d];
    return true;
}

std::vector<uint8_t> Nimbus::driveImage(int d) {
    if (d < 0 || d > 1) return {};
    return rmdisk::save(disks[d], imdMode[d]);
}

void Nimbus::driveEject(int d) {
    if (d < 0 || d > 1) return;
    disks[d] = WdDisk();
    imdMode[d] = -1;
}

bool Nimbus::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) reset();
    return true;
}

int Nimbus::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return 1;
        case OPT_DISK_LOADED: return disks[0].present();
        case OPT_DISK_MODIFIED: return disks[0].dirty;
        case OPT_DRIVE_BUSY: return fdc.busy();
        default: return 0;
    }
}

std::string Nimbus::vectorsForTest() const {
    char b[200];
    snprintf(b, sizeof b, "req=%02X insvc=%02X pend=%d ext0=%02X tmr=%02X t0con=%04X t1con=%04X t2con=%04X dma1con=%04X extVec=%02X",
             per.in.request, per.in.inService, per.in.pending, per.in.ext[0], per.in.timer,
             per.tm[0].control, per.tm[1].control, per.tm[2].control, per.dma[1].control, extVector);
    return b;
}

std::vector<uint8_t> Nimbus::saveState() {
    // Memory and the video picture; the peripherals start again from reset.
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_NIMBUS);
    for (int i = 0; i < 8; i++) w.u16(cpu.r[i]);
    for (int i = 0; i < 4; i++) w.u16(cpu.sr[i]);
    w.u16(cpu.ip); w.u16(cpu.flags);
    w.bytes(ram.data(), ram.size());
    w.bytes(&vmem[0][0], sizeof vmem);
    for (auto c : pal) w.u32(c);
    w.u8(mcu80); w.u8(iou92); w.u8(reg400);
    w.u16(vx); w.u16(vy); w.u16(yline); w.u16(upmode); w.u16(colours); w.u16(mode);
    for (auto e : eeprom) w.u16(e);
    return w.v;
}

bool Nimbus::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1 || r.u8() != MACHINE_NIMBUS) return false;
    for (int i = 0; i < 8; i++) cpu.r[i] = r.u16();
    for (int i = 0; i < 4; i++) cpu.sr[i] = r.u16();
    cpu.ip = r.u16(); cpu.flags = r.u16();
    r.bytes(ram.data(), ram.size());
    r.bytes(&vmem[0][0], sizeof vmem);
    for (auto& c : pal) c = r.u32();
    mcu80 = r.u8(); iou92 = r.u8(); reg400 = r.u8();
    vx = r.u16(); vy = r.u16(); yline = r.u16(); upmode = r.u16(); colours = r.u16(); mode = r.u16();
    for (auto& e : eeprom) e = r.u16();
    bankMemory();
    return r.ok;
}
