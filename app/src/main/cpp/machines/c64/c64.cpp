// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "c64.h"
#include "cbmdisk.h"
#include "../../core/state.h"
#include "../../core/gcr.h"
#include <cstring>
#include <algorithm>

// "Pepto" PAL palette.

static const uint32_t PALETTE[16] = {
    0xFF000000, 0xFFFFFFFF, 0xFF68372B, 0xFF70A4B2, 0xFF6F3D86, 0xFF588D43, 0xFF352879, 0xFFB8C76F,
    0xFF6F4F25, 0xFF433900, 0xFF9A6759, 0xFF444444, 0xFF6C6C6C, 0xFF9AD284, 0xFF6C5EB5, 0xFF959595,
};

C64::C64(const uint8_t* roms, size_t romLen, bool isC128) : cpu(this) {
    c128 = isC128;
    memset(basic, 0xFF, sizeof basic);
    memset(kernal, 0xFF, sizeof kernal);
    memset(chargen, 0, sizeof chargen);
    memset(basic128, 0xFF, sizeof basic128); memset(kernal128, 0xFF, sizeof kernal128); memset(chargen128, 0, sizeof chargen128);
    if (romLen >= 0x2000) memcpy(basic, roms, 0x2000);
    if (romLen >= 0x4000) memcpy(kernal, roms + 0x2000, 0x2000);
    if (romLen >= 0x5000) memcpy(chargen, roms + 0x4000, 0x1000);
    sid.setClock(CLOCK, SAMPLE_RATE);
    swift.setup(&serial, CLOCK, 3686400.0);
    if (c128) {
        if (romLen >= 0x6000) memcpy(chargen128, roms + 0x5000, 0x1000);
        if (romLen >= 0xE000) memcpy(basic128, roms + 0x6000, 0x8000);
        if (romLen >= 0x12000) memcpy(kernal128, roms + 0xE000, 0x4000);
    } else if (romLen >= 0x5000 + 0x4000) {
        drive = std::make_unique<Drive1541>(roms + 0x5000);
        drive->c64 = &iec;
    }
    memset(fb, 0, sizeof fb);
    reset();
}

void C64::reset() {
    swift.reset(); swiftNmi = false;
    for (int i = 0; i < 65536; i++) ram[i] = ram1[i] = (i & 0x40) ? 0xFF : 0x00;   // power-on pattern
    if (c128) {
        c128Mode = true;
        mmuCr = 0; mmuMcr = 0xB1; mmuRcr = 0; mmuP0h = 0; mmuP1h = 1;
        for (auto& p : mmuPcr) p = 0;
        vic2f = 0xFF; vic30 = 0;
        vdc.reset();
    }
    memset(colorRam, 0, sizeof colorRam);
    memset(keyMatrix, 0, sizeof keyMatrix);
    portDdr = 0x2F; portData = 0x37; portHold = 0x37; bit6Set = bit7Set = false;
    cia1.reset(); cia2.reset(); sid.reset();
    cart.reset();
    cia2NmiLast = false;
    memset(vic, 0, sizeof vic);
    raster = 0; lineCycle = 0; frameCycle = 0;
    irqLatch = irqMask = 0; rasterCompare = 0;
    collSS = collSB = 0;
    denSeen = false; displayState = false; badline = false; stallDone = false;
    vcBase = vc = rc = 0;
    vBorder = true;
    sprDma = sprDisplay = 0; sprExpFF = 0xFF;
    memset(sprMcBase, 0, sizeof sprMcBase);
    audioPos = 0; audioLastCycle = 0;
    tapeDeckPlay = false; tapeRemain = 0;
    typeQueue.clear(); injectPrg.clear();
    runAfterLoad = runAfterTape = tapeWasOn = false;
    tapeAutoMotor = lastMotor = false;
    motorOffFrames = 0; typeAtFrame = 0;
    iec = Drive1541::Bus();
    driveDebt = 0; preSynced = 0;
    diskRunPhase = 0; idleFrames = 0;
    if (drive) drive->reset();
    cpu.reset();
    cpu.exact = true;
    ba = false;
    startLine();
}

void C64::setVideoStandard(bool n) {
    ntsc = n;
    CLOCK = n ? 1022727 : 985248;
    CYCLES_PER_LINE = n ? 65 : 63;
    LINES = n ? 263 : 312;
    static const int PAL_FETCH[8] = {58, 60, 62, 1, 3, 5, 7, 9};
    static const int NTSC_FETCH[8] = {60, 62, 64, 1, 3, 5, 7, 9};
    memcpy(spriteFetchAt, n ? NTSC_FETCH : PAL_FETCH, sizeof spriteFetchAt);
    tPerSample = double(CLOCK) / SAMPLE_RATE;
    sid.setClock(CLOCK, SAMPLE_RATE);
    swift.setup(&serial, CLOCK, 3686400.0);
}

void C64::setOption(int id, int value) {
    if (id == OPT_VIDEO) {
        if ((value != 0) != ntsc) { setVideoStandard(value != 0); reset(); }
        return;
    }
    if (id == OPT_JOY_PORT) joyPort = value == 1 ? 1 : 2;
    else if (id == OPT_TRUE_DRIVE) trueDrive = value != 0;
    else if (id == OPT_FAST_LOAD) fastDisk = value != 0;
}

int C64::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return 64;
        case OPT_VIDEO: return ntsc ? 1 : 0;
        case OPT_JOY_PORT: return joyPort;
        case OPT_DISK_LOADED: return !d64.empty() || (drive && drive->hasDisk());
        case OPT_DISK_MODIFIED: return d64Writable && (d64Dirty || (drive && drive->modified));
        case OPT_TAPE_MODIFIED: return tapDirty || (rec.hasData() && !motorOn());
        case OPT_TRUE_DRIVE: return drive ? (trueDrive ? 1 : 0) : -1;
        case OPT_DRIVE_BUSY: return driveActive() && drive->motorOn();
        default: return 0;
    }
}

void C64::setKey(int key, bool down) {
    if (key == KEY_RESTORE) { if (down) cpu.nmi(); return; }
    if (key < 0 || key >= 64) return;
    int col = key >> 3, row = key & 7;
    if (down) keyMatrix[col] |= 1 << row; else keyMatrix[col] &= ~(1 << row);
}

// ---------------------------------------------------------------- memory

uint8_t C64::memRead(uint16_t a) {
    if (a < 2) {
        if (a == 0) return portDdr;
        // Inputs: bits 0-2 and 4 are pulled up (bit 4 low = PLAY pressed), bit 3
        // and 5 hold the last level driven, bits 6-7 float and slowly lose charge.
        if (bit6Set && cycles > bit6Fall) bit6Set = false;
        if (bit7Set && cycles > bit7Fall) bit7Set = false;
        // After autostart the PLAY key counts as held down (the motor is
        // what the computer controls), so later loads don't wait for it.
        // At the end of the tape (or with none) the deck is ready to record.
        bool sense = tapeDeckPlay || (tapeAutoMotor && tapePos < tapePulses.size()) || tapePos >= tapePulses.size();
        uint8_t inputs = 0x07 | (sense ? 0 : 0x10) | (portHold & 0x08) | (bit6Set ? 0x40 : 0) | (bit7Set ? 0x80 : 0);
        if (c128) inputs = uint8_t((inputs & ~0x40) | (capsLock ? 0 : 0x40));     // CAPS LOCK sense
        return (portData & portDdr) | (inputs & ~portDdr);
    }
    if (c128Mode) return mem128Read(a);
    uint8_t b = portBits();
    bool lo = b & 1, hi = b & 2, ch = b & 4;
    if (cart.present()) {
        // The PLA with a cartridge on the expansion port.
        bool ex = cart.exrom, gm = cart.game, ultimax = cart.ultimax();
        if (ultimax) {
            if (a < 0x1000) return ram[a];
            if (a >= 0x8000 && a < 0xA000) return cart.readRomL(a);
            if (a >= 0xE000) return cart.readRomH(a);
            if (a >= 0xD000 && a < 0xE000) return ioRead(a);
            return 0xFF;                                  // nothing mapped
        }
        if (a >= 0x8000 && a < 0xA000 && ex && lo && hi) return cart.readRomL(a);
        if (a >= 0xA000 && a < 0xC000 && ex && gm && hi) return cart.readRomH(a);
    }
    if (a < 0xA000) return ram[a];
    if (a < 0xC000) return (lo && hi) ? basic[a - 0xA000] : ram[a];
    if (a < 0xD000) return ram[a];
    if (a < 0xE000) {
        if (lo || hi) return ch ? ioRead(a) : chargen[a & 0x0FFF];
        return ram[a];
    }
    return hi ? kernal[a - 0xE000] : ram[a];
}

