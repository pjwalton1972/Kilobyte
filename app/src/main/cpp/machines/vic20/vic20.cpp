// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "vic20.h"
#include "../c64/cbmdisk.h"
#include "../../core/gcr.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>

// PAL VIC-20 colours.
static const uint32_t PALETTE[16] = {
    0xFF000000, 0xFFFFFFFF, 0xFFB61F21, 0xFF4DF0FF, 0xFFB43FFF, 0xFF44E237, 0xFF1A34FF, 0xFFDCD71B,
    0xFFCA5400, 0xFFE9B072, 0xFFE79293, 0xFF9AF7FD, 0xFFE09FFF, 0xFF8FE493, 0xFF8290FF, 0xFFE5DE85,
};

Vic20::Vic20(const uint8_t* roms, size_t len) : cpu(this) {
    memset(basic, 0xFF, sizeof basic); memset(kernal, 0xFF, sizeof kernal); memset(chargen, 0xFF, sizeof chargen);
    if (len >= 0x5000) {
        memcpy(basic, roms, 0x2000);
        memcpy(kernal, roms + 0x2000, 0x2000);
        memcpy(chargen, roms + 0x4000, 0x1000);
    }
    if (len >= 0x5000 + 0x4000) {
        drive.reset(new Drive1541(roms + 0x5000));
        drive->c64 = &iec;
    }
    memcpy(kernalPal, kernal, sizeof kernal);
    prn.setup(kernal, sizeof kernal);
    if (len >= 0x5000 + 0x4000 + 0x2000) { memcpy(kernalNtsc, roms + 0x9000, 0x2000); haveNtscKernal = true; }
    memset(fb, 0, sizeof fb);
    reset();
}

void Vic20::reset() {
    memset(ram, 0, sizeof ram);
    memset(block5, 0xFF, sizeof block5);
    for (int i = 0; i < 0x400; i++) colorRam[i] = 1;
    memset(vic, 0, sizeof vic);
    memset(keyMatrix, 0, sizeof keyMatrix);
    via1.reset(); via2.reset();
    rsTxBit = rsRxBit = -1; rsTxWait = false; rsRxT = 0;
    via1.setCA1(true);
    via1.setCB1(true);                           // RS-232 RxD idles high
    restoreDown = false;
    nmiLast = false;
    raster = 0; lineCycle = 0;
    tapeDeckPlay = false; tapeRemain = 0;
    typeQueue.clear(); injectPrg.clear(); runPhase = 0; idleFrames = 0;
    iec = Drive1541::Bus();
    driveDebt = 0;
    if (drive) drive->reset();
    cpu.reset();
    cpu.exact = true;
}

void Vic20::setVideoStandard(bool n) {
    if (n && !haveNtscKernal) n = false;
    ntsc = n;
    CLOCK = n ? 1022727 : 1108405;
    CYCLES_PER_LINE = n ? 65 : 71;
    LINES = n ? 261 : 312;
    // Where the text area normally sits, centred in the picture.
    X0 = n ? -12 : 8;
    Y0 = n ? 6 : 32;
    tPerSample = double(CLOCK) / SAMPLE_RATE;
    memcpy(kernal, n ? kernalNtsc : kernalPal, sizeof kernal);
    prn.setup(kernal, sizeof kernal);
    memset(fb, 0xFF, sizeof fb);
}

void Vic20::setOption(int id, int value) {
    if (id == OPT_VIDEO) {
        if ((value != 0) != ntsc) { setVideoStandard(value != 0); reset(); }
        return;
    }
    if (id == OPT_MODEL) {
        int c = value;
        if (c != MEM_NONE && c != MEM_3K && c != MEM_8K && c != MEM_16K && c != MEM_24K) c = MEM_16K;
        if (c != memConfig) { memConfig = c; reset(); }
    } else if (id == OPT_TRUE_DRIVE) trueDrive = value != 0;
}

int Vic20::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return memConfig;
        case OPT_VIDEO: return ntsc ? 1 : 0;
        case OPT_DISK_LOADED: return !d64.empty() || (drive && drive->hasDisk());
        case OPT_DISK_MODIFIED: return d64Writable && (d64Dirty || (drive && drive->modified));
        case OPT_TAPE_MODIFIED: return tapDirty || (rec.hasData() && !motorOn());
        case OPT_TRUE_DRIVE: return drive ? (trueDrive ? 1 : 0) : -1;
        case OPT_DRIVE_BUSY: return driveActive() && drive->motorOn();
        default: return 0;
    }
}

