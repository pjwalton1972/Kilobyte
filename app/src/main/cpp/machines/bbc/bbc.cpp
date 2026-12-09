// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "bbc.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include "../../core/uef.h"

// Physical colours: bit 0 red, bit 1 green, bit 2 blue.
static const uint32_t COLOURS[8] = {
    0xFF000000, 0xFFFF0000, 0xFF00FF00, 0xFFFFFF00, 0xFF0000FF, 0xFFFF00FF, 0xFF00FFFF, 0xFFFFFFFF,
};

// Where the picture sits relative to the start of horizontal / vertical sync.
static constexpr int XSTART = 176, YSTART = 24, TTX_SHIFT = 0;
static const uint16_t SCREEN_LEN[4] = {0x4000, 0x5000, 0x2000, 0x2800};
static constexpr int SLOT_ADFS = 13, SLOT_DFS = 14, SLOT_BASIC = 15;

Bbc::Bbc(const uint8_t* roms, size_t len) : cpu(this) {
    memset(os, 0xFF, sizeof os);
    memset(ttxFont, 0, sizeof ttxFont);
    if (len >= 0x4000) memcpy(os, roms, 0x4000);
    if (len >= 0x8000) romSlot[SLOT_BASIC].assign(roms + 0x4000, roms + 0x8000);
    if (len >= 0xC000) romSlot[SLOT_DFS].assign(roms + 0x8000, roms + 0xC000);
    if (len >= 0xC000 + sizeof ttxFont) memcpy(ttxFont, roms + 0xC000, sizeof ttxFont);
    size_t m = 0xC000 + sizeof ttxFont;
    memset(cmosDefault, 0, sizeof cmosDefault);
    if (len >= m + 0x20000 + 64) {
        hasMaster = true;
        memcpy(mos320, roms + m, 0x4000);
        for (int b = 9; b < 16; b++) masterRom[b].assign(roms + m + (b - 8) * 0x4000, roms + m + (b - 7) * 0x4000);
        memcpy(cmosDefault, roms + m + 0x20000, 64);
    }
    m += 0x20000 + 64;
    if (len >= m + 0x4000) romSlot[SLOT_ADFS].assign(roms + m, roms + m + 0x4000);   // ADFS 1.30
    m += 0x4000;
    for (int i = 0; i < 4; i++, m += 0x4000)                  // network ROMs
        if (len >= m + 0x4000) netRom[i].assign(roms + m, roms + m + 0x4000);
    scsi.disc = &hd;
    memset(fb, 0, sizeof fb);
    powerOn();
}

// Joining or leaving the network.
void Bbc::econetPower() {
    adlc.station = econetStation;
    if (econetStation) Econet::net().attach(&adlc); else Econet::net().detach(&adlc);
}

void Bbc::powerOn() {
    memset(ram, 0, sizeof ram);
    memset(lynne, 0, sizeof lynne); memset(andy, 0, sizeof andy); memset(hazel, 0, sizeof hazel);
    memset(swram, 0, sizeof swram);
    memcpy(cmos, cmosDefault, sizeof cmos);
    if (econetStation) {
        // The Master keeps its station number and file server in CMOS RAM.
        cmos[14] = econetStation; cmos[15] = 254; cmos[16] = 0;
    }
    reset();
}

void Bbc::reset() {
    sysVia.reset(); userVia.reset();
    sysVia.inB = 0xFF; userVia.inA = userVia.inB = 0xFF;
    ic32 = 0xFF;
    romSel = 0;
    acccon = 0;
    cmosCe = cmosAs = cmosDs = false;
    memset(crtc, 0, sizeof crtc);
    crtcAddr = 0; ulaCtrl = 0;
    memset(ulaPal, 0, sizeof ulaPal);
    hc = vc = sc = vadj = vsyncLines = 0;
    ma = maBack = 0;
    hdisp = vdisp = false;
    beamLine = lineX = 0;
    for (int i = 0; i < 4; i++) { snVol[i] = 15; snPeriod[i] = 0; snCount[i] = 0; snOut[i] = false; }
    snLfsr = 0x4000; snNoise = 0; snLatch = 0;
    aciaCtrl = 0; aciaStatus = 0x02; serialUla = 0; motor = false;
    adcStatus = 0x40; adcTime = 0;
    fdcCtrl = 0; fdcStatus = 0; fdcTrack = 0; fdcSector = 1; fdcPhase = 0; fdcIntrq = fdcDrq = false;
    fdcType1 = true; motorOn = false; nmiLast = false;
    typeState = 0; typeTimer = 0;
    scsi.reset();
    adlc.reset();
    econetNmiOn = false;
    cpu.cmos = master;
    cpu.rockwell = false;
    cpu.reset();
    cpu.exact = true;
}

void Bbc::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) fastTape = value != 0;
    if (id == OPT_ECONET) {
        uint8_t s = uint8_t(value < 0 || value > 254 ? 0 : value);
        if (s != econetStation) { econetStation = s; econetPower(); powerOn(); }
    }
    if (id == OPT_ECONET_ROM && value != econetRomKind) { econetRomKind = value; if (econetStation) powerOn(); }
    if (id == OPT_MODEL) {
        bool m = value == MODEL_MASTER && hasMaster;
        if (m != master) { master = m; powerOn(); }
    }
}

int Bbc::getOption(int id) const {
    switch (id) {
        case OPT_FAST_LOAD: return fastTape ? 1 : 0;
        case OPT_MODEL: return master ? MODEL_MASTER : MODEL_B;
        case OPT_DISK_LOADED: return disc.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return discModified ? 1 : 0;
        case OPT_DRIVE_BUSY: return motorOn ? 1 : 0;
        case OPT_TAPE_MODIFIED: return tapeDirty ? 1 : 0;
        case OPT_HD_MODIFIED: return hd.dirty ? 1 : 0;
        case OPT_ECONET: return econetStation;
        case OPT_ECONET_ROM: return econetRomKind;
        case OPT_LEDS: return (motor ? 1 : 0) | ((ic32 & 0x40) ? 0 : 2) | ((ic32 & 0x80) ? 0 : 4);
        default: return 0;
    }
}

void Bbc::setKey(int key, bool down) {
    if (key == KEY_BREAK) {
        // BREAK resets the processor only; the MOS sees a "soft" reset.
        if (!down) { cpu.reset(); cpu.exact = true; }
        return;
    }
    if (key < 0 || key >= 0x80 || (key & 15) > (master ? 12 : 9)) return;
    keys[key] = down;
    updateSlowBus();
}

bool Bbc::keyDown(int row, int col) const {
    if (row == 0 && col == 0 && bootShift) return true;
    if (row == 0 && col >= 2) return false;          // start-up option links: all off (MODE 7)
    return keys[row * 16 + col];
}

// ---------------------------------------------------------------- memory

uint8_t Bbc::memRead(uint16_t a) {
    if (master) return masterRead(a);
    if (a < 0x8000) return ram[a];
    if (a < 0xC000) {
        const auto& r = romSlot[romSel & 15];
        if ((romSel & 15) == SLOT_DFS && !dfsFitted) return 0xFF;
        if ((romSel & 15) == SLOT_ADFS && !hd.present()) return 0xFF;
        if ((romSel & 15) == 12) { if (auto* n = econetRom()) return (*n)[a & 0x3FFF]; }
        return r.empty() ? 0xFF : r[a & 0x3FFF];
    }
    if (a < 0xFC00 || a >= 0xFF00) return os[a & 0x3FFF];
    if (a < 0xFE00) return fredRead(a);
    return sheilaRead(a);
}