// ---------------------------------------------------------------- C128 memory (MMU)

bool C64::mmuRead(uint16_t a, uint8_t& v) {
    switch (a & 0x0F) {
        case 0: v = mmuCr; return true;
        case 1: case 2: case 3: case 4: v = mmuPcr[(a & 0x0F) - 1]; return true;
        case 5: v = uint8_t((mmuMcr & 0x79) | 0x06 | (key4080 ? 0 : 0x80)); return true;
        case 6: v = uint8_t(mmuRcr | 0x30); return true;
        case 7: v = 0; return true;
        case 8: v = uint8_t(mmuP0h | 0xF0); return true;
        case 9: v = 1; return true;
        case 10: v = uint8_t(mmuP1h | 0xF0); return true;
        case 11: v = 0x20; return true;                                       // 128K, MMU version 0
        default: v = 0xFF; return true;
    }
}

uint8_t C64::mem128Read(uint16_t a) {
    if (a >= 0xFF00 && a < 0xFF05) { uint8_t v; mmuRead(uint16_t(0xD500 + (a & 0xFF)), v); return v; }
    int bank = (mmuCr >> 6) & 1;
    if (a < 0x4000) return ramBank(bank, a);
    if (a < 0x8000) return (mmuCr & 0x02) ? ramBank(bank, a) : basic128[a - 0x4000];
    if (a < 0xC000) {
        switch ((mmuCr >> 2) & 3) {
            case 0: return basic128[a - 0x4000];
            case 3: return ramBank(bank, a);
            default: return 0xFF;                                             // function ROMs: none fitted
        }
    }
    if (a >= 0xD000 && a < 0xE000 && !(mmuCr & 0x01)) return ioRead(a);
    switch ((mmuCr >> 4) & 3) {
        case 0: return (a >= 0xD000 && a < 0xE000) ? chargen128[a & 0x0FFF] : kernal128[a - 0xC000];
        case 3: return ramBank(bank, a);
        default: return 0xFF;
    }
}

void C64::mem128Write(uint16_t a, uint8_t v) {
    if (a >= 0xFF00 && a < 0xFF05) {
        if (a == 0xFF00) mmuCr = v;
        else mmuCr = mmuPcr[a - 0xFF01];                                     // load a preset configuration
        return;
    }
    if (a >= 0xD000 && a < 0xE000 && !(mmuCr & 0x01)) { ioWrite(a, v); return; }
    ramBank((mmuCr >> 6) & 1, a) = v;
}

// The CPU's bus: every access is one clock cycle. RDY (the VIC's BA line)
// stops the CPU on read cycles while the VIC needs the bus.
uint8_t C64::read(uint16_t a) {
    clock();
    while (ba) { cpu.stalled(); clock(); }
    if (ioLog && a >= 0xD000 && a < 0xE000) { uint8_t v = memRead(a); ioLog(false, a, v, cycles); return v; }
    return memRead(a);
}

void C64::write(uint16_t a, uint8_t v) {
    clock();
    if (ioLog && a >= 0xD000 && a < 0xE000) ioLog(true, a, v, cycles);
    memWrite(a, v);
}

void C64::portWritten() {
    const uint64_t FALL = 350000;
    if (portDdr & 0x40) { bit6Set = portData & 0x40; bit6Fall = cycles + FALL; }
    if (portDdr & 0x80) { bit7Set = portData & 0x80; bit7Fall = cycles + FALL; }
    portHold = (portHold & ~portDdr) | (portData & portDdr);
}

void C64::memWrite(uint16_t a, uint8_t v) {
    if (a < 2) {
        if (a == 0) portDdr = v; else portData = v;
        portWritten();
        if (motorOn()) rec.edge((portData & portDdr & 0x08) != 0, int64_t(cycles));
        ram[a] = v;
        return;
    }
    if (c128Mode) { mem128Write(a, v); return; }
    if (cart.present() && cart.ultimax()) {
        // Ultimax: only the first 4K of RAM and the I/O area are there.
        if (a < 0x1000) ram[a] = v;
        else if (a >= 0xD000 && a < 0xE000) ioWrite(a, v);
        return;
    }
    if (a >= 0xD000 && a < 0xE000) {
        uint8_t b = portBits();
        if ((b & 3) && (b & 4)) { ioWrite(a, v); return; }
    }
    ram[a] = v;
}

uint8_t C64::joyBits() const {
    uint8_t j = 0;
    if (joy & 8) j |= 0x01;     // up
    if (joy & 4) j |= 0x02;     // down
    if (joy & 2) j |= 0x04;     // left
    if (joy & 1) j |= 0x08;     // right
    if (joy & 16) j |= 0x10;    // fire
    return j;
}

uint8_t C64::keyRows(uint8_t colsLow) const {
    uint8_t r = 0xFF;
    for (int c = 0; c < 8; c++) if (colsLow & (1 << c)) r &= ~keyMatrix[c];
    if (c128) for (int k = 0; k < 3; k++) if (!(vic2f & (1 << k))) r &= ~extKeys[k];
    return r;
}

uint8_t C64::keyCols(uint8_t rowsLow) const {
    uint8_t r = 0xFF;
    for (int c = 0; c < 8; c++) if (keyMatrix[c] & rowsLow) r &= ~(1 << c);
    return r;
}

uint8_t C64::vicRead(uint16_t a14) {
    int bank = 3 - (cia2.portA() & 3);
    a14 &= 0x3FFF;
    // In Ultimax mode the VIC sees the cartridge's ROMH at $3000-$3FFF.
    if (cart.present() && cart.ultimax() && (a14 & 0x3000) == 0x3000) return cart.readRomH(0xF000 | (a14 & 0x0FFF));
    if (c128) {
        // In C128 mode the port's bit 2 hides the character ROM from the VIC (bitmap screens at $1C00).
        bool rom = !c128Mode || !(portBits() & 4);
        if (rom && (bank == 0 || bank == 2) && (a14 & 0x3000) == 0x1000) return (c128Mode ? chargen128 : chargen)[a14 & 0x0FFF];
        uint16_t a = uint16_t((bank << 14) | a14);
        return (mmuRcr & 0x40) ? ram1[a] : ram[a];
    }
    if ((bank == 0 || bank == 2) && (a14 & 0x3000) == 0x1000) return chargen[a14 & 0x0FFF];
    return ram[(bank << 14) | a14];
}