void Vic20::setKey(int key, bool down) {
    if (key == KEY_RESTORE) { restoreDown = down; via1.setCA1(!down); return; }
    if (key < 0 || key >= 64) return;
    // Key codes are VICE's matrix "row * 8 + column": the row is the VIA2
    // port A bit the key pulls low when its port B column is driven.
    int col = key & 7, row = key >> 3;
    if (down) keyMatrix[col] |= 1 << row; else keyMatrix[col] &= ~(1 << row);
}

// ---------------------------------------------------------------- memory

bool Vic20::ramAt(uint16_t a) const {
    if (a < 0x0400) return true;
    if (a < 0x1000) return memConfig == MEM_3K;
    if (a < 0x2000) return true;
    if (a < 0x4000) return memConfig >= MEM_8K;
    if (a < 0x6000) return memConfig >= MEM_16K;
    if (a < 0x8000) return memConfig >= MEM_24K;
    return false;
}

int Vic20::cartBlock(uint16_t a) const {
    if (a >= 0x2000 && a < 0x8000) return (a >> 13) - 1;
    if (a >= 0xA000 && a < 0xC000) return 3;
    return -1;
}

// What the VIC sees: its 16K space is $8000-$9FFF (A13 = 0) and $0000-$1FFF.
uint8_t Vic20::vicMem(uint16_t a14) {
    a14 &= 0x3FFF;
    uint16_t a = (a14 & 0x2000) ? (a14 & 0x1FFF) : (0x8000 | (a14 & 0x1FFF));
    if (a < 0x2000) return ramAt(a) ? ram[a] : 0xFF;
    if (a < 0x9000) return chargen[a & 0x0FFF];
    if (a >= 0x9400 && a < 0x9800) return colorRam[a & 0x3FF];
    return 0xFF;
}

void Vic20::updateVias() {
    // VIA1 port A: serial CLK/DATA in (1 = line high), joystick, cassette sense.
    bool clkLow = iec.clk || (driveActive() && drive->pullsClk());
    bool dataLow = iec.data || (driveActive() && drive->pullsData());
    uint8_t a = 0xFF;
    if (clkLow) a &= ~0x01;
    if (dataLow) a &= ~0x02;
    if (joy & JOY_UP) a &= ~0x04;
    if (joy & JOY_DOWN) a &= ~0x08;
    if (joy & JOY_LEFT) a &= ~0x10;
    if (joy & JOY_FIRE) a &= ~0x20;
    if (tapeDeckPlay || tapePos >= tapePulses.size()) a &= ~0x40;   // at the end of the tape: ready to record
    via1.inA = a;
    // VIA2: keyboard columns on port B, rows on port A; joystick right on PB7.
    uint8_t right = (joy & JOY_RIGHT) ? 0x7F : 0xFF;
    uint8_t pb = (via2.orb | ~via2.ddrb) & right;
    uint8_t pa = via2.ora | ~via2.ddra;
    uint8_t rows = 0xFF, cols = 0xFF;
    for (int c = 0; c < 8; c++) {
        if (!(pb & (1 << c))) rows &= ~keyMatrix[c];
        if (keyMatrix[c] & ~pa) cols &= ~(1 << c);
    }
    via2.inA = rows;
    via2.inB = cols & right;
}

// The KERNAL's RS-232 is bit-banged, so the modem's bytes become levels on
// RxD (PB0, and CB1 for the start bit's NMI) and CB2's levels become bytes.
void Vic20::rsClock() {
    uint32_t bitT = uint32_t(ram[0x0299] | (ram[0x029A] << 8));
    if (bitT < 100) bitT = uint32_t(CLOCK / 300);
    int bits = 8 - ((ram[0x0293] >> 5) & 3);
    // transmit: CB2, idle high
    bool tx = via1.cb2High();
    if (rsTxBit < 0) {
        if (rsTxWait) { if (tx) rsTxWait = false; }
        else if (!tx) { rsTxBit = 0; rsTxShift = 0; rsTxT = cycles + bitT * 3 / 2; }
    } else if (cycles >= rsTxT) {
        if (rsTxBit < bits) {
            if (tx) rsTxShift |= uint16_t(1 << rsTxBit);
            rsTxBit++; rsTxT += bitT;
        } else {
            serial.send(uint8_t(rsTxShift));
            rsTxBit = -1; rsTxWait = !tx;
        }
    }
    // receive: only once the KERNAL is listening for a start bit (CB1 interrupt on)
    if (rsRxBit < 0) {
        if (cycles >= rsRxT && (via1.ier & 0x10) && serial.pending()) {
            // After OPEN the KERNAL's receiver flag (RINONE, $A9) is still 0 until
            // its first sample sets it, so the first byte would be read a bit
            // late; start it as the KERNAL's own receiver reset ($F05B) does.
            if (ram[0xA9] == 0 && ram[0xA8] == 0) ram[0xA9] = 0x90;
            rsRxFrame = uint16_t((serial.take() << 1) | (0xFFFF << (bits + 1)));
            rsRxBit = 0; rsRxT = cycles;
        }
    }
    if (rsRxBit >= 0 && cycles >= rsRxT) {
        bool level = (rsRxFrame >> rsRxBit) & 1;
        via1.inB = uint8_t((via1.inB & ~1) | (level ? 1 : 0));
        via1.setCB1(level);
        rsRxT += bitT;
        if (++rsRxBit > bits + 2) rsRxBit = -1;   // the stop bit and one more idle bit
    }
}