void Bbc::memWrite(uint16_t a, uint8_t v) {
    if (master) { masterWrite(a, v); return; }
    if (a < 0x8000) { ram[a] = v; return; }
    if (a >= 0xFE00 && a < 0xFF00) sheilaWrite(a, v);
    else if (a >= 0xFC00 && a < 0xFE00) fredWrite(a, v);
}

// Master 128: shadow RAM, ANDY, HAZEL, sideways RAM and the MOS 3.20 ROMs.
uint8_t Bbc::masterRead(uint16_t a) {
    if (a < 0x3000) return ram[a];
    if (a < 0x8000) return shadowCpu() ? lynne[a - 0x3000] : ram[a];
    if (a < 0xC000) {
        if (a < 0x9000 && (romSel & 0x80)) return andy[a & 0xFFF];
        int b = romSel & 15;
        if (b >= 4 && b <= 7) return swram[b - 4][a & 0x3FFF];
        if (b == 8) { if (auto* n = econetRom()) return (*n)[a & 0x3FFF]; }
        return masterRom[b].empty() ? 0xFF : masterRom[b][a & 0x3FFF];
    }
    if (a < 0xE000 && (acccon & 8)) return hazel[a & 0x1FFF];
    if (a < 0xFC00 || a >= 0xFF00) return mos320[a & 0x3FFF];
    if (a < 0xFE00) return fredRead(a);
    return sheilaRead(a);
}

void Bbc::masterWrite(uint16_t a, uint8_t v) {
    if (a < 0x3000) { ram[a] = v; return; }
    if (a < 0x8000) { if (shadowCpu()) lynne[a - 0x3000] = v; else ram[a] = v; return; }
    if (a < 0xC000) {
        if (a < 0x9000 && (romSel & 0x80)) { andy[a & 0xFFF] = v; return; }
        int b = romSel & 15;
        if (b >= 4 && b <= 7) swram[b - 4][a & 0x3FFF] = v;
        return;
    }
    if (a < 0xE000) { if (acccon & 8) hazel[a & 0x1FFF] = v; return; }
    if (a >= 0xFE00 && a < 0xFF00) sheilaWrite(a, v);
    else if (a >= 0xFC00 && a < 0xFE00) fredWrite(a, v);
}

// FRED (&FC00-&FCFF) and JIM (&FD00-&FDFF): the 1 MHz bus.
uint8_t Bbc::fredRead(uint16_t a) {
    if (a >= 0xFC40 && a < 0xFC44) return scsi.read(a & 3);
    return 0xFF;
}

void Bbc::fredWrite(uint16_t a, uint8_t v) {
    if (a >= 0xFC40 && a < 0xFC44) scsi.write(a & 3, v);
}

int Bbc::attachHardDiskFile(const std::string& path) {
    hd.flush();
    if (!hd.open(path, true)) return 1;
    scsi.reset();
    powerOn();
    return 0;
}

void Bbc::removeHardDisk() {
    hd.flush();
    hd.close();
    scsi.reset();
    powerOn();
}

// The MC146818 clock and CMOS RAM, driven through the system VIA: PB6 chip
// enable, PB7 address strobe, IC32 bit 1 read/write and bit 2 data strobe.
uint8_t Bbc::cmosRead(int reg) const {
    if (reg >= 10) {
        if (reg == 10) return cmos[10] & 0x7F;            // never updating
        if (reg == 12) return 0;
        if (reg == 13) return 0x80;                       // battery good
        return cmos[reg];
    }
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    int v;
    switch (reg) {
        case 0: v = lt.tm_sec; break;
        case 2: v = lt.tm_min; break;
        case 4: v = lt.tm_hour; break;
        case 6: v = lt.tm_wday + 1; break;
        case 7: v = lt.tm_mday; break;
        case 8: v = lt.tm_mon + 1; break;
        case 9: v = lt.tm_year % 100; break;
        default: return cmos[reg];
    }
    if (cmos[11] & 4) return uint8_t(v);                 // binary
    return uint8_t(((v / 10) << 4) | (v % 10));          // BCD
}

void Bbc::cmosUpdate() {
    uint8_t pb = (sysVia.orb & sysVia.ddrb) | (~sysVia.ddrb & 0xFF);
    uint8_t sdb = (sysVia.ora & sysVia.ddra) | (~sysVia.ddra & 0xFF);
    bool ce = pb & 0x40, as = pb & 0x80, ds = ic32 & 4, rd = ic32 & 2;
    if (ce && cmosAs && !as) cmosAddr = sdb & 0x3F;                     // address latched as AS falls
    if (ce && cmosDs && !ds && !rd && cmosAddr >= 10) {                  // written as DS falls
        if (cmosAddr != 12 && cmosAddr != 13) cmos[cmosAddr] = sdb;
    }
    cmosCe = ce; cmosAs = as; cmosDs = ds;
}

bool Bbc::slowDevice(uint16_t a) {
    if (a < 0xFC00 || a >= 0xFF00) return false;
    if (a < 0xFE00) return true;
    int g = (a >> 5) & 7;
    return g != 1 && g != 7;                         // video ULA, ROMSEL and Tube run at 2 MHz
}

// An access to a 1 MHz device waits for the next 1 MHz clock edge.
void Bbc::slowAccess() {
    if (cycles & 1) clock();
    clock();
}

uint8_t Bbc::read(uint16_t a) {
    clock();
    if (slowDevice(a)) slowAccess();
    return memRead(a);
}

void Bbc::write(uint16_t a, uint8_t v) {
    clock();
    if (slowDevice(a)) slowAccess();
    memWrite(a, v);
}

uint8_t Bbc::sheilaRead(uint16_t a) {
    if (econetStation) {
        if (a >= 0xFEA0 && a < 0xFEC0) return adlc.read(a & 3);
        uint16_t off = master ? 0xFE38 : 0xFE18, on = master ? 0xFE3C : 0xFE20;
        if ((a & ~3) == off) { econetNmiOn = false; return econetStation; }
        if ((a & ~3) == on) {
            if (!econetNmiOn) { econetNmiOn = true; if (adlc.irq()) cpu.nmi(); }
            if (master) return 0xFE;
        }
    }
    if (master) {
        // The Master moves the ADC, the disc interface, and adds ACCCON.
        if (a >= 0xFE18 && a < 0xFE20) {
            switch (a & 3) {
                case 0: return adcStatus;
                case 1: return adcHigh;
                case 2: return adcLow;
                default: return 0x40;
            }
        }
        if (a >= 0xFE24 && a < 0xFE28) return 0xFF;
        if (a >= 0xFE28 && a < 0xFE30) return fdcRead(a & 3);
        if (a >= 0xFE30 && a < 0xFE34) return romSel;
        if (a >= 0xFE34 && a < 0xFE38) return acccon;
        if (a >= 0xFE80 && a < 0xFEE0) return 0xFE;
    }
    switch (a & 0xE0) {
        case 0x00:
            if (a < 0xFE08) {
                if (!(a & 1)) return 0;
                if (crtcAddr >= 14 && crtcAddr <= 17) return crtc[crtcAddr];
                return 0;
            }
            if (a < 0xFE10) {
                if (a & 1) { aciaStatus &= ~0x81; return aciaRx; }
                uint8_t s = aciaStatus & ~0x80;
                if (aciaIrq()) s |= 0x80;
                return s;
            }
            if (a < 0xFE18) { sheilaWrite(0xFE10, 0xFE); return 0; }
            return 0xFE;
        case 0x40: updateSlowBus(); return sysVia.read(a & 15);
        case 0x60: return userVia.read(a & 15);
        case 0x80: return (a & 4) ? fdcRead(a & 3) : 0xFE;
        case 0xC0:
            switch (a & 3) {
                case 0: return adcStatus;
                case 1: return adcHigh;
                case 2: return adcLow;
                default: return 0x40;
            }
        default: return 0xFE;
    }
}