uint8_t C64::ioRead(uint16_t a) {
    if (a < 0xD400) {
        int r = a & 0x3F;
        switch (r) {
            case 0x11: return (vic[0x11] & 0x7F) | ((raster & 0x100) >> 1);
            case 0x12: return raster & 0xFF;
            case 0x13: case 0x14: return 0;
            case 0x16: return vic[0x16] | 0xC0;
            case 0x18: return vic[0x18] | 0x01;
            case 0x19: return irqLatch | 0x70 | ((irqLatch & irqMask) ? 0x80 : 0);
            case 0x1A: return irqMask | 0xF0;
            case 0x1E: { uint8_t v = collSS; collSS = 0; return v; }
            case 0x1F: { uint8_t v = collSB; collSB = 0; return v; }
            default:
                if (r >= 0x20 && r <= 0x2E) return vic[r] | 0xF0;
                if (c128 && r == 0x2F) return vic2f | 0xF8;
                if (c128 && r == 0x30) return vic30 | 0xFC;
                if (r > 0x2E) return 0xFF;
                return vic[r];
        }
    }
    if (c128 && a >= 0xD500 && a < 0xD800) {
        if (a < 0xD600) { uint8_t v; mmuRead(a, v); return v; }
        if (a < 0xD700) return (a & 1) ? vdc.readData() : vdc.readStatus();
        return 0xFF;
    }
    if (a < 0xD800) { audioAdvance(frameCycle); return sid.read(a & 0x1F); }
    if (a < 0xDC00) return (colorRam[a & 0x3FF] & 0x0F) | 0xF0;
    if (a < 0xDD00) {
        int r = a & 0x0F;
        uint8_t j = joyBits();
        uint8_t extA = keyCols(~cia1.portB()) & (joyPort == 2 ? ~j : 0xFF);
        uint8_t extB = keyRows(~cia1.portA()) & (joyPort == 1 ? ~j : 0xFF);
        uint8_t v = cia1.read(r, extA, extB);
        if (r == 13) updateIrq();
        return v;
    }
    if (a < 0xDE00) {
        int r = a & 0x0F;
        uint8_t extA;
        if (driveActive()) {
            bool clkLow = iec.clk || drive->pullsClk();
            bool dataLow = iec.data || drive->pullsData();
            extA = 0x3F | (clkLow ? 0 : 0x40) | (dataLow ? 0 : 0x80);
        } else {
            // No drive on the bus: CLK/DATA in follow what the C64 drives.
            uint8_t pa = cia2.portA();
            extA = 0x3F | ((pa & 0x10) ? 0 : 0x40) | ((pa & 0x20) ? 0 : 0x80);
        }
        uint8_t v = cia2.read(r, extA, 0xFF);
        if (r == 13) updateIrq();
        return v;
    }
    if (cart.present()) return a < 0xDF00 ? cart.readIO1(a) : cart.readIO2(a);
    if (swiftOn() && a < 0xDF00) return swift.read(a & 3);
    return 0xFF;
}

void C64::ioWrite(uint16_t a, uint8_t v) {
    if (a < 0xD400) {
        int r = a & 0x3F;
        switch (r) {
            case 0x11: {
                vic[0x11] = v;
                uint16_t old = rasterCompare;
                rasterCompare = (rasterCompare & 0xFF) | ((v & 0x80) << 1);
                if (raster == 0x30 && (v & 0x10)) denSeen = true;
                // Only a compare value that newly matches the line raises the IRQ.
                if (rasterCompare != old && raster == rasterCompare) { irqLatch |= 1; updateIrq(); }
                break;
            }
            case 0x12: {
                uint16_t old = rasterCompare;
                rasterCompare = (rasterCompare & 0x100) | v;
                if (rasterCompare != old && raster == rasterCompare) { irqLatch |= 1; updateIrq(); }
                break;
            }
            case 0x19: irqLatch &= ~(v & 0x0F); updateIrq(); break;
            case 0x1A: irqMask = v & 0x0F; updateIrq(); break;
            case 0x1E: case 0x1F: break;
            default:
                if (r < 0x2F) vic[r] = v;
                else if (c128 && r == 0x2F) vic2f = v;
                else if (c128 && r == 0x30) vic30 = v;
                break;
        }
        return;
    }
    if (c128 && a >= 0xD500 && a < 0xD800) {
        if (a < 0xD600) {
            switch (a & 0x0F) {
                case 0: mmuCr = v; break;
                case 1: case 2: case 3: case 4: mmuPcr[(a & 0x0F) - 1] = v; break;
                case 5:
                    mmuMcr = uint8_t((mmuMcr & 0x80) | (v & 0x7F));
                    if (v & 0x40) { c128Mode = false; typeAtFrame = frameCount + 200; }   // GO64
                    break;
                case 6: mmuRcr = v; break;
                case 8: mmuP0h = v; break;
                case 10: mmuP1h = v; break;
                default: break;
            }
        } else if (a < 0xD700) {
            if (a & 1) vdc.writeData(v); else vdc.writeAddress(v);
        }
        return;
    }
    if (a < 0xD800) { audioAdvance(frameCycle); sid.write(a & 0x1F, v); return; }
    if (a < 0xDC00) { colorRam[a & 0x3FF] = v & 0x0F; return; }
    if (a < 0xDD00) { cia1.write(a & 0x0F, v); updateIrq(); return; }
    if (a < 0xDE00) {
        cia2.write(a & 0x0F, v);
        if ((a & 0x0F) == 0 || (a & 0x0F) == 2) updateIec();
        updateIrq();
        return;
    }
    if (cart.present()) { if (a < 0xDF00) cart.writeIO1(a, v); else cart.writeIO2(a, v); }
    else if (swiftOn() && a < 0xDF00) swift.write(a & 3, v);
}

void C64::updateIec() {
    // CIA2 PA3/4/5 drive ATN/CLK/DATA through inverters: 1 = pull the line low.
    uint8_t out = cia2.pra & cia2.ddra;
    bool atn = out & 0x08;
    iec.clk = out & 0x10;
    iec.data = out & 0x20;
    if (atn != iec.atn) {
        iec.atn = atn;
        if (drive) drive->atnChanged();
    }
}

void C64::driveRun(int c64Cycles) {
    if (!driveActive()) return;
    driveDebt += c64Cycles * (1000000.0 / CLOCK);
    while (driveDebt > 0) driveDebt -= drive->step();
}

void C64::updateIrq() {
    cpu.irqLine = (irqLatch & irqMask & 0x0F) || cia1.irq();
    bool n = cia2.irq();
    if (n && !cia2NmiLast) cpu.nmi();
    cia2NmiLast = n;
}

// ---------------------------------------------------------------- VIC-II

bool C64::badlineCondition() const {
    return raster >= 0x30 && raster <= 0xF7 && denSeen && (raster & 7) == (vic[0x11] & 7);
}

void C64::startLine() {
    badline = false;
    if (raster == 0x30) denSeen = (vic[0x11] & 0x10) != 0;
    int top = (vic[0x11] & 8) ? 51 : 55, bottom = (vic[0x11] & 8) ? 251 : 247;
    if (raster == bottom) vBorder = true;
    if (raster == top && (vic[0x11] & 0x10)) vBorder = false;
    // Which cycles of this line the sprite DMA needs the bus for: BA goes low
    // three cycles before a sprite's pointer fetch. Sprites 3-7 finish the
    // fetches that started at the end of the previous line.
    memset(spriteBa, 0, sizeof spriteBa);
    for (int n = 3; n < 8; n++)
        if (sprDma & (1 << n)) for (int c = 1; c <= spriteFetchAt[n] + 1; c++) if (c >= spriteFetchAt[n] - 3) spriteBa[c] = 1;
}