void Vic20::updateIec() {
    // Outputs go through inverters: 1 pulls the line low.
    bool atn = (via1.ora & via1.ddra) & 0x80;
    iec.clk = (via2.pcr & 0x0E) == 0x0E;          // CA2 high
    iec.data = (via2.pcr & 0xE0) == 0xE0;         // CB2 high
    if (atn != iec.atn) {
        iec.atn = atn;
        if (drive) drive->atnChanged();
    }
}

uint8_t Vic20::memRead(uint16_t a) {
    if (a < 0x8000) {
        int cb = cartBlock(a);
        if (cb >= 0 && !cartRom[cb].empty()) return cartRom[cb][a & 0x1FFF];
        return ramAt(a) ? ram[a] : uint8_t(a >> 8);
    }
    if (a < 0x9000) return chargen[a & 0x0FFF];
    if (a < 0x9100) {
        int r = a & 15;
        if (r == 3) return (vic[3] & 0x7F) | ((raster & 1) << 7);
        if (r == 4) return (raster >> 1) & 0xFF;
        if (r == 6 || r == 7) return 0;
        if (r == 8 || r == 9) return 0xFF;
        return vic[r];
    }
    if (a < 0x9400) {
        if (!(a & 0x30)) return uint8_t(a >> 8);
        updateVias();
        uint8_t v = 0xFF;
        if (a & 0x10) v &= via1.read(a & 15);
        if (a & 0x20) v &= via2.read(a & 15);
        return v;
    }
    if (a < 0x9800) return (colorRam[a & 0x3FF] & 0x0F) | 0xF0;
    if (a < 0xA000) return uint8_t(a >> 8);
    if (a < 0xC000) return !cartRom[3].empty() ? cartRom[3][a & 0x1FFF] : block5[a & 0x1FFF];
    if (a < 0xE000) return basic[a & 0x1FFF];
    return kernal[a & 0x1FFF];
}

void Vic20::memWrite(uint16_t a, uint8_t v) {
    if (a < 0x8000) {
        int cb = cartBlock(a);
        if (cb >= 0 && !cartRom[cb].empty()) return;
        if (ramAt(a)) ram[a] = v;
        return;
    }
    if (a >= 0x9000 && a < 0x9100) { vic[a & 15] = v; return; }
    if (a >= 0x9100 && a < 0x9400) {
        if (a & 0x10) via1.write(a & 15, v);
        if (a & 0x20) via2.write(a & 15, v);
        updateIec();
        return;
    }
    if (a >= 0x9400 && a < 0x9800) { colorRam[a & 0x3FF] = v & 0x0F; return; }
    // Block 5 ($A000) RAM, for programs that load into it, unless a cartridge is there.
    if (a >= 0xA000 && a < 0xC000 && cartRom[3].empty()) block5[a & 0x1FFF] = v;
}

uint8_t Vic20::read(uint16_t a) {
    clock();
    return memRead(a);
}

void Vic20::write(uint16_t a, uint8_t v) {
    clock();
    memWrite(a, v);
}

// ---------------------------------------------------------------- timing