void Bbc::sheilaWrite(uint16_t a, uint8_t v) {
    if (econetStation) {
        if (a >= 0xFEA0 && a < 0xFEC0) { adlc.write(a & 3, v); return; }
        if ((a & ~3) == (master ? 0xFE38 : 0xFE18)) econetNmiOn = false;
    }
    if (master) {
        if (a >= 0xFE18 && a < 0xFE20) {
            if (!(a & 3)) {
                adcStatus = (v & 0x0F) | 0x80;
                adcTime = (v & 8) ? 20000 : 8000;
                sysVia.setCB1(true);
            }
            return;
        }
        if (a >= 0xFE24 && a < 0xFE28) {
            // Master disc control: b0/b1 drive, b2 not reset, b4 side, b5 single density.
            // Kept in the Model B interface's layout, which the 1770 code uses.
            fdcCtrl = uint8_t((v & 3) | ((v & 0x10) ? 0x04 : 0) | ((v & 0x20) ? 0x08 : 0) | ((v & 0x04) ? 0x20 : 0));
            if (!(v & 0x04)) { fdcStatus = 0; fdcPhase = 0; fdcIntrq = fdcDrq = false; fdcType1 = true; fdcSector = 1; }
            return;
        }
        if (a >= 0xFE28 && a < 0xFE30) { fdcWrite(a & 3, v); return; }
        if (a >= 0xFE30 && a < 0xFE34) { romSel = v & 0x8F; return; }
        if (a >= 0xFE34 && a < 0xFE38) { acccon = v; return; }
        if (a >= 0xFE80 && a < 0xFEE0) return;
    }
    switch (a & 0xE0) {
        case 0x00:
            if (a < 0xFE08) {
                if (!(a & 1)) { crtcAddr = v & 31; return; }
                static const uint8_t MASK[18] = {0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x1F, 0x7F, 0x7F, 0xF3, 0x1F, 0x7F, 0x1F, 0x3F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF};
                if (crtcAddr < 16) {
                    crtc[crtcAddr] = v & MASK[crtcAddr];
                    if (crtcAddr == 6 && vc == crtc[6]) vdisp = false;
                }
                return;
            }
            if (a < 0xFE10) {
                if (a & 1) {                             // transmit
                    if (rs423() && serial.enabled && (aciaStatus & 0x02)) {
                        serial.send(v);
                        aciaStatus &= ~0x02;
                        rsTxTime = rsByteTime(false);
                    } else if (!rs423() && motor) {           // to the cassette
                        tapeRecord(v);
                        aciaStatus &= ~0x02;
                        rsTxTime = rsByteTime(false);
                    }
                    return;
                }
                if (v == aciaCtrl) return;
                aciaCtrl = v;
                if ((v & 3) == 3) { aciaStatus &= 0x0C; if (!(aciaStatus & 0x08)) aciaStatus |= 0x02; }
                return;
            }
            if (a < 0xFE18) {
                serialUla = v;
                motor = (v & 0x80) != 0;
                if (v & 0x40) aciaStatus &= ~0x0C;       // RS423
                else aciaStatus &= ~0x08;                // cassette
                return;
            }
            return;
        case 0x20:
            if (a & 0x10) romSel = v & 15;               // ROMSEL (&FE30)
            else if (!(a & 1)) ulaCtrl = v;
            else ulaPal[v >> 4] = (v & 0x0F) ^ 7;
            return;
        case 0x40: sysVia.write(a & 15, v); sysViaWritten(a & 15); return;
        case 0x60: userVia.write(a & 15, v); return;
        case 0x80:
            if (a & 4) fdcWrite(a & 3, v);
            else {
                fdcCtrl = v;
                if (!(v & 0x20)) {                       // reset the 1770
                    fdcStatus = 0; fdcPhase = 0; fdcIntrq = fdcDrq = false; fdcType1 = true; fdcSector = 1;
                }
            }
            return;
        case 0xC0:
            if (!(a & 3)) {
                adcStatus = (v & 0x0F) | 0x80;
                adcTime = (v & 8) ? 20000 : 8000;
                sysVia.setCB1(true);
            }
            return;
        default: return;
    }
}

// ---------------------------------------------------------------- system VIA

void Bbc::sysViaWritten(int reg) {
    if (reg == 0 || reg == 2) {
        // Port B bits 0-2 address one bit of IC32, bit 3 is its new value.
        uint8_t pb = (sysVia.orb & sysVia.ddrb) | (~sysVia.ddrb & 0xFF);
        uint8_t old = ic32;
        if (pb & 8) ic32 |= 1 << (pb & 7); else ic32 &= ~(1 << (pb & 7));
        updateSlowBus();
        if ((old & 1) && !(ic32 & 1)) snWrite(sysVia.inA);    // sound chip write enable
        if (master) { cmosUpdate(); updateSlowBus(); }
    } else if (reg == 1 || reg == 3 || reg == 15) {
        if (master) cmosUpdate();
        updateSlowBus();
    }
}

void Bbc::updateSlowBus() {
    uint8_t sdb = (sysVia.ora & sysVia.ddra) | (~sysVia.ddra & 0xFF);
    int col = sdb & 15, row = (sdb >> 4) & 7;
    if (!(ic32 & 8)) {
        // Keyboard enabled for single key reads: bit 7 says if the key is down.
        if (!(col < (master ? 13 : 10) && keyDown(row, col))) sdb &= 0x7F;
    }
    // Master: the clock chip drives the slow bus while it's being read.
    if (master && cmosCe && cmosDs && (ic32 & 2)) sdb = cmosRead(cmosAddr);
    sysVia.inA = sdb;
    // CA2: any key (rows 1-7) down, in all columns when scanning, else the selected one.
    bool any = false;
    int cols = master ? 13 : 10;
    for (int c = 0; c < cols && !any; c++) {
        if (!(ic32 & 8) && c != col) continue;
        for (int r = 1; r < 8; r++) if (keys[r * 16 + c]) { any = true; break; }
    }
    sysVia.setCA2(any);
    // Port B: joystick fire buttons (low = pressed), speech not fitted.
    sysVia.inB = (joy & JOY_FIRE) ? 0xEF : 0xFF;
}

// ---------------------------------------------------------------- timing