// Cycles 15/16: the sprite data counters move on; a finished sprite stops.
// Then work out which sprites will fetch at the end of this line.
void C64::spriteCounters() {
    for (int n = 0; n < 8; n++) {
        if (!(sprDma & (1 << n))) continue;
        if (sprExpFF & (1 << n)) sprMcBase[n] = (sprMcBase[n] + 3) & 63;
        // DMA stops; the line already fetched (the sprite's 21st) is still shown.
        if (sprMcBase[n] == 63) sprDma &= ~(1 << n);
    }
    for (int n = 0; n < 8; n++) {
        bool on = (sprDma & (1 << n)) || ((vic[0x15] & (1 << n)) && vic[1 + n * 2] == (raster & 0xFF));
        if (!on) continue;
        int p = spriteFetchAt[n];
        if (n <= 2) for (int c = p - 3; c <= p + 1; c++) spriteBa[c] = 1;
        else for (int c = CYCLES_PER_LINE + (p - 3); c <= CYCLES_PER_LINE; c++) if (c >= 55) spriteBa[c] = 1;
    }
}

// A sprite's pointer and data fetch, in its own cycles (58/60/62 of a line
// for sprites 0-2, 1-9 of the next line for sprites 3-7).
void C64::spriteFetch(int n) {
    if (!(sprDma & (1 << n))) return;
    uint16_t vm = (vic[0x18] & 0xF0) << 6;
    uint16_t ptr = vicRead(vm + 0x3F8 + n) * 64;
    uint32_t b = 0;
    for (int k = 0; k < 3; k++) { b = (b << 8) | vicRead(ptr + sprMc[n]); sprMc[n] = (sprMc[n] + 1) & 63; }
    sprData[n] = b;
}

// Cycles 55-58 of a line: sprites whose Y matches start, and the data
// counters are set up for the fetches that follow.
void C64::spriteLineEnd() {
    for (int n = 0; n < 8; n++) {
        uint8_t bit = 1 << n;
        if (!(vic[0x17] & bit)) sprExpFF |= bit;
        else sprExpFF ^= bit;
    }
    for (int n = 0; n < 8; n++) {
        uint8_t bit = 1 << n;
        if ((vic[0x15] & bit) && vic[1 + n * 2] == (raster & 0xFF) && !(sprDma & bit)) {
            sprDma |= bit;
            sprMcBase[n] = 0;
            if (vic[0x17] & bit) sprExpFF &= ~bit;
        }
    }
    for (int n = 0; n < 8; n++) {
        uint8_t bit = 1 << n;
        sprMc[n] = sprMcBase[n];
        if ((sprDma & bit) && vic[1 + n * 2] == (raster & 0xFF)) sprDisplay |= bit;
        if (!(sprDma & bit)) sprDisplay &= ~bit;
    }
}

void C64::endLine() {
    if (displayState) vc = (vc + 40) & 0x3FF;
    if (rc == 7) { vcBase = vc; displayState = badlineCondition(); }
    if (displayState) rc = (rc + 1) & 7;
    raster++;
    if (raster >= LINES) {
        raster = 0;
        vcBase = 0;
        audioAdvance(LINES * CYCLES_PER_LINE);
        frameCycle -= LINES * CYCLES_PER_LINE;
        audioLastCycle = 0;
        frameDone = true;
    }
    startLine();
}

void C64::fetchRow() {
    displayState = true;
    uint16_t vm = (vic[0x18] & 0xF0) << 6;
    for (int i = 0; i < 40; i++) {
        int idx = (vcBase + i) & 0x3FF;
        lineChars[i] = vicRead(vm | idx);
        lineColors[i] = colorRam[idx] & 0x0F;
    }
}

// One PHI2 clock cycle of the whole machine.
void C64::clock() {
    cycles++;
    frameCycle++;
    if (++lineCycle >= CYCLES_PER_LINE) { lineCycle = 0; endLine(); }
    int v = lineCycle + 1;               // VIC cycle 1..63
    // Raster interrupt: cycle 1 of the line (cycle 2 on line 0).
    if (v == (raster == 0 ? 2 : 1) && raster == rasterCompare) irqLatch |= 1;
    // Bad lines: the VIC takes the bus for the character fetches.
    if (v >= 12 && v <= 54 && !badline && badlineCondition()) {
        badline = true;
        if (v > 14) { rc = 0; fetchRow(); }
    }
    if (v == 14) {
        vc = vcBase;
        if (badline) { rc = 0; fetchRow(); }
    }
    ba = (badline && v >= 12 && v <= 54) || spriteBa[v];
    // The visible part of the line has been drawn by cycle 56: draw it now,
    // so register changes made in the right border (for the next line, as
    // raster splits do) don't show on this one. Then the sprite logic of
    // cycles 55-58.
    if (v == 56) { renderLine(); spriteLineEnd(); }
    if (v == 16) spriteCounters();
    for (int n = 0; n < 8; n++) if (spriteFetchAt[n] == v) spriteFetch(n);

    cia1.tick(); cia2.tick();
    if (tapeDeckPlay && motorOn()) {
        if (--tapeRemain <= 0) {
            if (tapePos >= tapePulses.size()) tapeDeckPlay = false;
            else { tapeRemain += tapePulses[tapePos++]; cia1.flag(); }
        }
    }
    if (driveActive()) driveRun(1);
    if (cart.type == Cartridge::EPYX_FASTLOAD) cart.tick(cycles);
    updateIrq();
}