void Vic20::clock() {
    cycles++;
    via1.tick(1);
    via2.tick(1);
    {
        bool mo = motorOn();
        if (mo) rec.edge((via2.orb & via2.ddrb & 0x08) != 0, int64_t(cycles));
        else if (lastMotorRec) flushRecording();
        lastMotorRec = mo;
    }
    if (tapeDeckPlay && motorOn() && !tapePulses.empty()) {
        if (--tapeRemain <= 0) {
            if (tapePos >= tapePulses.size()) tapeDeckPlay = false;
            else {
                tapeRemain += tapePulses[tapePos++];
                via2.setCA1(false); via2.setCA1(true);       // one edge per pulse
            }
        }
    }
    if (driveActive()) {
        driveDebt += 1000000.0 / CLOCK;
        while (driveDebt > 0) driveDebt -= drive->step();
    }
    if (serial.enabled) rsClock();
    audioCycle();
    bool n = via1.irq();
    if (n && !nmiLast) cpu.nmi();
    nmiLast = n;
    cpu.irqLine = via2.irq();
    if (++lineCycle >= CYCLES_PER_LINE) {
        lineCycle = 0;
        renderLine();
        if (++raster >= LINES) { raster = 0; frameDone = true; }
    }
}

// ---------------------------------------------------------------- video

void Vic20::renderLine() {
    int y = raster - Y0;
    if (y < 0 || y >= H) return;
    uint32_t* o = fb + y * W;
    uint32_t border = PALETTE[vic[15] & 7], bg = PALETTE[vic[15] >> 4], aux = PALETTE[vic[14] >> 4];
    for (int x = 0; x < W; x++) o[x] = border;
    int cols = vic[2] & 0x7F, rows = (vic[3] >> 1) & 0x3F, ch = (vic[3] & 1) ? 16 : 8;
    int top = vic[1] * 2;
    if (cols == 0 || raster < top || raster >= top + rows * ch) return;
    int r = (raster - top) / ch, l = (raster - top) % ch;
    uint16_t vm = ((vic[5] & 0xF0) << 6) | ((vic[2] & 0x80) << 2);
    uint16_t cb = (vic[5] & 0x0F) << 10;
    uint16_t cr = (vic[2] & 0x80) << 2;
    int x0 = (vic[0] & 0x7F) * 4 - X0;
    bool reverse = !(vic[15] & 8);
    for (int c = 0; c < cols; c++) {
        int xs = x0 + c * 8;
        if (xs >= W) break;
        if (xs + 8 <= 0) continue;
        int idx = r * cols + c;
        uint8_t code = vicMem(vm + idx);
        uint8_t col = colorRam[(cr + idx) & 0x3FF] & 15;
        uint8_t bits = vicMem(cb + code * ch + l);
        uint32_t fg = PALETTE[col & 7];
        uint32_t px[8];
        if (col & 8) {
            uint32_t four[4] = {bg, border, fg, aux};
            for (int k = 0; k < 8; k += 2) px[k] = px[k + 1] = four[(bits >> (6 - k)) & 3];
        } else {
            if (reverse) bits = ~bits;
            for (int k = 0; k < 8; k++) px[k] = (bits & (0x80 >> k)) ? fg : bg;
        }
        for (int k = 0; k < 8; k++) { int x = xs + k; if (x >= 0 && x < W) o[x] = px[k]; }
    }
}

// ---------------------------------------------------------------- sound

void Vic20::audioCycle() {
    audioPos += 1.0;
    if (audioPos < tPerSample) return;
    audioPos -= tPerSample;
    static const int DIV[3] = {256, 128, 64};
    int sum = 0;
    for (int i = 0; i < 3; i++) {
        uint8_t reg = vic[10 + i];
        if (!(reg & 0x80)) continue;
        double f = double(CLOCK) / (DIV[i] * (128 - (reg & 0x7F)));
        phase[i] += f / SAMPLE_RATE;
        phase[i] -= (int)phase[i];
        if (phase[i] < 0.5) sum++;
    }
    uint8_t nr = vic[13];
    if (nr & 0x80) {
        double f = double(CLOCK) / (32 * (128 - (nr & 0x7F)));
        double p = phase[3] + f / SAMPLE_RATE;
        int steps = std::min(64, (int)p);
        phase[3] = p - (int)p;
        for (int s = 0; s < steps; s++) {
            uint32_t bit = ((noiseLfsr >> 22) ^ (noiseLfsr >> 17)) & 1;
            noiseLfsr = ((noiseLfsr << 1) | bit) & 0x7FFFFF;
        }
        if (noiseLfsr & 1) sum++;
    }
    float x = sum * (vic[14] & 15) / 60.0f;
    float y = x - dcIn + 0.995f * dcOut;
    dcIn = x; dcOut = y;
    int s = int(y * 16000.0f);
    if (audioCount < 2048) audioBuf[audioCount++] = (int16_t)std::max(-32768, std::min(32767, s));
}