void Bbc::clock() {
    cycles++;
    if (!(cycles & 1)) {
        sysVia.tick(1);
        userVia.tick(1);
    }
    if ((ulaCtrl & 0x10) || (cycles & 1)) crtcTick();
    if (!(cycles & 7)) soundTick();
    if (tapeDeckPlay && motor) tapeTick();
    if (adcTime > 0 && --adcTime == 0) adcTick();
    if (serial.enabled && rs423()) rsTick();
    else if (rsTxTime > 0 && --rsTxTime == 0) aciaStatus |= 0x02;   // a byte to the cassette has gone
    if (fdcTimer > 0 || motorOn) fdcTick();
    bool n = fdcIntrq || fdcDrq;
    if (n && !nmiLast) cpu.nmi();
    nmiLast = n;
    cpu.irqLine = sysVia.irq() || userVia.irq() || aciaIrq() || scsi.irq();
    if (econetStation && !(cycles & 15)) {
        adlc.tick(16);
        Econet::net().tick(16);
        if (adlc.takeInterrupt() && econetNmiOn) cpu.nmi();
    }
}

// ---------------------------------------------------------------- video

void Bbc::putPixels(int x, int n, uint32_t c) {
    int y = beamLine - YSTART;
    if (y < 0 || y >= H) return;
    uint32_t* o = fb + y * W;
    for (int i = 0; i < n; i++, x++) if (x >= 0 && x < W) o[x] = c;
}

void Bbc::ttxLineStart() {
    ttxCol = 7; ttxBg = 0; ttxBank = 0; ttxHeldBank = 0;
    ttxGfx = ttxSep = ttxHold = ttxFlash = false;
    ttxHeld = 0x20;
}

// One SAA5050 character cell (16 pixels), two characters behind the CRTC.
void Bbc::ttxRender(int x, uint8_t in) {
    uint8_t dat = ttxBuf[0];
    ttxBuf[0] = ttxBuf[1];
    ttxBuf[1] = in;
    if (dat == 0xFF) { putPixels(x, 16, COLOURS[0]); return; }
    int col = ttxCol, bank = ttxBank;
    bool flash = ttxFlash, dbl = ttxDbl;
    bool holdOff = false, holdClear = false;
    if (dat < 0x20) {
        switch (dat) {
            case 1: case 2: case 3: case 4: case 5: case 6: case 7:
                ttxGfx = false; ttxCol = dat; ttxBank = 0; holdClear = true; break;
            case 8: ttxFlash = true; break;
            case 9: ttxFlash = false; break;
            case 12: if (ttxDbl) { ttxDbl = false; ttxHeld = 0; } break;
            case 13: if (!ttxDbl) { ttxDbl = true; ttxWasDbl = true; ttxHeld = 0; } break;
            case 17: case 18: case 19: case 20: case 21: case 22: case 23:
                ttxGfx = true; ttxCol = dat & 7; ttxBank = ttxSep ? 2 : 1; break;
            case 24: ttxCol = col = ttxBg; break;
            case 25: if (ttxGfx) ttxBank = 1; ttxSep = false; break;
            case 26: if (ttxGfx) ttxBank = 2; ttxSep = true; break;
            case 28: ttxBg = 0; break;
            case 29: ttxBg = ttxCol; break;
            case 30: ttxHold = true; break;
            case 31: holdOff = true; break;
        }
        if (ttxHold) {
            dat = ttxHeld;
            if (!(dat & 0x20)) dat = 0x20;
            bank = ttxHeldBank;
        } else dat = 0x20;
        if (dbl != ttxDbl) dat = 0x20;
        if (!ttxHold || !ttxGfx) ttxHeld = 0x20;
    } else if (ttxGfx && (dat & 0x20)) {
        ttxHeld = dat;
        ttxHeldBank = bank;
    }
    uint32_t bgc = COLOURS[ttxBg & 7];
    if (flash && !ttxFlashOn) {
        putPixels(x, 16, bgc);
    } else {
        int row;
        if (dbl) row = ttxNextDbl ? (sc >> 1) + 5 : (sc >> 1);
        else row = sc;
        if (row > 9) row = 9;
        uint32_t fgc = (!ttxDbl && ttxNextDbl) ? bgc : COLOURS[col & 7];
        const uint8_t* p = ttxFont + (bank * 96 + ((dat & 0x7F) - 0x20)) * 160 + row * 16;
        int y = beamLine - YSTART;
        if (y >= 0 && y < H) {
            uint32_t* o = fb + y * W;
            for (int i = 0; i < 16; i++) {
                int xx = x + i;
                if (xx < 0 || xx >= W) continue;
                // Each byte holds two fields' intensities; show their average.
                int lvl = (p[i] & 15) + (p[i] >> 4);
                if (lvl == 0) o[xx] = bgc;
                else if (lvl >= 30) o[xx] = fgc;
                else {
                    uint32_t r = 0xFF000000;
                    for (int s = 0; s < 24; s += 8) {
                        int a = (bgc >> s) & 0xFF, b = (fgc >> s) & 0xFF;
                        r |= uint32_t(a + (b - a) * lvl / 30) << s;
                    }
                    o[xx] = r;
                }
            }
        }
    }
    if (holdOff) { ttxHold = false; ttxHeld = 0x20; }
    if (holdClear) ttxHeld = 0x20;
}

void Bbc::renderChar(bool displayed) {
    bool fast = ulaCtrl & 0x10;
    int cw = fast ? 8 : 16;
    int x = lineX - XSTART;
    bool teletext = ulaCtrl & 2;
    if (displayed) {
        uint8_t dat;
        bool interlaceVideo = (crtc[8] & 3) == 3;
        if (ma & 0x2000) {
            uint16_t bank = 0x3C00 | ((crtc[12] & 8) << 11);
            dat = vram(bank | (ma & 0x3FF));
        } else {
            uint16_t addr = interlaceVideo ? (ma << 3) | ((sc & 3) << 1) : (ma << 3) | (sc & 7);
            if (addr & 0x8000) addr -= SCREEN_LEN[((ic32 & 0x10) ? 2 : 0) | ((ic32 & 0x20) ? 1 : 0)];
            dat = vram(addr & 0x7FFF);
        }
        if ((crtc[8] & 0x30) == 0x30 || ((sc & 8) && !teletext)) {
            putPixels(x, cw, COLOURS[0]);            // the gaps between text rows in modes 3 and 6
            if (teletext) ttxRender(x + TTX_SHIFT, 0xFF);
        } else if (teletext) {
            ttxRender(x + TTX_SHIFT, dat & 0x7F);
        } else {
            int pw = 8 >> ((ulaCtrl >> 2) & 3);      // pixel width in 16 MHz dots
            int y = beamLine - YSTART;
            if (y >= 0 && y < H) {
                uint32_t* o = fb + y * W;
                uint8_t s = dat;
                bool flash = ulaCtrl & 1;
                for (int px = 0; px < cw; px += pw) {
                    int idx = ((s >> 4) & 8) | ((s >> 3) & 4) | ((s >> 2) & 2) | ((s >> 1) & 1);
                    s = (s << 1) | 1;
                    uint8_t c = ulaPal[idx];
                    if ((c & 8) && flash) c ^= 7;
                    uint32_t rgb = COLOURS[c & 7];
                    for (int k = 0; k < pw; k++) { int xx = x + px + k; if (xx >= 0 && xx < W) o[xx] = rgb; }
                }
            }
        }
        if (cursorLine && cursorBlinkOn && ma == (((crtc[14] << 8) | crtc[15]) & 0x3FFF)) {
            static const int SKEW[4] = {3, 2, 1, 0};
            cursorDraw = SKEW[crtc[8] >> 6];
        }
        ma++;
    } else {
        if (teletext) ttxRender(x + TTX_SHIFT, 0xFF);
        else putPixels(x, cw, COLOURS[0]);
    }
    if (cursorDraw) {
        static const uint8_t LOOK[7] = {0, 0, 0, 0x80, 0x40, 0x20, 0x20};
        if (ulaCtrl & LOOK[cursorDraw]) {
            // The SAA5050 adds a character of delay that the cursor doesn't have.
            if (teletext) x -= 16;
            int y = beamLine - YSTART;
            if (y >= 0 && y < H)
                for (int i = 0; i < cw; i++) { int xx = x + i; if (xx >= 0 && xx < W) fb[y * W + xx] ^= 0x00FFFFFF; }
        }
        if (++cursorDraw == 7) cursorDraw = 0;
    }
}