void C64::renderLine() {
    int row = raster - FIRST_LINE;
    if (row < 0 || row >= H) return;
    uint32_t* o = fb + row * W;
    uint32_t borderCol = PALETTE[vic[0x20] & 15];
    if (vBorder) {
        for (int x = 0; x < W; x++) o[x] = borderCol;
        return;
    }
    uint32_t bg0 = PALETTE[vic[0x21] & 15];
    for (int x = 0; x < W; x++) o[x] = bg0;
    memset(fgMask, 0, sizeof fgMask);

    int xs = vic[0x16] & 7;
    bool ecm = vic[0x11] & 0x40, bmm = vic[0x11] & 0x20, mcm = vic[0x16] & 0x10;
    int mode = (ecm ? 4 : 0) | (bmm ? 2 : 0) | (mcm ? 1 : 0);
    uint16_t cb = (vic[0x18] & 0x0E) << 10;
    for (int i = 0; i < 40; i++) {
        int x0 = 32 + xs + i * 8;
        uint8_t px[8];
        uint32_t col[8];
        bool fg[8];
        if (!displayState) {
            uint8_t b = vicRead(ecm ? 0x39FF : 0x3FFF);
            for (int k = 0; k < 8; k++) { bool on = b & (0x80 >> k); col[k] = on ? PALETTE[0] : bg0; fg[k] = on; }
        } else {
            uint8_t c = lineChars[i], cc = lineColors[i];
            int idx = (vc + i) & 0x3FF;
            switch (mode) {
            case 0: {                                           // standard text
                uint8_t b = vicRead(cb + c * 8 + rc);
                for (int k = 0; k < 8; k++) { bool on = b & (0x80 >> k); col[k] = on ? PALETTE[cc] : bg0; fg[k] = on; }
                break;
            }
            case 1: {                                           // multicolour text
                uint8_t b = vicRead(cb + c * 8 + rc);
                if (cc & 8) {
                    uint32_t cols[4] = {bg0, PALETTE[vic[0x22] & 15], PALETTE[vic[0x23] & 15], PALETTE[cc & 7]};
                    for (int k = 0; k < 8; k += 2) {
                        int p = (b >> (6 - k)) & 3;
                        col[k] = col[k + 1] = cols[p];
                        fg[k] = fg[k + 1] = p >= 2;
                    }
                } else {
                    for (int k = 0; k < 8; k++) { bool on = b & (0x80 >> k); col[k] = on ? PALETTE[cc & 7] : bg0; fg[k] = on; }
                }
                break;
            }
            case 2: {                                           // hires bitmap
                uint8_t b = vicRead((cb & 0x2000) | (idx << 3) | rc);
                uint32_t f = PALETTE[c >> 4], g = PALETTE[c & 15];
                for (int k = 0; k < 8; k++) { bool on = b & (0x80 >> k); col[k] = on ? f : g; fg[k] = on; }
                break;
            }
            case 3: {                                           // multicolour bitmap
                uint8_t b = vicRead((cb & 0x2000) | (idx << 3) | rc);
                uint32_t cols[4] = {bg0, PALETTE[c >> 4], PALETTE[c & 15], PALETTE[cc]};
                for (int k = 0; k < 8; k += 2) {
                    int p = (b >> (6 - k)) & 3;
                    col[k] = col[k + 1] = cols[p];
                    fg[k] = fg[k + 1] = p >= 2;
                }
                break;
            }
            case 4: {                                           // extended background colour
                uint8_t b = vicRead(cb + (c & 0x3F) * 8 + rc);
                uint32_t bg = PALETTE[vic[0x21 + (c >> 6)] & 15];
                for (int k = 0; k < 8; k++) { bool on = b & (0x80 >> k); col[k] = on ? PALETTE[cc] : bg; fg[k] = on; }
                break;
            }
            default: {                                          // invalid modes: black
                uint8_t b = bmm ? vicRead((cb & 0x2000) | (idx << 3) | rc) : vicRead(cb + (c & 0x3F) * 8 + rc);
                for (int k = 0; k < 8; k++) { col[k] = PALETTE[0]; fg[k] = b & (0x80 >> k); }
                break;
            }
            }
        }
        for (int k = 0; k < 8; k++) {
            int x = x0 + k;
            if (x < W) { o[x] = col[k]; fgMask[x] = fg[k]; }
        }
        (void)px;
    }

    // Sprites: sprite 0 has the highest priority.
    uint8_t sprBits[W];
    uint8_t sprOwner[W];
    uint32_t sprCol[W];
    memset(sprBits, 0, sizeof sprBits);
    for (int n = 7; n >= 0; n--) {
        if (!(sprDisplay & (1 << n))) continue;
        bool ex = vic[0x1D] & (1 << n), mc = vic[0x1C] & (1 << n);
        uint32_t bits = sprData[n];
        int sx = vic[n * 2] | ((vic[0x10] & (1 << n)) ? 0x100 : 0);
        if (sx > 0x1F7) sx -= 504;
        int fx = sx + 8;
        uint32_t cols[4] = {0, PALETTE[vic[0x25] & 15], PALETTE[vic[0x27 + n] & 15], PALETTE[vic[0x26] & 15]};
        int scale = ex ? 2 : 1;
        for (int p = 0; p < 24; p++) {
            int ci;
            if (mc) ci = (bits >> (22 - (p & ~1))) & 3;
            else ci = ((bits >> (23 - p)) & 1) ? 2 : 0;
            if (!ci) continue;
            for (int s = 0; s < scale; s++) {
                int x = fx + p * scale + s;
                if (x < 0 || x >= W) continue;
                sprBits[x] |= 1 << n;
                sprOwner[x] = n;
                sprCol[x] = cols[ci];
            }
        }
    }
    uint8_t ss = 0, sb = 0;
    for (int x = 0; x < W; x++) {
        uint8_t b = sprBits[x];
        if (!b) continue;
        if (b & (b - 1)) ss |= b;
        if (fgMask[x]) sb |= b;
        int n = sprOwner[x];
        if ((vic[0x1B] & (1 << n)) && fgMask[x]) continue;    // behind the graphics
        o[x] = sprCol[x];
    }
    if (ss) { if (!collSS) irqLatch |= 4; collSS |= ss; }
    if (sb) { if (!collSB) irqLatch |= 2; collSB |= sb; }

    // Side borders (38/40 columns).
    bool csel = vic[0x16] & 8;
    int left = csel ? 32 : 39, right = csel ? 352 : 343;
    for (int x = 0; x < left; x++) o[x] = borderCol;
    for (int x = right; x < W; x++) o[x] = borderCol;
}

// ---------------------------------------------------------------- audio

void C64::audioAdvance(int cycle) {
    double dt = cycle - audioLastCycle;
    if (dt <= 0) return;
    audioLastCycle = cycle;
    audioPos += dt;
    while (audioPos >= tPerSample) {
        audioPos -= tPerSample;
        float x = sid.sample();
        float y = x - dcPrevIn + 0.995f * dcPrevOut;
        dcPrevIn = x; dcPrevOut = y;
        int s = int(y * 20000.0f);
        if (audioCount < 2048) audioBuf[audioCount++] = (int16_t)std::max(-32768, std::min(32767, s));
    }
}

// ---------------------------------------------------------------- frame loop

int C64::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    autostartStep();
    audioCount = 0;
    frameDone = false;
    while (!frameDone) {
        if (cpu.PC == 0xFFD5 && (c128Mode ? ((mmuCr >> 4) & 3) == 0 : (portBits() & 2) != 0) && !driveActive() && trapLoad()) continue;
        if (cpu.PC == 0xFFD8 && (c128Mode ? ((mmuCr >> 4) & 3) == 0 : (portBits() & 2) != 0) && !driveActive() && trapSave()) continue;
        if (cpu.PC >= 0xED0C && cpu.PC <= 0xEDFE && !c128Mode && (portBits() & 2) && printerTrap()) continue;
        int stepCycles = cpu.step();
        if (serial.enabled) {
            swift.tick(stepCycles);
            bool n = swiftOn() && swift.irq();
            if (n && !swiftNmi) cpu.nmi();
            swiftNmi = n;
        }
    }
    frameCount++;
    // TOD counts tenths of a second from the mains: 50 Hz PAL, 60 Hz NTSC.
    if (frameCount % (ntsc ? 6 : 5) == 0) { cia1.todTick(); cia2.todTick(); }
    // NTSC has fewer lines than the picture: keep the rest black.
    if (ntsc) for (int y = std::max(0, LINES - FIRST_LINE); y < H; y++) std::fill(fb + y * W, fb + (y + 1) * W, 0xFF000000u);
    memcpy(pixels, fb, sizeof fb);
    int n = std::min(audioCount, maxSamples);
    memcpy(audio, audioBuf, n * sizeof(int16_t));
    return n;
}

// ---------------------------------------------------------------- autostart

bool C64::basicReady() const {
    // "READY." in screen codes somewhere in the default screen.
    static const uint8_t ready[6] = {18, 5, 1, 4, 25, 46};
    for (int i = 0x400; i < 0x400 + 1000 - 6; i++)
        if (memcmp(ram + i, ready, 6) == 0) return true;
    if (c128Mode)                                                       // the 80-column screen
        for (int i = 0; i < 2000 - 6; i++) {
            int k = 0;
            while (k < 6 && vdc.peekRam(uint16_t(i + k)) == ready[k]) k++;
            if (k == 6) return true;
        }
    return false;
}