// ---------------------------------------------------------------- frame

int Vic20::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    autostartStep();
    audioCount = 0;
    frameDone = false;
    while (!frameDone) {
        if (cpu.PC == 0xFFD5 && !driveActive() && trapLoad()) continue;
        if (cpu.PC == 0xFFD8 && !driveActive() && trapSave()) continue;
        if (prn.at(cpu.PC) && prn.trap(cpu, [this](uint16_t a) { return read(a); }, [this](uint16_t a, uint8_t v) { write(a, v); }, printer)) continue;
        cpu.step();
    }
    frameCount++;
    for (int y = std::max(0, LINES - Y0); y < H; y++) std::fill(fb + y * W, fb + (y + 1) * W, 0xFF000000u);
    memcpy(pixels, fb, sizeof fb);
    int n = std::min(audioCount, maxSamples);
    memcpy(audio, audioBuf, n * sizeof(int16_t));
    return n;
}

// ---------------------------------------------------------------- loading

bool Vic20::basicReady() {
    static const uint8_t ready[6] = {18, 5, 1, 4, 25, 46};
    uint16_t vm = ((vic[5] & 0xF0) << 6) | ((vic[2] & 0x80) << 2);
    int n = (vic[2] & 0x7F) * ((vic[3] >> 1) & 0x3F);
    if (n <= 0 || n > 1024) return false;
    for (int i = 0; i + 6 <= n; i++) {
        int k = 0;
        while (k < 6 && vicMem(vm + i + k) == ready[k]) k++;
        if (k == 6) return true;
    }
    return false;
}

int Vic20::configFor(uint16_t addr) const {
    if (addr == 0x1001) return MEM_NONE;
    if (addr == 0x0401) return MEM_3K;
    if (addr == 0x1201) return memConfig >= MEM_8K ? memConfig : MEM_16K;
    return memConfig;
}

void Vic20::setMemory(int config) { memConfig = config; }

void Vic20::autostartStep() {
    if (!injectPrg.empty() && basicReady()) {
        uint16_t addr = injectPrg[0] | (injectPrg[1] << 8);
        size_t len = injectPrg.size() - 2;
        for (size_t i = 0; i < len; i++) memWrite(uint16_t(addr + i), injectPrg[2 + i]);
        uint16_t end = addr + len;
        uint16_t basicStart = ram[0x2B] | (ram[0x2C] << 8);
        if (addr == basicStart) {
            for (int p : {0x2D, 0x2F, 0x31, 0xAE}) { ram[p] = end & 0xFF; ram[p + 1] = end >> 8; }
            typeQueue = "RUN\r";
        } else {
            typeQueue = "SYS" + std::to_string(addr) + "\r";
        }
        injectPrg.clear();
    }
    if (!typeQueue.empty() && frameCount >= typeAtFrame && basicReady() && ram[0xC6] == 0) {
        size_t n = std::min<size_t>(10, typeQueue.size());
        for (size_t i = 0; i < n; i++) ram[0x277 + i] = (uint8_t)typeQueue[i];
        ram[0xC6] = (uint8_t)n;
        typeQueue.erase(0, n);
    }
    // After LOAD: RUN once the computer is back at READY and nothing is loading.
    if (runPhase == 1 && typeQueue.empty() && ram[0xC6] == 0 && ram[0xCC] != 0) runPhase = 2;
    if (runPhase == 2) {
        bool busy = (tapeDeckPlay && motorOn()) || (driveActive() && drive->motorOn());
        idleFrames = (ram[0xCC] == 0 && !busy) ? idleFrames + 1 : 0;
        if (idleFrames > 25) { typeQueue = "RUN\r"; runPhase = 0; }
    }
}