void Bbc::crtcTick() {
    if (hc == crtc[1]) hdisp = false;
    if (hc == crtc[2]) {                              // horizontal sync: next beam line
        beamLine++;
        lineX = 0;
    }
    renderChar(hdisp);
    lineX += (ulaCtrl & 0x10) ? 8 : 16;

    if (hc != crtc[0]) { hc = (hc + 1) & 0xFF; return; }

    // End of a scan line.
    hc = 0;
    ttxLineStart();
    bool interlaceVideo = (crtc[8] & 3) == 3;
    int r11 = crtc[11] & 31, r10 = crtc[10] & 31;
    if (sc == r11 || (interlaceVideo && sc == (r11 >> 1))) cursorLine = false;
    if (vadj) {
        sc = (sc + 1) & 31;
        ma = maBack;
        if (--vadj == 0) {
            vdisp = crtc[6] != 0;
            ma = maBack = ((crtc[12] << 8) | crtc[13]) & 0x3FFF;
            sc = 0;
        }
    } else if (sc == crtc[9] || (interlaceVideo && sc == (crtc[9] >> 1))) {
        // End of a character row.
        maBack = ma;
        sc = 0;
        cursorLine = false;
        ttxNextDbl = ttxNextDbl ? false : ttxWasDbl;
        int oldvc = vc;
        vc = (vc + 1) & 127;
        if (vc == crtc[6]) vdisp = false;
        if (oldvc == crtc[4]) {
            vc = 0;
            vadj = crtc[5];
            if (!vadj) {
                vdisp = crtc[6] != 0;
                ma = maBack = ((crtc[12] << 8) | crtc[13]) & 0x3FFF;
            }
            crtcFrames++;
            static const int BLINK[4] = {0, 0, 8, 16};
            int mode = (crtc[10] & 0x60) >> 5;
            cursorBlinkOn = mode == 0 ? true : (crtcFrames & BLINK[mode]) != 0;
        }
        if (vc == crtc[7]) {                          // vertical sync
            if (cycles - frameStartCycle >= 20000) frameDone = true;   // ignore a CRTC not yet set up
            beamLine = 0;
            sysVia.setCA1(true);
            vsyncLines = (crtc[3] >> 4) ? (crtc[3] >> 4) + 1 : 17;
            if (++ttxFlashTime == (ttxFlashOn ? 32 : 16)) { ttxFlashOn = !ttxFlashOn; ttxFlashTime = 0; }
        }
    } else {
        sc = (sc + 1) & 31;
        ma = maBack;
    }
    ttxDbl = ttxWasDbl = false;
    if (sc == r10 || (interlaceVideo && sc == (r10 >> 1))) cursorLine = true;
    if (vsyncLines && --vsyncLines == 0) sysVia.setCA1(false);
    hdisp = vdisp;
}

// ---------------------------------------------------------------- sound

void Bbc::snWrite(uint8_t v) {
    int ch;
    if (v & 0x80) {
        snLatch = (v >> 4) & 7;
        ch = snLatch >> 1;
        if (snLatch & 1) snVol[ch] = v & 15;
        else if (ch == 3) { snNoise = v & 7; snLfsr = 0x4000; }
        else snPeriod[ch] = (snPeriod[ch] & 0x3F0) | (v & 15);
    } else {
        ch = snLatch >> 1;
        if (snLatch & 1) snVol[ch] = v & 15;
        else if (ch == 3) { snNoise = v & 7; snLfsr = 0x4000; }
        else snPeriod[ch] = (snPeriod[ch] & 15) | ((v & 0x3F) << 4);
    }
}

// 250 kHz: the SN76489's 4 MHz clock divided by 16.
void Bbc::soundTick() {
    static float VOL[16];
    static bool init = false;
    if (!init) { for (int i = 0; i < 15; i++) VOL[i] = powf(10.0f, -0.1f * i); VOL[15] = 0; init = true; }
    float sum = 0;
    for (int ch = 0; ch < 3; ch++) {
        int p = snPeriod[ch] ? snPeriod[ch] : 0x400;
        if (p == 1) snOut[ch] = true;                // period 1: a steady level (sample playback)
        else if (++snCount[ch] >= p) { snCount[ch] = 0; snOut[ch] = !snOut[ch]; }
        if (snOut[ch]) sum += VOL[snVol[ch]];
    }
    static const int NOISE[3] = {0x10, 0x20, 0x40};
    int np = (snNoise & 3) == 3 ? (snPeriod[2] ? snPeriod[2] : 0x400) : NOISE[snNoise & 3];
    if (++snCount[3] >= np) {
        snCount[3] = 0;
        snOut[3] = !snOut[3];
        if (snOut[3]) {
            uint16_t fb = (snNoise & 4) ? ((snLfsr ^ (snLfsr >> 1)) & 1) : (snLfsr & 1);
            snLfsr = (snLfsr >> 1) | (fb << 14);
        }
    }
    if (snLfsr & 1) sum += VOL[snVol[3]];
    sampleAcc += sum;
    sampleTicks++;
    samplePos += 1.0;
    const double ticksPerSample = 250000.0 / SAMPLE_RATE;
    if (samplePos >= ticksPerSample) {
        samplePos -= ticksPerSample;
        float x = sampleAcc / sampleTicks * 0.25f;
        sampleAcc = 0; sampleTicks = 0;
        float y = x - dcIn + 0.995f * dcOut;
        dcIn = x; dcOut = y;
        int s = int(y * 30000.0f);
        if (audioCount < 2048) audioBuf[audioCount++] = (int16_t)std::max(-32768, std::min(32767, s));
    }
}

// ---------------------------------------------------------------- ADC (joystick)

void Bbc::adcTick() {
    int ch = adcStatus & 3;
    uint16_t v = 0x8000;
    if (ch == 0) v = (joy & JOY_LEFT) ? 0xFFF0 : (joy & JOY_RIGHT) ? 0x0000 : 0x8000;
    if (ch == 1) v = (joy & JOY_UP) ? 0xFFF0 : (joy & JOY_DOWN) ? 0x0000 : 0x8000;
    adcStatus = (adcStatus & 0x0F) | 0x40 | ((v & 0xC000) >> 10);
    adcHigh = v >> 8;
    adcLow = v & 0xFF;
    sysVia.setCB1(false);
}

// ---------------------------------------------------------------- RS423 (WiFi modem)