void C64::autostartStep() {
    if (!c128Mode) go64Sent = false;
    if (!injectPrg.empty() && c128Mode && basicReady() && typeQueue.empty()) {
        // C128: C64 programs ($0801) go to C64 mode first; others load through the virtual drive.
        uint16_t addr = uint16_t(injectPrg[0] | (injectPrg[1] << 8));
        if (addr == 0x0801) { if (!go64Sent) typeQueue = "GO64\rY\r"; go64Sent = true; }
        else { typeQueue = "LOAD\"*\",8\rRUN\r"; injectPrg.clear(); }
    }
    if (!injectPrg.empty() && c128 && !c128Mode && frameCount >= typeAtFrame && basicReady() && typeQueue.empty()) {
        typeQueue = "LOAD\"*\",8,1\rRUN\r";           // in C64 mode now: load it as the C64 would
        injectPrg.clear();
    }
    if (!injectPrg.empty() && !c128 && basicReady()) {
        uint16_t addr = injectPrg[0] | (injectPrg[1] << 8);
        size_t len = injectPrg.size() - 2;
        for (size_t i = 0; i < len; i++) ram[(addr + i) & 0xFFFF] = injectPrg[2 + i];
        uint16_t end = addr + len;
        if (addr == 0x0801) {
            for (int p : {0x2D, 0x2F, 0x31, 0xAE}) { ram[p] = end & 0xFF; ram[p + 1] = end >> 8; }
            typeQueue = "RUN\r";
        } else {
            typeQueue = "SYS" + std::to_string(addr) + "\r";
        }
        injectPrg.clear();
    }
    // The keyboard buffer: $0277 / count $C6 on the C64, $034A / $D0 in C128 mode.
    uint16_t kbuf = c128Mode ? 0x34A : 0x277, kcount = c128Mode ? 0xD0 : 0xC6;
    if (!typeQueue.empty() && frameCount >= typeAtFrame && basicReady() && ram[kcount] == 0) {
        size_t n = std::min<size_t>(10, typeQueue.size());
        for (size_t i = 0; i < n; i++) ram[kbuf + i] = (uint8_t)typeQueue[i];
        ram[kcount] = (uint8_t)n;
        typeQueue.erase(0, n);
    }
    // Disk autostart with the real drive: RUN once the load has finished.
    if (diskRunPhase == 1 && typeQueue.empty() && ram[0xC6] == 0 && ram[0xCC] != 0) diskRunPhase = 2;
    if (diskRunPhase == 2) {
        idleFrames = (ram[0xCC] == 0) ? idleFrames + 1 : 0;
        if (idleFrames > 25) { typeQueue = "RUN\r"; diskRunPhase = 0; }
    }
    // A turbo loader switching the motor on: press PLAY again.
    bool m = motorOn();
    if (!m && lastMotor) flushRecording();
    if (tapeAutoMotor && !tapeDeckPlay && m && !lastMotor && tapePos < tapePulses.size()) tapeDeckPlay = true;
    lastMotor = m;
    if (runAfterTape) {
        bool on = tapeDeckPlay && motorOn();
        // Loaded once the motor is off and the editor is waiting for typing
        // again ($CC = 0: cursor enabled).
        motorOffFrames = (!on && ram[0xCC] == 0) ? motorOffFrames + 1 : 0;
        // First program loaded: press STOP (a C64 runs the motor whenever PLAY
        // is held) and type RUN.
        if (tapeWasOn && motorOffFrames > 10 && typeQueue.empty() && ram[0xC6] == 0) {
            tapeDeckPlay = false;
            tapeAutoMotor = true;
            typeQueue = "RUN\r";
            typeAtFrame = frameCount + 10;
            runAfterTape = false;
        }
        if (on && tapePos > 4000) tapeWasOn = true;     // ignore the motor blip at power-on
    }
}

// ---------------------------------------------------------------- virtual drive

int C64::d64Offset(int track, int sector) const {
    int off = 0;
    for (int t = 1; t < track; t++) off += t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17;
    return (off + sector) * 256;
}

bool C64::d64Read(const uint8_t* e, std::vector<uint8_t>& out) const {
    int t = e[3], s = e[4];
    out.clear();
    for (int guard = 0; t != 0 && guard < 800; guard++) {
        int off = d64Offset(t, s);
        if (off < 0 || off + 256 > (int)d64.size()) return !out.empty();
        const uint8_t* p = &d64[off];
        if (p[0] == 0) {
            int last = p[1];
            for (int i = 2; i <= last && i < 256; i++) out.push_back(p[i]);
            return true;
        }
        out.insert(out.end(), p + 2, p + 256);
        t = p[0]; s = p[1];
    }
    return !out.empty();
}

std::vector<C64::VFile> C64::d64Files() const {
    std::vector<VFile> files;
    if (d64.size() < 174848) return files;
    int t = 18, s = 1;
    for (int guard = 0; t != 0 && guard < 20; guard++) {
        int off = d64Offset(t, s);
        if (off + 256 > (int)d64.size()) break;
        const uint8_t* sec = &d64[off];
        for (int e = 0; e < 8; e++) {
            const uint8_t* ent = sec + e * 32;
            uint8_t type = ent[2];
            if ((type & 7) == 0 || !(type & 0x80)) continue;
            std::string name;
            for (int i = 5; i < 21 && ent[i] != 0xA0; i++) name += (char)ent[i];
            VFile f{name, type, {}};
            if ((type & 7) == 2) d64Read(ent, f.data);
            files.push_back(std::move(f));
        }
        t = sec[0]; s = sec[1];
    }
    return files;
}

std::vector<uint8_t> C64::d64Directory() const {
    std::vector<uint8_t> o = {0x01, 0x04};
    auto line = [&](int number, const std::string& text) {
        o.push_back(0x01); o.push_back(0x01);
        o.push_back(number & 0xFF); o.push_back(number >> 8);
        for (char c : text) o.push_back((uint8_t)c);
        o.push_back(0);
    };
    int off = d64Offset(18, 0);
    std::string head = "\x12\"";
    for (int i = 0; i < 16; i++) { uint8_t c = d64[off + 0x90 + i]; head += (char)(c == 0xA0 ? ' ' : c); }
    head += "\" ";
    head += (char)d64[off + 0xA2]; head += (char)d64[off + 0xA3];
    head += " 2A";
    line(0, head);
    int t = 18, s = 1;
    for (int guard = 0; t != 0 && guard < 20; guard++) {
        int so = d64Offset(t, s);
        const uint8_t* sec = &d64[so];
        for (int e = 0; e < 8; e++) {
            const uint8_t* ent = sec + e * 32;
            uint8_t type = ent[2];
            if ((type & 7) == 0) continue;
            int blocks = ent[30] | (ent[31] << 8);
            std::string txt = blocks < 10 ? "   " : blocks < 100 ? "  " : " ";
            std::string name;
            for (int i = 5; i < 21 && ent[i] != 0xA0; i++) name += (char)ent[i];
            txt += "\"" + name + "\"";
            txt += std::string(std::max(0, 17 - (int)name.size()), ' ');
            static const char* types[] = {"DEL", "SEQ", "PRG", "USR", "REL", "???", "???", "???"};
            txt += types[type & 7];
            line(blocks, txt);
        }
        t = sec[0]; s = sec[1];
    }
    int free = 0;
    for (int tr = 1; tr <= 35; tr++) if (tr != 18) free += d64[off + 4 * tr];
    line(free, "BLOCKS FREE.");
    o.push_back(0); o.push_back(0);
    return o;
}

static bool matchName(const std::string& name, const std::vector<uint8_t>& pat) {
    size_t i = 0;
    for (; i < pat.size(); i++) {
        if (pat[i] == '*') return true;
        if (i >= name.size()) return false;
        if (pat[i] != '?' && pat[i] != (uint8_t)name[i]) return false;
    }
    return i == name.size();
}

bool C64::findFile(int device, const std::vector<uint8_t>& patIn, std::vector<uint8_t>& out) {
    std::vector<uint8_t> pat = patIn;
    auto colon = std::find(pat.begin(), pat.end(), ':');
    if (colon != pat.end()) pat.erase(pat.begin(), colon + 1);
    if (device >= 8 && !d64.empty() && pat.size() == 1 && pat[0] == '$') { out = d64Directory(); return true; }
    std::vector<VFile> files = (device >= 8 && !d64.empty()) ? d64Files() : vfiles;
    for (auto& f : files) {
        if ((f.type & 7) != 2 || f.data.size() < 2) continue;
        if (pat.empty() || matchName(f.name, pat)) { out = f.data; return true; }
    }
    return false;
}