// KERNAL LOAD ($FFD5) from the virtual drive (.D64 or a loose .PRG).
bool Vic20::trapLoad() {
    uint8_t dev = ram[0xBA], sa = ram[0xB9], len = ram[0xB7];
    if (dev < 8 || dev > 11 || (d64.empty() && loosePrg.empty())) return false;
    uint16_t fn = ram[0xBB] | (ram[0xBC] << 8);
    std::vector<uint8_t> pat;
    for (int i = 0; i < len; i++) pat.push_back(memRead(fn + i));
    auto colon = std::find(pat.begin(), pat.end(), ':');
    if (colon != pat.end()) pat.erase(pat.begin(), colon + 1);
    std::vector<uint8_t> file;
    bool found = false;
    if (!d64.empty() && pat.size() == 1 && pat[0] == '$') {
        file = cbmdisk::directory(d64, ram[0x2B] | (ram[0x2C] << 8)); found = true;
    } else if (!d64.empty()) {
        for (auto& f : cbmdisk::files(d64))
            if ((f.type & 7) == 2 && f.data.size() >= 2 && (pat.empty() || cbmdisk::matchName(f.name, pat))) { file = f.data; found = true; break; }
    } else if (!loosePrg.empty()) {
        file = loosePrg; found = true;
    }
    auto rts = [&]() {
        uint16_t lo = ram[0x100 | uint8_t(cpu.S + 1)], hi = ram[0x100 | uint8_t(cpu.S + 2)];
        cpu.S += 2;
        cpu.PC = ((hi << 8) | lo) + 1;
    };
    if (!found) {
        cpu.P |= M6502::FC; cpu.A = 4; ram[0x90] = 0x42;
        rts();
        return true;
    }
    uint16_t start = (sa == 0) ? (cpu.X | (cpu.Y << 8)) : (file[0] | (file[1] << 8));
    size_t n = file.size() - 2;
    if (cpu.A == 0) for (size_t i = 0; i < n; i++) memWrite(uint16_t(start + i), file[2 + i]);
    uint16_t end = start + n;
    cpu.X = end & 0xFF; cpu.Y = end >> 8;
    ram[0xAE] = cpu.X; ram[0xAF] = cpu.Y;
    ram[0x90] = 0;
    cpu.P &= ~M6502::FC;
    rts();
    return true;
}

// KERNAL SAVE ($FFD8) to the virtual disk drive: the file goes into the .D64.
bool Vic20::trapSave() {
    uint8_t dev = ram[0xBA], len = ram[0xB7];
    if (dev < 8 || dev > 11 || d64.empty()) return false;
    uint16_t fn = ram[0xBB] | (ram[0xBC] << 8);
    std::string name;
    for (int i = 0; i < len; i++) name += char(memRead(uint16_t(fn + i)));
    uint8_t zp = cpu.A;
    uint16_t start = ram[zp] | (ram[uint8_t(zp + 1)] << 8), end = cpu.X | (cpu.Y << 8);
    std::vector<uint8_t> data = {uint8_t(start), uint8_t(start >> 8)};
    for (uint32_t a = start; a < end; a++) data.push_back(memRead(uint16_t(a)));
    if (drive && drive->modified) { gcrTracksToD64(drive->gcrTracks(), d64); drive->modified = false; }
    int e = cbmdisk::saveFile(d64, name, data);
    uint16_t lo = ram[0x100 | uint8_t(cpu.S + 1)], hi = ram[0x100 | uint8_t(cpu.S + 2)];
    cpu.S += 2;
    cpu.PC = uint16_t(((hi << 8) | lo) + 1);
    if (e) { cpu.P |= M6502::FC; cpu.A = 5; ram[0x90] = 0x80; return true; }
    d64Dirty = true;
    if (drive) { bool m = drive->modified; drive->insert(d64ToGcr(d64)); drive->modified = m; }
    ram[0x90] = 0;
    cpu.P &= ~M6502::FC;
    return true;
}

std::vector<uint8_t> Vic20::diskImage() {
    if (!d64Writable) return {};
    if (drive && drive->modified) gcrTracksToD64(drive->gcrTracks(), d64);
    return d64;
}

// What the KERNAL wrote while the motor ran goes on the end of the tape.
void Vic20::flushRecording() {
    if (!rec.hasData()) { rec.take(); return; }
    bool first = rec.firstLevel;
    std::vector<uint32_t> p = rec.take();
    if (tapRaw.size() < 20) tapRaw = tapefile::cbmTapHeader("C64-TAPE-RAW", 2);
    tapRaw[12] = 1;
    tapefile::cbmTapAppend(tapRaw, p, first);
    tapDirty = true;
    std::vector<uint32_t> pulses;
    for (size_t q = 20; q < tapRaw.size();) {
        uint8_t b = tapRaw[q++];
        if (b) pulses.push_back(b * 8u);
        else if (q + 3 <= tapRaw.size()) { pulses.push_back(tapRaw[q] | (tapRaw[q + 1] << 8) | (tapRaw[q + 2] << 16)); q += 3; }
    }
    tapePulses = pulses;
    tapePos = tapePulses.size(); tapeRemain = 0;
}