int32_t Bbc::rsByteTime(bool rx) const {
    // Serial ULA: transmit rate in bits 0-2, receive in 3-5; the ACIA divides by 16 or 64.
    static const int RATE[8] = {19200, 1200, 4800, 150, 9600, 300, 2400, 75};
    int baud = RATE[rx ? (serialUla >> 3) & 7 : serialUla & 7];
    if ((aciaCtrl & 3) == 2) baud /= 4;
    return int32_t(int64_t(CLOCK) * 10 / std::max(1, baud));
}

void Bbc::rsTick() {
    if (rsTxTime > 0 && --rsTxTime == 0) aciaStatus |= 0x02;
    if (rsRxTime > 0) rsRxTime--;
    if (rsRxTime == 0 && !(aciaStatus & 0x01) && serial.pending() && (aciaCtrl & 3) != 3) {
        aciaRx = serial.take();
        aciaStatus |= 0x81;
        rsRxTime = rsByteTime(true);
    }
}

// ---------------------------------------------------------------- tape

void Bbc::tapeTick() {
    if (--tapeTimer > 0) return;
    tapeTimer = fastTape ? std::max(400, byteTime / 10) : byteTime;
    while (tapePos < tapeEvents.size()) {
        uint16_t e = tapeEvents[tapePos++];
        if (e >= 0x300) { byteTime = CLOCK / std::max(1, e & 0xFF); continue; }
        if (e < 0x100) {
            aciaStatus &= ~0x04;                       // carrier detected
            aciaRx = uint8_t(e);
            aciaStatus |= 0x81;
        } else if (e == 0x100) {
            if (!(aciaStatus & 0x04)) aciaStatus |= 0x84;
        }
        break;
    }
}

bool Bbc::loadUef(const uint8_t* d, size_t len, std::string& err) {
    std::vector<uint16_t> ev;
    if (!uefParse(d, len, ev, err)) return false;
    tapeEvents = std::move(ev);
    tapePos = 0; tapeTimer = 0; byteTime = CLOCK / 120;
    tapeDirty = false;
    return true;
}

int Bbc::tapeFirstExec() const { return uefFirstExec(tapeEvents); }

// A byte to the cassette: the carrier tone since the last one (up to a few
// seconds of it) and then the byte, on the end of the tape.
void Bbc::tapeRecord(uint8_t b) {
    uint64_t bt = uint64_t(rsByteTime(false));
    if (tapeEvents.empty() || cycles - lastTapeTx > bt * 2) {
        uint64_t n = lastTapeTx && cycles > lastTapeTx ? (cycles - lastTapeTx) / std::max<uint64_t>(1, bt) : 600;
        tapeEvents.insert(tapeEvents.end(), size_t(std::min<uint64_t>(std::max<uint64_t>(n, 60), 600)), uint16_t(0x100));
    }
    tapeEvents.push_back(b);
    lastTapeTx = cycles;
    tapePos = tapeEvents.size();
    tapeDirty = true;
}

// ---------------------------------------------------------------- 1770 disc controller

int Bbc::sectorOffset(int track, int side, int sector) const {
    if (discDouble) return ((track * 2 + side) * 10 + sector) * 256;
    return (track * 10 + sector) * 256;
}

uint8_t Bbc::type1Status() const {
    uint8_t s = fdcStatus & 0x19;
    if (motorOn) s |= 0x80 | 0x20;
    if (headTrack == 0) s |= 0x04;
    if (!disc.empty() && motorOn && (cycles % 400000) < 8000) s |= 0x02;    // index hole
    return s;
}

uint8_t Bbc::fdcRead(int reg) {
    switch (reg) {
        case 0:
            fdcIntrq = false;
            if (fdcType1) return type1Status();
            return (fdcStatus & ~0x82) | (motorOn ? 0x80 : 0) | (fdcDrq ? 0x02 : 0);
        case 1: return fdcTrack;
        case 2: return fdcSector;
        default:
            fdcDrq = false;
            return fdcData;
    }
}

void Bbc::fdcWrite(int reg, uint8_t v) {
    switch (reg) {
        case 0: fdcCommand(v); break;
        case 1: if (!(fdcStatus & 1)) fdcTrack = v; break;
        case 2: if (!(fdcStatus & 1)) fdcSector = v; break;
        default: fdcData = v; fdcDrq = false; break;
    }
}

void Bbc::fdcDone(uint8_t status) {
    fdcStatus = status & ~1;
    fdcPhase = 0;
    fdcDrq = false;
    fdcIntrq = true;
    motorTimer = 2 * CLOCK;
}

void Bbc::fdcCommand(uint8_t v) {
    if ((v & 0xF0) == 0xD0) {                         // force interrupt
        fdcPhase = 0; fdcTimer = 0; fdcDrq = false;
        fdcType1 = true;
        fdcStatus &= ~1;
        fdcIntrq = (v & 0x0F) != 0;
        return;
    }
    if (fdcStatus & 1) return;
    fdcCmd = v;
    fdcIntrq = false; fdcDrq = false;
    int delay = motorOn ? 200 : 20000;                // spin-up when the motor was off
    motorOn = true;
    motorTimer = 2 * CLOCK;
    fdcStatus = 1;
    if (!(v & 0x80)) {
        // Type I: restore, seek, step.
        fdcType1 = true;
        int steps = 0;
        switch (v >> 5) {
            case 0:
                if (v & 0x10) { steps = fdcData - fdcTrack; fdcTrack = fdcData; }
                else { steps = -headTrack; fdcTrack = 0; }
                if (steps) stepDir = steps > 0 ? 1 : -1;
                break;
            case 1: steps = stepDir; break;           // step in the last direction
            case 2: steps = stepDir = 1; break;
            default: steps = stepDir = -1; break;
        }
        if ((v >> 5) >= 1 && (v & 0x10)) fdcTrack += steps;
        int t = headTrack + steps;
        headTrack = (uint8_t)std::max(0, std::min(83, t));
        fdcPhase = 1;
        fdcTimer = delay + std::abs(steps) * 6000;
        return;
    }
    fdcType1 = false;
    switch (v >> 4) {
        case 0x8: case 0x9: fdcPhase = 2; break;
        case 0xA: case 0xB: fdcPhase = 3; break;
        case 0xC: fdcPhase = 4; break;
        default: fdcPhase = 5; break;                 // read / write track: not supported
    }
    fdcPos = -1;
    fdcTimer = delay + 1000;
}