// The printer as device 4 on the serial bus (an MPS-801-style printer): the
// KERNAL's LISTEN, SECOND, CIOUT and UNLSN for it are caught, and what's sent
// turned from PETSCII into ASCII (secondary address 7: the lower case set).
bool C64::printerTrap() {
    const uint8_t* k = kernal - 0xE000;
    auto rts = [&]() {
        uint16_t lo = ram[0x100 | uint8_t(cpu.S + 1)], hi = ram[0x100 | uint8_t(cpu.S + 2)];
        cpu.S += 2;
        cpu.PC = uint16_t(((hi << 8) | lo) + 1);
        cpu.P &= ~M6502::FC;
        ram[0x90] = 0;                                   // (the status: all well)
    };
    switch (cpu.PC) {
        case 0xED0C:                                     // LISTEN, A = the device
            if (k[0xED0C] != 0x09 || k[0xED0D] != 0x20) return false;   // (only the Commodore KERNAL)
            if ((cpu.A & 0x1F) != 4) { prnListening = false; return false; }
            prnListening = true; prnSecondary = 0;
            rts();
            return true;
        case 0xEDB9:                                     // SECOND: the secondary address
            if (!prnListening || k[0xEDB9] != 0x85) return false;
            prnSecondary = cpu.A & 0x0F;
            rts();
            return true;
        case 0xEDDD: {                                   // CIOUT: a byte
            if (!prnListening || k[0xEDDD] != 0x24) return false;
            uint8_t c = cpu.A;
            bool lower = prnSecondary == 7;
            if (c == 0x0D) { printer.put(0x0D); printer.put(0x0A); }
            else if (c == 0x0A || c == 0x0C) printer.put(c);
            else if (c >= 0x41 && c <= 0x5A) printer.put(lower ? uint8_t(c + 0x20) : c);
            else if (c >= 0xC1 && c <= 0xDA) printer.put(uint8_t(c - 0x80));
            else if (c >= 0x20 && c < 0x41) printer.put(c);
            else if (c >= 0x5B && c <= 0x5F) printer.put(c == 0x5C ? '#' : c == 0x5E ? '^' : c == 0x5F ? '<' : c);
            rts();
            return true;
        }
        case 0xEDFE:                                     // UNLSN
            if (!prnListening || k[0xEDFE] != 0xA9) return false;
            prnListening = false;
            rts();
            return true;
    }
    return false;
}

// KERNAL LOAD ($FFD5) for the virtual disk drive and .T64/.PRG "tapes".
bool C64::trapLoad() {
    uint8_t dev = ram[0xBA], sa = ram[0xB9], len = ram[0xB7];
    uint16_t fn = ram[0xBB] | (ram[0xBC] << 8);
    bool disk = dev >= 8 && dev <= 11 && (!d64.empty() || !vfiles.empty());
    bool tape = dev == 1 && !vfiles.empty() && tapePulses.empty();
    if (!disk && !tape) return false;
    std::vector<uint8_t> pat;
    for (int i = 0; i < len; i++) pat.push_back(c128Mode ? ramBank(ram[0xC7], uint16_t(fn + i)) : memRead(fn + i));
    std::vector<uint8_t> file;
    bool found = findFile(dev, pat, file);
    lastLoadForTest.assign(pat.begin(), pat.end());
    auto rts = [&]() {
        uint16_t lo = ram[0x100 | uint8_t(cpu.S + 1)], hi = ram[0x100 | uint8_t(cpu.S + 2)];
        cpu.S += 2;
        cpu.PC = ((hi << 8) | lo) + 1;
    };
    if (!found) {
        cpu.P |= M6502::FC;
        cpu.A = 4;                       // FILE NOT FOUND
        ram[0x90] = 0x42;
        rts();
        return true;
    }
    uint16_t start = (sa == 0) ? (cpu.X | (cpu.Y << 8)) : (file[0] | (file[1] << 8));
    size_t n = file.size() - 2;
    if (cpu.A == 0) for (size_t i = 0; i < n; i++) {
        uint16_t a = uint16_t(start + i);
        if (c128Mode) ramBank(ram[0xC6], a) = file[2 + i]; else ram[a] = file[2 + i];
    }
    uint16_t end = start + n;
    cpu.X = end & 0xFF; cpu.Y = end >> 8;
    ram[0xAE] = cpu.X; ram[0xAF] = cpu.Y;
    ram[0x90] = 0;
    cpu.P &= ~M6502::FC;
    rts();
    if (runAfterLoad) { typeQueue += "RUN\r"; runAfterLoad = false; }
    return true;
}

// KERNAL SAVE ($FFD8) to the virtual disk drive: the file goes into the .D64.
bool C64::trapSave() {
    uint8_t dev = ram[0xBA], len = ram[0xB7];
    if (dev < 8 || dev > 11 || d64.empty()) return false;
    uint16_t fn = ram[0xBB] | (ram[0xBC] << 8);
    std::string name;
    for (int i = 0; i < len; i++) name += char(c128Mode ? ramBank(ram[0xC7], uint16_t(fn + i)) : memRead(uint16_t(fn + i)));
    uint8_t zp = cpu.A;
    uint16_t start = ram[zp] | (ram[uint8_t(zp + 1)] << 8), end = cpu.X | (cpu.Y << 8);
    std::vector<uint8_t> data = {uint8_t(start), uint8_t(start >> 8)};
    for (uint32_t a = start; a < end; a++) data.push_back(c128Mode ? ramBank(ram[0xC6], uint16_t(a)) : memRead(uint16_t(a)));
    if (drive && drive->modified) { gcrTracksToD64(drive->gcrTracks(), d64); drive->modified = false; }
    int e = cbmdisk::saveFile(d64, name, data);
    uint16_t lo = ram[0x100 | uint8_t(cpu.S + 1)], hi = ram[0x100 | uint8_t(cpu.S + 2)];
    cpu.S += 2;
    cpu.PC = uint16_t(((hi << 8) | lo) + 1);
    if (e) { cpu.P |= M6502::FC; cpu.A = 5; ram[0x90] = 0x80; return true; }   // DEVICE NOT PRESENT-style failure
    d64Dirty = true;
    if (drive) { bool m = drive->modified; drive->insert(d64ToGcr(d64)); drive->modified = m; }
    ram[0x90] = 0;
    cpu.P &= ~M6502::FC;
    return true;
}

// The disk as it is now: the virtual drive's saves, and whatever the real
// 1541 has written (decoded from its tracks).
std::vector<uint8_t> C64::diskImage() {
    if (!d64Writable) return {};
    if (drive && drive->modified) gcrTracksToD64(drive->gcrTracks(), d64);
    return d64;
}

// ---------------------------------------------------------------- loading files