bool Vic20::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    // Cartridges: .CRT (VICE format), raw ROM dumps, or .PRG files whose load
    // address is the start of a cartridge block.
    if (ext == "crt" || ext == "a0" || ext == "bin" || ext == "rom" || ext == "prg") {
        std::vector<std::pair<uint16_t, std::vector<uint8_t>>> parts;
        if (ext == "crt" && len >= 0x40 && memcmp(data, "VIC20 CARTRIDGE", 15) == 0) {
            uint32_t hdr = (data[0x10] << 24) | (data[0x11] << 16) | (data[0x12] << 8) | data[0x13];
            size_t p = (hdr >= 0x40 && hdr < len) ? hdr : 0x40;
            while (p + 16 <= len && memcmp(data + p, "CHIP", 4) == 0) {
                uint32_t plen = (data[p + 4] << 24) | (data[p + 5] << 16) | (data[p + 6] << 8) | data[p + 7];
                uint16_t addr = (data[p + 12] << 8) | data[p + 13], size = (data[p + 14] << 8) | data[p + 15];
                if (plen < 16 || p + 16 + size > len) break;
                parts.push_back({addr, std::vector<uint8_t>(data + p + 16, data + p + 16 + size)});
                p += plen;
            }
            if (parts.empty()) { err = "The cartridge file has no ROM"; return false; }
        } else if (ext == "prg") {
            if (len < 3) { err = "Empty .PRG file"; return false; }
            uint16_t addr = data[0] | (data[1] << 8);
            bool cart = (addr & 0x1FFF) == 0 && ((addr >= 0x2000 && addr < 0x8000) || addr == 0xA000) && len - 2 <= 0x2000 && len - 2 >= 0x400;
            if (cart) parts.push_back({addr, std::vector<uint8_t>(data + 2, data + len)});
        } else {
            // Raw dump: 2-byte load address header if the size says so, else $A000.
            if (len % 0x400 == 2) parts.push_back({uint16_t(data[0] | (data[1] << 8)), std::vector<uint8_t>(data + 2, data + len)});
            else parts.push_back({0xA000, std::vector<uint8_t>(data, data + len)});
        }
        if (!parts.empty()) {
            for (auto& [addr, bytes] : parts) {
                for (size_t off = 0; off < bytes.size(); off += 0x2000) {
                    int b = cartBlock(uint16_t(addr + off));
                    if (b < 0) continue;
                    std::vector<uint8_t> rom(0x2000, 0xFF);
                    size_t n = std::min<size_t>(0x2000, bytes.size() - off);
                    memcpy(rom.data(), bytes.data() + off, n);
                    if (n <= 0x1000) memcpy(rom.data() + 0x1000, rom.data(), 0x1000);   // 4K ROMs repeat
                    cartRom[b] = rom;
                }
            }
            if (autoStart) reset();
            return true;
        }
        // An ordinary program.
        for (auto& c : cartRom) c.clear();
        loosePrg.assign(data, data + len);
        uint16_t addr = data[0] | (data[1] << 8);
        if (autoStart) {
            memConfig = configFor(addr);
            reset();
            injectPrg = loosePrg;
        }
        return true;
    }
    if (ext == "d64" || ext == "nib" || ext == "g64") {
        if (autoStart) for (auto& c : cartRom) c.clear();
        if (ext == "d64") {
            if (len < 174848) { err = "Not a .D64 disk image"; return false; }
            d64.assign(data, data + len);
            d64Writable = true; d64Dirty = false;
            if (drive) { drive->insert(d64ToGcr(d64)); drive->modified = false; }
        } else {
            GcrTracks raw;
            if (drive && !loadGcrTracks(data, len, raw, err)) return false;
            std::vector<uint8_t> img;
            std::string decodeErr;
            bool decoded = gcrToD64(data, len, img, decodeErr);
            if (!decoded && !(drive && trueDrive)) { err = decodeErr; return false; }
            d64 = decoded ? std::move(img) : std::vector<uint8_t>();
            d64Writable = false; d64Dirty = false;
            if (drive) { drive->insert(std::move(raw)); drive->modified = false; }
        }
        loosePrg.clear();
        if (autoStart) {
            // Pick the memory size from the first program's load address.
            for (auto& f : cbmdisk::files(d64, false))
                if ((f.type & 7) == 2 && f.data.size() >= 2) { memConfig = configFor(f.data[0] | (f.data[1] << 8)); break; }
            reset();
            typeQueue = "LOAD\"*\",8,1\r";
            typeAtFrame = frameCount + 120;     // the VIC boots faster than the drive: give it 2 s
            runPhase = 1;
        }
        return true;
    }
    if (ext == "tap") {
        if (len < 20 || memcmp(data, "C64-TAPE-RAW", 12) != 0) { err = "Not a .TAP tape file"; return false; }
        int version = data[12];
        std::vector<uint32_t> pulses;
        for (size_t p = 20; p < len;) {
            uint8_t b = data[p++];
            if (b) pulses.push_back(b * 8u);
            else if (version >= 1 && p + 3 <= len) { pulses.push_back(data[p] | (data[p + 1] << 8) | (data[p + 2] << 16)); p += 3; }
            else pulses.push_back(256 * 8u);
        }
        tapePulses = pulses;
        tapePos = 0; tapeRemain = 0;
        tapRaw.assign(data, data + len); tapDirty = false; rec.take();
        if (autoStart) {
            for (auto& c : cartRom) c.clear();
            loosePrg.clear();
            int addr = tapeHeaderAddress();
            if (addr >= 0) memConfig = configFor(uint16_t(addr));
            reset();
            // PLAY stays down; the computer switches the motor itself.
            tapeDeckPlay = true;
            typeQueue = "LOAD\r";
            runPhase = 1;
        }
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

// The load address in the first KERNAL header on the tape (-1 if none), to
// choose the memory size before loading.
int Vic20::tapeHeaderAddress() const {
    auto kind = [](uint32_t p) { return p < 456 ? 0 : p < 608 ? 1 : 2; };   // short, medium, long
    std::vector<uint8_t> bytes;
    size_t i = 0, n = std::min<size_t>(tapePulses.size(), 400000);
    while (i + 20 < n && bytes.size() < 16) {
        if (kind(tapePulses[i]) == 2 && kind(tapePulses[i + 1]) == 1) {     // byte marker
            i += 2;
            uint8_t b = 0;
            bool ok = true;
            for (int bit = 0; bit < 8; bit++, i += 2) {
                int a = kind(tapePulses[i]), c = kind(tapePulses[i + 1]);
                if (a == 0 && c == 1) {} else if (a == 1 && c == 0) b |= 1 << bit; else { ok = false; break; }
            }
            if (!ok) { bytes.clear(); continue; }
            i += 2;                                                          // parity
            bytes.push_back(b);
            // The countdown before a header is $89..$81.
            if (bytes.size() <= 9 && b != 0x89 - (bytes.size() - 1)) bytes.clear();
        } else i++;
    }
    if (bytes.size() >= 12 && (bytes[9] == 1 || bytes[9] == 3)) return bytes[10] | (bytes[11] << 8);
    return -1;
}

// ---------------------------------------------------------------- save states

std::vector<uint8_t> Vic20::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_VIC20);
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending); w.u8(cpu.jammed);
    w.u8((uint8_t)memConfig);
    w.bytes(ram, sizeof ram);
    w.bytes(colorRam, sizeof colorRam);
    w.bytes(vic, sizeof vic);
    w.u16(raster); w.u8(lineCycle);
    via1.save(w); via2.save(w);
    w.u32((uint32_t)tapePos); w.u32((uint32_t)tapeRemain); w.u8(tapeDeckPlay);
    w.u8(nmiLast);
    w.u8(drive ? 1 : 0);
    if (drive) { w.u8(iec.atn); w.u8(iec.clk); w.u8(iec.data); drive->save(w); }
    return w.v;
}

bool Vic20::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_VIC20) return false;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8(); cpu.jammed = r.u8();
    memConfig = r.u8();
    r.bytes(ram, sizeof ram);
    r.bytes(colorRam, sizeof colorRam);
    r.bytes(vic, sizeof vic);
    raster = r.u16(); lineCycle = r.u8();
    via1.load(r); via2.load(r);
    uint32_t tp = r.u32(); int32_t trm = (int32_t)r.u32(); bool deck = r.u8();
    if (!tapePulses.empty()) { tapePos = std::min<size_t>(tp, tapePulses.size()); tapeRemain = trm; tapeDeckPlay = deck; }
    nmiLast = r.u8();
    if (r.i < len && r.u8() == 1 && drive) {
        iec.atn = r.u8(); iec.clk = r.u8(); iec.data = r.u8();
        drive->load(r);
    }
    driveDebt = 0;
    typeQueue.clear(); injectPrg.clear(); runPhase = 0;
    memset(keyMatrix, 0, sizeof keyMatrix);
    return r.ok;
}