void Bbc::fdcTick() {
    if (motorOn && fdcPhase == 0 && --motorTimer <= 0) motorOn = false;
    if (fdcTimer <= 0 || --fdcTimer > 0) return;
    int side = (fdcCtrl >> 2) & 1;
    bool fm = fdcCtrl & 0x08;
    bool drive0 = (fdcCtrl & 3) == 1;
    auto sectorOk = [&]() {
        return !disc.empty() && drive0 && fm && fdcTrack == headTrack && headTrack < 80 &&
               fdcSector < 10 && (side == 0 || discDouble);
    };
    switch (fdcPhase) {
        case 1: {
            uint8_t s = 0;
            if ((fdcCmd & 0x04) && (disc.empty() || headTrack >= 80)) s |= 0x10;   // verify failed
            fdcDone(s);
            break;
        }
        case 2:                                        // read sector
            if (fdcPos < 0) {
                if (!sectorOk()) { fdcDone(0x10); break; }
                int off = sectorOffset(headTrack, side, fdcSector);
                for (int i = 0; i < 256; i++) fdcBuf[i] = (off + i < (int)disc.size()) ? disc[off + i] : 0;
                fdcPos = 0;
            }
            if (fdcDrq) { fdcTimer = 16; break; }      // the computer hasn't taken the last byte
            if (fdcPos < 256) {
                fdcData = fdcBuf[fdcPos++];
                fdcDrq = true;
                fdcTimer = 128;                        // 64 us per byte in single density
            } else if (fdcCmd & 0x10) {
                fdcSector++;
                fdcPos = -1;
                fdcTimer = 2000;
            } else fdcDone(0);
            break;
        case 3:                                        // write sector
            if (fdcPos < 0) {
                if (!sectorOk()) { fdcDone(0x10); break; }
                fdcPos = 0;
                fdcDrq = true;
                fdcTimer = 256;
                break;
            }
            if (fdcDrq) { fdcTimer = 16; break; }
            fdcBuf[fdcPos++] = fdcData;
            if (fdcPos < 256) { fdcDrq = true; fdcTimer = 128; break; }
            {
                int off = sectorOffset(headTrack, side, fdcSector);
                if ((int)disc.size() < off + 256) disc.resize(off + 256, 0);
                memcpy(disc.data() + off, fdcBuf, 256);
                discModified = true;
            }
            if (fdcCmd & 0x10) { fdcSector++; fdcPos = -1; fdcTimer = 2000; }
            else fdcDone(0);
            break;
        case 4:                                        // read address
            if (fdcPos < 0) {
                if (disc.empty() || !drive0 || !fm || headTrack >= 80) { fdcDone(0x10); break; }
                static int next = 0;
                next = (next + 1) % 10;
                fdcBuf[0] = headTrack; fdcBuf[1] = 0; fdcBuf[2] = (uint8_t)next; fdcBuf[3] = 1;
                fdcBuf[4] = fdcBuf[5] = 0;
                fdcPos = 0;
            }
            if (fdcDrq) { fdcTimer = 16; break; }
            if (fdcPos < 6) { fdcData = fdcBuf[fdcPos++]; fdcDrq = true; fdcTimer = 128; }
            else { fdcSector = fdcBuf[0]; fdcDone(0); }
            break;
        default:
            fdcDone(0);
            break;
    }
}

// ---------------------------------------------------------------- frame

int Bbc::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    audioCount = 0;
    frameDone = false;
    frameStartCycle = cycles;
    while (!frameDone && cycles - frameStartCycle < 2 * 40000) cpu.step();
    frameCount++;
    memcpy(pixels, fb, sizeof fb);
    std::fill(fb, fb + W * H, 0xFF000000u);
    int n = std::min(audioCount, maxSamples);
    memcpy(audio, audioBuf, n * sizeof(int16_t));
    return n;
}

// ---------------------------------------------------------------- typing / autostart

bool Bbc::asciiKey(char c, int& key, bool& shift) {
    static const char* PLAIN = "QWERTYUIOPASDFGHJKLZXCVBNM";
    static const uint8_t LETTER[26] = {0x10, 0x21, 0x22, 0x33, 0x23, 0x44, 0x35, 0x25, 0x36, 0x37,
        0x41, 0x51, 0x32, 0x43, 0x53, 0x54, 0x45, 0x46, 0x56, 0x61, 0x42, 0x52, 0x63, 0x64, 0x55, 0x65};
    static const uint8_t DIGIT[10] = {0x27, 0x30, 0x31, 0x11, 0x12, 0x13, 0x34, 0x24, 0x15, 0x26};
    shift = false;
    if (c >= 'a' && c <= 'z') c -= 32;
    const char* l = strchr(PLAIN, c);
    if (c && l) { key = LETTER[l - PLAIN]; return true; }
    if (c >= '0' && c <= '9') { key = DIGIT[c - '0']; return true; }
    static const char* SH = "!\"#$%&'()";
    const char* s = strchr(SH, c);
    if (c && s) { key = DIGIT[s - SH + 1]; shift = true; return true; }
    struct { char ch; uint8_t k; bool sh; } T[] = {
        {' ', 0x62, false}, {'\r', 0x49, false}, {'-', 0x17, false}, {'=', 0x17, true}, {'^', 0x18, false},
        {'~', 0x18, true}, {'\\', 0x78, false}, {'|', 0x78, true}, {'@', 0x47, false}, {'[', 0x38, false},
        {'{', 0x38, true}, {'_', 0x28, false}, {':', 0x48, false}, {'*', 0x48, true}, {';', 0x57, false},
        {'+', 0x57, true}, {']', 0x58, false}, {'}', 0x58, true}, {',', 0x66, false}, {'<', 0x66, true},
        {'.', 0x67, false}, {'>', 0x67, true}, {'/', 0x68, false}, {'?', 0x68, true},
    };
    for (auto& t : T) if (t.ch == c) { key = t.k; shift = t.sh; return true; }
    return false;
}

void Bbc::typeStep() {
    if (shiftFrames > 0 && --shiftFrames == 0) { bootShift = false; updateSlowBus(); }
    if (typeQueue.empty() || frameCount < typeAtFrame) return;
    int key; bool shift;
    if (!asciiKey(typeQueue[0], key, shift)) { typeQueue.erase(0, 1); return; }
    // 2 frames down, 2 frames up: the MOS scans the keyboard every 10 ms.
    if (typeState == 0) {
        keys[key] = true;
        if (shift) keys[KEY_SHIFT] = true;
        updateSlowBus();
        typeState = 1; typeTimer = 2;
    } else if (--typeTimer <= 0) {
        if (typeState == 1) {
            keys[key] = false;
            keys[KEY_SHIFT] = false;
            updateSlowBus();
            typeState = 2; typeTimer = 2;
        } else {
            typeState = 0;
            typeQueue.erase(0, 1);
        }
    }
}

// What to type when the disc has no !BOOT set to run (boot option 0).
std::string Bbc::discBootCommand() const {
    if (disc.size() < 512) return "";
    int boot = (disc[0x106] >> 4) & 3;
    if (boot != 0) return "";
    int n = disc[0x105] / 8;
    std::string first;
    for (int i = 0; i < n && i < 31; i++) {
        const uint8_t* e = disc.data() + 8 + i * 8;
        const uint8_t* m = disc.data() + 0x108 + i * 8;
        std::string name;
        for (int k = 0; k < 7 && e[k] > ' '; k++) name += char(e[k] & 0x7F);
        char dir = char(e[7] & 0x7F);
        if (dir != '$') name = std::string(1, dir) + "." + name;
        if (name == "!BOOT" || name == "$.!BOOT") return "*EXEC !BOOT\r";
        if (first.empty() && !name.empty()) {
            uint16_t exec = m[2] | (m[3] << 8);
            bool basic = exec >= 0x8000 && exec < 0xC000;      // entry into the BASIC ROM
            first = (basic ? "CHAIN\"" : "*RUN \"") + name + "\"\r";
        }
    }
    return first;
}