bool C64::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "crt") {
        Cartridge c;
        if (!c.load(data, len, err)) return false;
        cart = std::move(c);
        vfiles.clear(); tapePulses.clear(); tapeDeckPlay = false;
        reset();
        return true;
    }
    // Starting anything else takes the cartridge out.
    if (autoStart && cart.present()) cart.remove();
    if (ext == "prg") {
        if (len < 3) { err = "Empty .PRG file"; return false; }
        vfiles = {VFile{"PROGRAM", 0x82, std::vector<uint8_t>(data, data + len)}};
        if (autoStart) { reset(); injectPrg = vfiles[0].data; }
        return true;
    }
    if (ext == "t64") {
        if (len < 64 || memcmp(data, "C64", 3) != 0) { err = "Not a .T64 tape image"; return false; }
        int entries = data[0x22] | (data[0x23] << 8);
        std::vector<VFile> files;
        for (int i = 0; i < entries && 0x40 + (i + 1) * 32 <= (int)len; i++) {
            const uint8_t* e = data + 0x40 + i * 32;
            if (e[0] == 0) continue;
            uint16_t start = e[2] | (e[3] << 8), end = e[4] | (e[5] << 8);
            uint32_t off = e[8] | (e[9] << 8) | (e[10] << 16) | (uint32_t(e[11]) << 24);
            if (off >= len) continue;
            size_t size = end > start ? end - start : len - off;
            if (off + size > len) size = len - off;
            std::string name;
            for (int k = 16; k < 32; k++) name += (char)e[k];
            while (!name.empty() && (name.back() == ' ' || (uint8_t)name.back() == 0xA0)) name.pop_back();
            VFile f{name, 0x82, {uint8_t(start & 0xFF), uint8_t(start >> 8)}};
            f.data.insert(f.data.end(), data + off, data + off + size);
            files.push_back(std::move(f));
        }
        if (files.empty()) { err = "The .T64 file has no programs"; return false; }
        vfiles = files;
        if (autoStart) { reset(); injectPrg = vfiles[0].data; }
        return true;
    }
    if (ext == "d64" || ext == "nib" || ext == "g64") {
        if (ext == "d64") {
            if (len < 174848) { err = "Not a .D64 disk image"; return false; }
            d64.assign(data, data + len);
            d64Writable = true; d64Dirty = false;
            if (drive) { drive->insert(d64ToGcr(d64)); drive->modified = false; }
        } else {
            // Raw GCR images go to the real drive as they are, and are also
            // decoded into sectors for the virtual drive.
            GcrTracks raw;
            if (drive && !loadGcrTracks(data, len, raw, err)) return false;
            std::vector<uint8_t> img;
            std::string decodeErr;
            bool decoded = gcrToD64(data, len, img, decodeErr);
            if (!decoded && !(drive && trueDrive)) {
                err = decodeErr + (drive ? "" : "\n\nInstall the 1541 drive ROM to load protected disks.");
                return false;
            }
            d64 = decoded ? std::move(img) : std::vector<uint8_t>();
            d64Writable = false; d64Dirty = false;
            if (drive) { drive->insert(std::move(raw)); drive->modified = false; }
        }
        vfiles.clear();
        if (autoStart) {
            reset();
            // On a C128, a disk of C64 programs ($0801) is run from C64 mode.
            std::vector<VFile> fs = c128 ? d64Files() : std::vector<VFile>();
            if (c128 && !fs.empty() && fs[0].data.size() >= 2 && (fs[0].data[0] | (fs[0].data[1] << 8)) == 0x0801) {
                injectPrg = fs[0].data;
            } else {
                typeQueue = "LOAD\"*\",8,1\r";
                if (driveActive()) diskRunPhase = 1; else runAfterLoad = true;
            }
        }
        return true;
    }
    if (ext == "tap") {
        if (len < 20 || memcmp(data, "C64-TAPE-RAW", 12) != 0) { err = "Not a C64 .TAP file"; return false; }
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
        vfiles.clear();
        tapRaw.assign(data, data + len); tapDirty = false; rec.take();
        if (autoStart) {
            reset();
            tapeDeckPlay = true;
            typeQueue = "LOAD\"\",1\r";
            runAfterTape = true;
        }
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

// What the KERNAL (or a turbo saver) wrote while the motor ran goes on the
// end of the tape; the tape is left at its end.
void C64::flushRecording() {
    if (!rec.hasData()) { rec.take(); return; }
    bool first = rec.firstLevel;
    std::vector<uint32_t> p = rec.take();
    if (tapRaw.size() < 20) tapRaw = tapefile::cbmTapHeader("C64-TAPE-RAW", 0);
    tapRaw[12] = 1;                                       // version 1 (long pulses as 0 + 3 bytes)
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

// ---------------------------------------------------------------- save states

std::vector<uint8_t> C64::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(6);
    w.u8(MACHINE_C64);
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending); w.u8(cpu.jammed);
    w.u8(portDdr); w.u8(portData);
    w.bytes(ram, sizeof ram);
    w.bytes(colorRam, sizeof colorRam);
    cia1.save(w); cia2.save(w); sid.save(w);
    w.bytes(vic, sizeof vic);
    w.u16(raster); w.u8(lineCycle); w.u8(irqLatch); w.u8(irqMask); w.u16(rasterCompare);
    w.u8(collSS); w.u8(collSB); w.u8(denSeen); w.u8(displayState); w.u8(badline); w.u8(stallDone);
    w.u16(vcBase); w.u16(vc); w.u8(rc);
    w.bytes(lineChars, 40); w.bytes(lineColors, 40); w.u8(vBorder);
    cart.save(w);
    w.u8(sprDma); w.u8(sprDisplay); w.u8(sprExpFF); w.bytes(sprMcBase, 8);
    for (int n = 0; n < 8; n++) w.u32(sprData[n]);
    w.u32((uint32_t)frameCycle);
    w.u32((uint32_t)tapePos); w.u32((uint32_t)tapeRemain); w.u8(tapeDeckPlay);
    w.u8(joyPort); w.u8(cia2NmiLast);
    w.u8(drive ? 1 : 0);
    if (drive) {
        w.u8(iec.atn); w.u8(iec.clk); w.u8(iec.data);
        drive->save(w);
    }
    if (c128) {
        w.u8(c128Mode); w.u8(key4080); w.u8(capsLock);
        w.u8(mmuCr); w.bytes(mmuPcr, 4); w.u8(mmuMcr); w.u8(mmuRcr); w.u8(mmuP0h); w.u8(mmuP1h);
        w.u8(vic2f); w.u8(vic30);
        w.bytes(ram1, sizeof ram1);
        vdc.save(w);
    }
    return w.v;
}

bool C64::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 6) return false;
    if (r.u8() != MACHINE_C64) return false;
    if (len < 66000) return false;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8(); cpu.jammed = r.u8();
    portDdr = r.u8(); portData = r.u8();
    r.bytes(ram, sizeof ram);
    r.bytes(colorRam, sizeof colorRam);
    cia1.load(r); cia2.load(r); sid.load(r);
    r.bytes(vic, sizeof vic);
    raster = r.u16(); lineCycle = r.u8(); irqLatch = r.u8(); irqMask = r.u8(); rasterCompare = r.u16();
    collSS = r.u8(); collSB = r.u8(); denSeen = r.u8(); displayState = r.u8(); badline = r.u8(); stallDone = r.u8();
    vcBase = r.u16(); vc = r.u16(); rc = r.u8();
    r.bytes(lineChars, 40); r.bytes(lineColors, 40); vBorder = r.u8();
    cart.load(r);
    sprDma = r.u8(); sprDisplay = r.u8(); sprExpFF = r.u8(); r.bytes(sprMcBase, 8);
    for (int n = 0; n < 8; n++) sprData[n] = r.u32();
    frameCycle = (int32_t)r.u32();
    uint32_t tp = r.u32(); int32_t trm = (int32_t)r.u32(); bool deck = r.u8();
    if (!tapePulses.empty()) { tapePos = std::min<size_t>(tp, tapePulses.size()); tapeRemain = trm; tapeDeckPlay = deck; }
    joyPort = r.u8(); cia2NmiLast = r.u8();
    bool hadDrive = r.i < len && r.u8() == 1;
    if (hadDrive && drive) {
        iec.atn = r.u8(); iec.clk = r.u8(); iec.data = r.u8();
        drive->load(r);
    }
    if (c128 && !hadDrive) {
        c128Mode = r.u8(); key4080 = r.u8(); capsLock = r.u8();
        mmuCr = r.u8(); r.bytes(mmuPcr, 4); mmuMcr = r.u8(); mmuRcr = r.u8(); mmuP0h = r.u8(); mmuP1h = r.u8();
        vic2f = r.u8(); vic30 = r.u8();
        r.bytes(ram1, sizeof ram1);
        vdc.load(r);
    }
    driveDebt = 0; preSynced = 0; diskRunPhase = 0;
    typeQueue.clear(); injectPrg.clear();
    runAfterLoad = runAfterTape = false;
    memset(keyMatrix, 0, sizeof keyMatrix);
    audioLastCycle = frameCycle; audioPos = 0;
    return r.ok;
}