bool Bbc::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "rom") {
        // A sideways ROM into the highest free socket below the DFS (Model B: 13-0;
        // Master: 3-0, below its sideways RAM). 8K ROMs appear twice, as on the real thing.
        if (len != 0x2000 && len != 0x4000) { err = "A sideways ROM is an 8K or 16K file"; return false; }
        std::vector<uint8_t> r(0x4000);
        for (size_t i = 0; i < 0x4000; i++) r[i] = data[i % len];
        bool placed = false;
        if (hasMaster) for (int b = 3; b >= 0; b--) if (masterRom[b].empty()) { masterRom[b] = r; placed = true; break; }
        for (int b = 13; b >= 0; b--)
            if (romSlot[b].empty() && !(b == 12 && !netRom[0].empty())) { romSlot[b] = r; placed = true; break; }
        if (!placed) { err = "Every ROM socket is full"; return false; }
        if (autoStart) powerOn();
        return true;
    }
    if (ext == "ssd" || ext == "dsd") {
        if (len < 512 || len > 2 * 80 * 10 * 256) { err = "Not a .SSD / .DSD disc image"; return false; }
        disc.assign(data, data + len);
        discDouble = ext == "dsd";
        discModified = false;
        headTrack = 0;
        if (autoStart) {
            dfsFitted = true;
            powerOn();
            // SHIFT+BREAK boots the disc; option-0 discs get their first program run.
            bootShift = true; shiftFrames = 100;
            typeQueue = discBootCommand();
            typeAtFrame = frameCount + 150;
        }
        return true;
    }
    if (ext == "uef") {
        if (!loadUef(data, len, err)) return false;
        tapeDeckPlay = true;
        if (autoStart) {
            // Tapes load into the machine without the disc ROM (PAGE at &E00).
            dfsFitted = false;
            powerOn();
            int exec = tapeFirstExec();
            bool basic = exec < 0 || (exec >= 0x8000 && exec < 0xC000);
            typeQueue = basic ? "CHAIN\"\"\r" : "*RUN\r";
            typeAtFrame = frameCount + 50;
        }
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

// ---------------------------------------------------------------- save states

std::vector<uint8_t> Bbc::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_BBC);
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending); w.u8(cpu.jammed);
    w.u32(uint32_t(cycles));
    w.bytes(ram, sizeof ram);
    w.u8(romSel); w.u8(dfsFitted);
    sysVia.save(w); userVia.save(w);
    w.u8(ic32);
    w.u8(crtcAddr); w.bytes(crtc, sizeof crtc);
    w.u8(ulaCtrl); w.bytes(ulaPal, sizeof ulaPal);
    w.u8(hc); w.u8(vc); w.u8(sc); w.u8(vadj); w.u8(vsyncLines);
    w.u16(ma); w.u16(maBack); w.u8(hdisp); w.u8(vdisp); w.u16(beamLine); w.u16(lineX);
    for (int i = 0; i < 4; i++) { w.u16(snPeriod[i]); w.u8(snVol[i]); }
    w.u8(snNoise); w.u8(snLatch); w.u16(snLfsr);
    w.u8(aciaCtrl); w.u8(aciaStatus); w.u8(aciaRx); w.u8(serialUla); w.u8(motor);
    w.u32(uint32_t(tapePos)); w.u32(uint32_t(tapeTimer)); w.u32(uint32_t(byteTime));
    w.u8(adcStatus); w.u8(adcHigh); w.u8(adcLow); w.u32(uint32_t(adcTime));
    w.u8(fdcCtrl); w.u8(fdcStatus); w.u8(fdcTrack); w.u8(fdcSector); w.u8(fdcData); w.u8(fdcCmd);
    w.u8(headTrack); w.u8(uint8_t(fdcPhase)); w.u32(uint32_t(fdcTimer)); w.u16(uint16_t(fdcPos));
    w.u8(fdcIntrq); w.u8(fdcDrq); w.u8(fdcType1); w.u8(motorOn); w.u8(nmiLast);
    w.bytes(fdcBuf, sizeof fdcBuf);
    w.u8(master);
    if (master) {
        w.bytes(lynne, sizeof lynne); w.bytes(andy, sizeof andy); w.bytes(hazel, sizeof hazel);
        w.bytes(&swram[0][0], sizeof swram);
        w.u8(acccon); w.bytes(cmos, sizeof cmos); w.u8(uint8_t(cmosAddr));
    }
    std::vector<uint8_t> hs;
    StateIO io(hs);
    scsi.serialize(io);
    w.u32(uint32_t(hs.size())); w.bytes(hs.data(), hs.size());
    return w.v;
}

bool Bbc::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_BBC) return false;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8(); cpu.jammed = r.u8();
    cycles = r.u32();
    r.bytes(ram, sizeof ram);
    romSel = r.u8(); dfsFitted = r.u8();
    sysVia.load(r); userVia.load(r);
    ic32 = r.u8();
    crtcAddr = r.u8(); r.bytes(crtc, sizeof crtc);
    ulaCtrl = r.u8(); r.bytes(ulaPal, sizeof ulaPal);
    hc = r.u8(); vc = r.u8(); sc = r.u8(); vadj = r.u8(); vsyncLines = r.u8();
    ma = r.u16(); maBack = r.u16(); hdisp = r.u8(); vdisp = r.u8(); beamLine = r.u16(); lineX = r.u16();
    for (int i = 0; i < 4; i++) { snPeriod[i] = r.u16(); snVol[i] = r.u8(); }
    snNoise = r.u8(); snLatch = r.u8(); snLfsr = r.u16();
    aciaCtrl = r.u8(); aciaStatus = r.u8(); aciaRx = r.u8(); serialUla = r.u8(); motor = r.u8();
    size_t tp = r.u32(); tapeTimer = (int32_t)r.u32(); byteTime = (int32_t)r.u32();
    tapePos = std::min(tp, tapeEvents.size());
    adcStatus = r.u8(); adcHigh = r.u8(); adcLow = r.u8(); adcTime = (int32_t)r.u32();
    fdcCtrl = r.u8(); fdcStatus = r.u8(); fdcTrack = r.u8(); fdcSector = r.u8(); fdcData = r.u8(); fdcCmd = r.u8();
    headTrack = r.u8(); fdcPhase = r.u8(); fdcTimer = (int32_t)r.u32(); fdcPos = (int16_t)r.u16();
    fdcIntrq = r.u8(); fdcDrq = r.u8(); fdcType1 = r.u8(); motorOn = r.u8(); nmiLast = r.u8();
    r.bytes(fdcBuf, sizeof fdcBuf);
    // Older states end here (Model B only).
    bool m = r.i < r.n ? r.u8() != 0 : false;
    if (m && !hasMaster) return false;
    master = m;
    cpu.cmos = master;
    if (master) {
        r.bytes(lynne, sizeof lynne); r.bytes(andy, sizeof andy); r.bytes(hazel, sizeof hazel);
        r.bytes(&swram[0][0], sizeof swram);
        acccon = r.u8(); r.bytes(cmos, sizeof cmos); cmosAddr = r.u8();
    }
    scsi.reset();
    adlc.reset(); econetNmiOn = false;
    if (r.i + 4 <= r.n) {                    // the Winchester (newer states)
        uint32_t n = r.u32();
        if (r.i + n <= r.n) { StateIO io(r.p + r.i, n); scsi.serialize(io); r.i += n; if (!io.ok) scsi.reset(); }
    }
    memset(keys, 0, sizeof keys);
    typeQueue.clear(); typeState = 0; bootShift = false;
    cpu.exact = true;
    return r.ok;
}
