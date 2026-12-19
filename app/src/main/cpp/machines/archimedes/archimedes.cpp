// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "archimedes.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {
constexpr int PAGE_SHIFT[4] = {12, 13, 14, 15};
constexpr int KART_CYCLES = 2560;
constexpr uint64_t REV_CYCLES = 1600000;        // a disk turn: 300 rpm at 8 MHz               // a byte on the keyboard link (31250 baud)
// IOC interrupt bits
constexpr uint8_t IRQA_VFLY = 0x08, IRQA_T0 = 0x20, IRQA_T1 = 0x40;
constexpr uint8_t IRQB_SOUND = 0x02, IRQB_KTX = 0x40, IRQB_KRX = 0x80;
constexpr uint8_t FIQ_FDRQ = 0x01, FIQ_FINTRQ = 0x02;
inline uint8_t bcd(int v) { return uint8_t((v / 10) << 4 | (v % 10)); }
}

Archimedes::Archimedes(const uint8_t* roms, size_t len) : cpu(this) {
    std::fill(rom.begin(), rom.end(), 0xFF);
    memcpy(rom.data(), roms, std::min(len, rom.size()));
    if (len >= rom.size() + 256) memcpy(cmosDefault, roms + rom.size(), 256);
    memcpy(cmos, cmosDefault, 256);
    // The VIDC1a's logarithmic DAC: sign in bit 0, then a 4-bit point and a 3-bit chord.
    for (int v = 0; v < 256; v++) {
        int chord = v >> 5, point = (v & 0x1E) >> 1;
        int r = ((16 + point) << chord) - 16;
        ulaw[v] = int16_t((v & 1) ? -r * 8 : r * 8);
    }
    reset();
}

void Archimedes::reset() {
    acia.setup(&serial, CLOCK);
    acia.reset();
    std::fill(ram.begin(), ram.end(), 0);
    latchRom = true;
    pageSize = 0; videoDma = soundDma = osMode = false;
    vInit = vStart = vEnd = vCur = cInit = sStart = sEnd = sCur = sEndCur = 0;
    std::fill(std::begin(pages), std::end(pages), int16_t(-1));
    memset(ppl, 0, sizeof ppl);
    iocCtrl = 0xFF; irqA = 0x91;   // bit 0 is the printer's busy line, which reads 1 when ready irqB = 0x40; fiq = 0x80; maskA = maskB = maskF = 0;
    kartTx = kartRx = 0;
    memset(timerLatch, 0, sizeof timerLatch); memset(timerOut, 0, sizeof timerOut); memset(timerCount, 0, sizeof timerCount);
    timerSub = 0;
    flyback = false;
    kbState = KB_RAK1; kbScanKeys = kbScanMouse = false;
    kbEvents.clear(); toHost.clear(); toHostDelay = toKbDelay = 0; pendingToKb = -1;
    mouseDx = mouseDy = 0;
    sclOut = sdaOut = sdaSlave = true; i2cState = 0; i2cBits = 0;
    // The clock's year lives in the CMOS: bring it up to date (and fix the checksum).
    time_t t = time(nullptr);
    struct tm lt = *localtime(&t);
    int year = lt.tm_year + 1900;
    cmos[(0x80 + 0x40) & 0xFF] = uint8_t(year % 100);
    cmos[(0x81 + 0x40) & 0xFF] = uint8_t(year / 100);
    // *Configure HardDiscs 1 when a hard disc is fitted (0 when not).
    if (econetStation) {
        // *Configure Station, and FS 254 (the built-in file server)
        cmos[0x40] = econetStation; cmos[0x41] = 254; cmos[0x42] = 0;
    }
    adlc.reset(); econetSub = 0;
    uint8_t& discs = cmos[(0x87 + 0x40) & 0xFF];
    discs = uint8_t((discs & ~0x38) | (hd.empty() ? 0 : 0x08));
    int sum = 0;
    for (int n = 0; n < 0xEF; n++) sum += cmos[(n + 0x40) & 0xFF];
    cmos[(0xEF + 0x40) & 0xFF] = uint8_t(sum + 1);
    memset(palette, 0, sizeof palette); border = 0; memset(cursorPal, 0, sizeof cursorPal);
    hcr = 1024; hdsr = 200; hder = 840; vcr = 312; vdsr = 40; vder = 296; vcsr = vcer = 0; hcsr = 0;
    bpp = 0; pixClock = 2; interlace = false; soundFreq = 0;
    line = 0; lineCycles = 0; outY = 0;
    soundSub = soundChan = 0; soundFifoLen = soundFifoPos = 0;
    memset(dacL, 0, sizeof dacL); memset(dacR, 0, sizeof dacR);
    latchA = 0xFF; latchB = 0; drive = -1; side = 0;
    fdcStatus = 0; fdcTrack = 0; fdcSector = 0; fdcData = 0; fdcCmd = 0;
    fdcDrq = fdcIntrq = fdcBusy = false; fdcDelay = 0;
    fdcBuf.clear(); fdcPos = 0; fdcWriting = false;
    hdcRp = hdcWp = 0; hdcStatus = hdcSsb = hdcCmd = hdcOm1 = hdcCul = 0; hdcDrq = hdcFirst = false;
    hdcCyl = hdcHead = hdcSect = hdcLen = hdcTrack = hdcNc = hdcNh = hdcNs = 0; hdcDelay = 0;
    memset(fb, 0, sizeof fb);
    cpu.reset();
}

// ------------------------------------------------------------------ MEMC

bool Archimedes::logical(uint32_t a, bool write, uint32_t& phys) {
    int sh = PAGE_SHIFT[pageSize];
    uint32_t lp = a >> sh;
    int p = pages[lp & 8191];
    if (p < 0) return false;
    if (user) {
        // Page protection: 0 = open, 1 = read-only to user mode, 2/3 = no user access (OS mode reads)
        int lvl = ppl[lp & 8191];
        bool ok = lvl == 0 || (lvl == 1 && (!write || osMode)) || (lvl >= 2 && osMode && !write);
        if (!ok) return false;
    }
    phys = ((uint32_t(p) << sh) | (a & ((1u << sh) - 1))) & (RAM_SIZE - 1);
    return true;
}

void Archimedes::memcRegister(uint32_t a) {
    uint32_t v = ((a >> 2) & 0x7FFF) * 16;
    switch ((a >> 17) & 7) {
        case 0: vInit = v; break;
        case 1: vStart = v; break;
        case 2: vEnd = v; break;
        case 3: cInit = v; break;
        case 4: sStart = v; irqB &= ~IRQB_SOUND; updateIrqs(); break;
        case 5: sEnd = v; break;
        case 6: sCur = sStart; sEndCur = sEnd; irqB |= IRQB_SOUND; updateIrqs(); break;
        case 7:
            pageSize = (a >> 2) & 3;
            videoDma = (a >> 10) & 1;
            soundDma = (a >> 11) & 1;
            osMode = (a >> 12) & 1;
            if (soundDma) { sCur = sStart; sEndCur = sEnd; }
            break;
    }
}

void Archimedes::camWrite(uint32_t d) {
    uint32_t phys = 0, log = 0;
    switch (pageSize) {
        case 0: phys = d & 0x7F; log = ((d >> 12) & 0x7FF) | (((d >> 10) & 3) << 11); break;
        case 1: phys = ((d >> 1) & 0x3F) | ((d & 1) << 6); log = ((d >> 13) & 0x3FF) | (((d >> 10) & 3) << 10); break;
        case 2: phys = ((d >> 2) & 0x1F) | ((d & 3) << 5); log = ((d >> 14) & 0x1FF) | (((d >> 10) & 3) << 9); break;
        case 3: phys = ((d >> 3) & 0xF) | ((d & 1) << 4) | (((d >> 1) & 1) << 6) | (((d >> 2) & 1) << 5);
                log = ((d >> 15) & 0xFF) | (((d >> 10) & 3) << 8); break;
    }
    latchRom = false;
    for (auto& p : pages) if (p == int16_t(phys)) p = -1;   // a physical page maps to one logical page
    pages[log & 8191] = int16_t(phys);
    ppl[log & 8191] = uint8_t((d >> 8) & 3);
}

uint32_t Archimedes::read32(uint32_t a) {
    if (a < 0x2000000) {
        if (latchRom) return uint32_t(rom[a & 0x1FFFFC] | rom[(a & 0x1FFFFC) + 1] << 8 | rom[(a & 0x1FFFFC) + 2] << 16 | rom[(a & 0x1FFFFC) + 3] << 24);
        uint32_t p;
        if (!logical(a, false, p)) { abort = true; return 0; }
        return ramRead32(p & ~3u);
    }
    latchRom = false;
    if (a >= 0x3800000) {
        uint32_t o = a & 0x1FFFFC;
        return uint32_t(rom[o] | rom[o + 1] << 8 | rom[o + 2] << 16 | rom[o + 3] << 24);
    }
    if (user) { abort = true; return 0; }
    if (a < 0x3000000) return ramRead32((a - 0x2000000) & (RAM_SIZE - 4));
    if (a < 0x3400000) {
        if ((a & 0x200000) && ((a >> 16) & 7) == 5 && ((a & 0xF0) == 0x20 || (a & 0xF8) == 0x08)) {
            uint32_t v = hdcRead(a & 0x3C);                 // the hard disc controller is 16 bits wide
            return v | v << 16;
        }
        return ioRead(a) * 0x01010101u;                     // I/O sits on D16-D23; show it on every lane
    }
    return 0;
}

uint8_t Archimedes::read8(uint32_t a) {
    if (a < 0x2000000) {
        if (latchRom) return rom[a & 0x1FFFFF];
        uint32_t p;
        if (!logical(a, false, p)) { abort = true; return 0; }
        return ram[p];
    }
    latchRom = false;
    if (a >= 0x3800000) return rom[a & 0x1FFFFF];
    if (user) { abort = true; return 0; }
    if (a < 0x3000000) return ram[(a - 0x2000000) & (RAM_SIZE - 1)];
    if (a < 0x3400000) return ioRead(a);
    return 0;
}

void Archimedes::write32(uint32_t a, uint32_t v) {
    if (a < 0x2000000) {
        if (latchRom) return;
        uint32_t p;
        if (!logical(a, true, p)) { abort = true; return; }
        p &= ~3u;
        ram[p] = uint8_t(v); ram[p + 1] = uint8_t(v >> 8); ram[p + 2] = uint8_t(v >> 16); ram[p + 3] = uint8_t(v >> 24);
        return;
    }
    latchRom = false;
    if (user) { abort = true; return; }
    if (a < 0x3000000) {
        uint32_t p = (a - 0x2000000) & (RAM_SIZE - 4);
        ram[p] = uint8_t(v); ram[p + 1] = uint8_t(v >> 8); ram[p + 2] = uint8_t(v >> 16); ram[p + 3] = uint8_t(v >> 24);
    } else if (a < 0x3400000) ioWrite(a, v, false);
    else if (a < 0x3600000) vidcWrite(v);
    else if (a < 0x3800000) memcRegister(a);
    else camWrite(a & 0x7FFFFF);
}

void Archimedes::write8(uint32_t a, uint8_t v) {
    if (a < 0x2000000) {
        if (latchRom) return;
        uint32_t p;
        if (!logical(a, true, p)) { abort = true; return; }
        ram[p] = v;
        return;
    }
    latchRom = false;
    if (user) { abort = true; return; }
    uint32_t w = uint32_t(v) * 0x01010101u;            // a byte is driven on all four lanes
    if (a < 0x3000000) ram[(a - 0x2000000) & (RAM_SIZE - 1)] = v;
    else if (a < 0x3400000) ioWrite(a, v, true);
    else if (a < 0x3600000) vidcWrite(w);
    else if (a < 0x3800000) memcRegister(a);
    else camWrite(a & 0x7FFFFF);
}

// ------------------------------------------------------------------ I/O

uint8_t Archimedes::ioRead(uint32_t a) {
    if (!(a & 0x200000)) return 0xFF;                   // podule space: nothing fitted
    int bank = (a >> 16) & 7;
    switch (bank) {
        case 0: return iocRead((a >> 2) & 0x1F);
        case 1: return fdcRead((a >> 2) & 3);
        case 2: if (econetStation) { uint8_t v = adlc.read((a >> 2) & 3); econetIrq(); return v; } return 0xFF;
        case 3: if (serial.enabled) { uint8_t v = acia.read((a >> 2) & 3); serialIrq(); return v; } return 0xFF;
        case 5:
            switch (a & 0xFC) {
                case 0x08: case 0x0C: case 0x20: case 0x24: return uint8_t(hdcRead(a & 0x3C));
                case 0x18: return latchB;
                case 0x40: return latchA;
                default: return 0xFF;
            }
        default: return 0xFF;
    }
}

void Archimedes::ioWrite(uint32_t a, uint32_t v, bool byte) {
    if (!(a & 0x200000)) return;
    int bank = (a >> 16) & 7;
    uint8_t b = byte ? uint8_t(v) : uint8_t(v >> 16);     // the IOC takes D16-D23
    switch (bank) {
        case 0: iocWrite((a >> 2) & 0x1F, b); break;
        case 1: fdcWrite((a >> 2) & 3, b); break;
        case 2: if (econetStation) { adlc.write((a >> 2) & 3, b); econetIrq(); } break;
        case 3: if (serial.enabled) { acia.write((a >> 2) & 3, b); serialIrq(); } break;
        case 5:
            switch (a & 0xFC) {
                case 0x00: case 0x04: case 0x28: case 0x2C: hdcWrite(a & 0x3C, byte ? uint16_t(v & 0xFF) : uint16_t(v >> 16)); break;
                default: periph5Write(a, b); break;
            }
            break;
        default: break;
    }
}

void Archimedes::periph5Write(uint32_t a, uint8_t v) {
    switch (a & 0xFC) {
        case 0x10: prnData = v; break;                  // the printer port's data
        case 0x18:                                       // latch B: FDC reset, density, printer strobe
            if ((latchB & 8) && !(v & 8)) { fdcBusy = false; fdcDrq = false; fdcSetIntrq(false); fdcStatus = 0; }
            // the printer takes the byte as STROBE (bit 4) goes low and acknowledges
            // it (IRQ A bit 2, PACK) once STROBE is back up; it's never busy (bit 0)
            if ((latchB & 0x10) && !(v & 0x10)) { printer.put(prnData); irqA |= 0x04; updateIrqs(); }
            latchB = v;
            break;
        case 0x40:                                       // latch A: drive select (active low), side, motor
            latchA = v;
            drive = !(v & 1) ? 0 : !(v & 2) ? 1 : -1;
            side = (v & 0x10) ? 0 : 1;
            break;
        default: break;
    }
}

// ------------------------------------------------------------------ IOC

// The 6551's interrupt is IRQ B bit 2 ("serial line").
void Archimedes::serialIrq() {
    uint8_t want = acia.irq() ? 0x04 : 0;
    if ((irqB & 0x04) != want) { irqB = uint8_t((irqB & ~0x04) | want); updateIrqs(); }
}

// The ADLC's interrupt is FIQ bit 2 ("Econet").
void Archimedes::econetIrq() {
    uint8_t want = adlc.irq() ? 0x04 : 0;
    adlc.takeInterrupt();
    if ((fiq & 0x04) != want) { fiq = uint8_t((fiq & ~0x04) | want); updateIrqs(); }
}

void Archimedes::setOption(int id, int value) {
    if (id != OPT_ECONET) return;
    uint8_t st = uint8_t(value < 0 || value > 254 ? 0 : value);
    if (st == econetStation) return;
    econetStation = st;
    adlc.station = st;
    if (st) Econet::net().attach(&adlc); else Econet::net().detach(&adlc);
    reset();
}

void Archimedes::updateIrqs() {
    cpu.setIrq((irqA & maskA) || (irqB & maskB));
    cpu.setFiq(fiq & maskF);
}

uint8_t Archimedes::iocRead(uint32_t reg) {
    switch (reg) {
        case 0: {
            bool sda = sdaOut && sdaSlave;
            bool ready = drive >= 0 && disks[drive].loaded;
            return uint8_t((iocCtrl & 0x3C & ~0x04) | (sda ? 1 : 0) | (sclOut ? 2 : 0) | (ready ? 4 : 0) | 0x40 | (flyback ? 0x80 : 0));   // bit 6: the printer's ACK line, idle high
        }
        case 1: irqB &= ~IRQB_KRX; updateIrqs(); return kartRx;
        case 4: return irqA;
        case 5: return irqA & maskA;
        case 6: return maskA;
        case 8: return irqB;
        case 9: return irqB & maskB;
        case 10: return maskB;
        case 12: return fiq;
        case 13: return fiq & maskF;
        case 14: return maskF;
        case 16: return uint8_t(timerOut[0]); case 17: return uint8_t(timerOut[0] >> 8);
        case 20: return uint8_t(timerOut[1]); case 21: return uint8_t(timerOut[1] >> 8);
        case 24: return uint8_t(timerOut[2]); case 25: return uint8_t(timerOut[2] >> 8);
        case 28: return uint8_t(timerOut[3]); case 29: return uint8_t(timerOut[3] >> 8);
        default: return 0;
    }
}

void Archimedes::iocWrite(uint32_t reg, uint8_t v) {
    switch (reg) {
        case 0:
            iocCtrl = v | 0xC0;
            i2cWrite(v & 2, v & 1);
            break;
        case 1:                                          // to the keyboard
            irqB &= ~IRQB_KTX; updateIrqs();
            pendingToKb = v; toKbDelay = KART_CYCLES;
            break;
        case 5: irqA &= ~(v & 0x7C); updateIrqs(); break;
        case 6: maskA = v; updateIrqs(); break;
        case 10: maskB = v; updateIrqs(); break;
        case 14: maskF = v; updateIrqs(); break;
        case 16: case 20: case 24: case 28: timerLatch[(reg - 16) / 4] = uint16_t((timerLatch[(reg - 16) / 4] & 0xFF00) | v); break;
        case 17: case 21: case 25: case 29: timerLatch[(reg - 17) / 4] = uint16_t((timerLatch[(reg - 17) / 4] & 0xFF) | v << 8); break;
        case 18: case 22: case 26: case 30: timerCount[(reg - 18) / 4] = timerLatch[(reg - 18) / 4]; break;    // go
        case 19: case 23: case 27: case 31: timerOut[(reg - 19) / 4] = uint16_t(timerCount[(reg - 19) / 4]); break;   // latch
        default: break;
    }
}

void Archimedes::iocTick(int cycles) {
    // Timers count at 2 MHz.
    timerSub += cycles;
    int ticks = timerSub >> 2;
    timerSub &= 3;
    if (ticks) {
        for (int t = 0; t < 4; t++) {
            timerCount[t] -= ticks;
            if (timerCount[t] < 0) {
                int period = timerLatch[t] + 1;
                while (timerCount[t] < 0) timerCount[t] += period;
                if (t == 0) irqA |= IRQA_T0;
                else if (t == 1) irqA |= IRQA_T1;
                if (t < 2) updateIrqs();
            }
        }
    }
    // The keyboard link, both ways.
    if (pendingToKb >= 0 && (toKbDelay -= cycles) <= 0) {
        uint8_t b = uint8_t(pendingToKb);
        pendingToKb = -1;
        irqB |= IRQB_KTX; updateIrqs();
        kbFromHost(b);
    }
    if (!toHost.empty()) {
        if ((toHostDelay -= cycles) <= 0) {
            kartRx = toHost.front();
            toHost.pop_front();
            irqB |= IRQB_KRX; updateIrqs();
            toHostDelay = KART_CYCLES;
        }
    } else {
        toHostDelay = KART_CYCLES;
    }
}

// ------------------------------------------------------------------ keyboard

void Archimedes::kbFromHost(uint8_t b) {
    if (b == 0xFF) { kbSend(0xFF); kbState = KB_RAK1; kbScanKeys = kbScanMouse = false; return; }   // HRST
    switch (kbState) {
        case KB_RAK1:
            if (b == 0xFE) { kbSend(0xFE); kbState = KB_RAK2; } else kbSend(0xFF);
            return;
        case KB_RAK2:
            if (b == 0xFD) { kbSend(0xFD); kbState = KB_IDLE; } else { kbSend(0xFF); kbState = KB_RAK1; }
            return;
        case KB_BACK:
            if (b == 0x3F) { kbSend(kbSecond); kbState = KB_ACK; return; }
            break;
        default:
            break;
    }
    if (b >= 0x30 && b <= 0x33) {                       // NACK, SACK, MACK, SMAK
        kbScanKeys = b & 1;
        kbScanMouse = b & 2;
        kbState = KB_IDLE;
        kbPoll();
    } else if (b == 0x20) {                              // RQID
        kbSend(0x81);
    } else if (b == 0x22) {                              // RQMP: the mouse, now
        int dx = std::clamp(mouseDx, -63, 63), dy = std::clamp(mouseDy, -63, 63);
        mouseDx -= dx; mouseDy -= dy;
        kbSendMessage(uint8_t(dx & 0x7F), uint8_t(dy & 0x7F));
    } else if ((b & 0xF0) == 0x40) {                     // RQPD
        kbSend(uint8_t(0xE0 | (b & 15)));
    }
    // LEDS (0x00-0x07), PRST: nothing to do
}

void Archimedes::kbPoll() {
    if (kbState != KB_IDLE || !toHost.empty()) return;
    if (kbScanKeys && !kbEvents.empty()) {
        uint8_t e = kbEvents.front();
        kbEvents.pop_front();
        uint8_t k = e & 0x7F, base = (e & 0x80) ? 0xD0 : 0xC0;
        kbSendMessage(uint8_t(base | (k >> 4)), uint8_t(base | (k & 15)));
        return;
    }
    if (kbScanMouse && (mouseDx || mouseDy)) {
        int dx = std::clamp(mouseDx, -63, 63), dy = std::clamp(mouseDy, -63, 63);
        mouseDx -= dx; mouseDy -= dy;
        kbSendMessage(uint8_t(dx & 0x7F), uint8_t(dy & 0x7F));
    }
}

void Archimedes::setKey(int key, bool down) {
    if (key < 0 || key > 0x7F) return;
    kbEvents.push_back(uint8_t(key | (down ? 0 : 0x80)));
}

void Archimedes::setMouse(int dx, int dy, int buttons) {
    // One mouse count moves the pointer 1.5 of our pixels: scale so the host's pixels match.
    mouseFx += dx * 2; mouseFy += dy * 2;
    mouseDx += mouseFx / 3; mouseFx %= 3;
    mouseDy -= mouseFy / 3; mouseFy %= 3;               // up is positive
    // Left = Select, right = Menu, middle = Adjust.
    static const int keys[3] = {0x70, 0x71, 0x72};
    for (int b = 0; b < 3; b++) {
        bool now = buttons & (1 << b), was = mouseButtons & (1 << b);
        if (now != was) setKey(keys[b], now);
    }
    mouseButtons = buttons;
}

// ------------------------------------------------------------------ PCF8583 clock / CMOS on I2C

uint8_t Archimedes::clockReg(int r) {
    time_t t = time(nullptr);
    struct tm lt = *localtime(&t);
    switch (r) {
        case 1: return 0;
        case 2: return bcd(lt.tm_sec);
        case 3: return bcd(lt.tm_min);
        case 4: return bcd(lt.tm_hour);
        case 5: return uint8_t(bcd(lt.tm_mday) | (((lt.tm_year + 1900) & 3) << 6));
        case 6: return uint8_t(bcd(lt.tm_mon + 1) | (lt.tm_wday << 5));
        default: return cmos[r];
    }
}

void Archimedes::i2cWrite(bool scl, bool sda) {
    enum { IDLE, RX, RX_ACK, TX, TX_ACK };
    enum { ADDR, WORD, DATA };
    bool prevScl = sclOut, prevSda = sdaOut;
    sclOut = scl; sdaOut = sda;
    if (scl && prevScl && sda != prevSda) {
        sdaSlave = true;
        if (!sda) { i2cState = RX; i2cPurpose = ADDR; i2cBits = 0; i2cByte = 0; }    // start
        else i2cState = IDLE;                                                      // stop
        return;
    }
    if (scl && !prevScl) {                               // rising edge: sample
        if (i2cState == RX) { i2cByte = uint8_t(i2cByte << 1 | (sda ? 1 : 0)); i2cBits++; }
        else if (i2cState == TX_ACK) i2cNack = sda;
        return;
    }
    if (scl || !prevScl) return;
    switch (i2cState) {                                  // falling edge: drive the line
        case RX:
            if (i2cBits < 8) return;
            if (i2cPurpose == ADDR) {
                if ((i2cByte & 0xFE) != 0xA0) { i2cState = IDLE; return; }
                i2cRead = i2cByte & 1;
            } else if (i2cPurpose == WORD) {
                i2cAddr = i2cByte;
            } else {
                cmos[i2cAddr++] = i2cByte;
            }
            sdaSlave = false;                            // acknowledge
            i2cState = RX_ACK;
            break;
        case RX_ACK:
            sdaSlave = true;
            if (i2cPurpose == ADDR && i2cRead) {
                i2cByte = clockReg(i2cAddr++);
                i2cBits = 0;
                sdaSlave = i2cByte & 0x80;
                i2cState = TX;
            } else {
                i2cPurpose = i2cPurpose == ADDR ? WORD : DATA;
                i2cBits = 0; i2cByte = 0;
                i2cState = RX;
            }
            break;
        case TX:
            if (++i2cBits < 8) { sdaSlave = (i2cByte << i2cBits) & 0x80; return; }
            sdaSlave = true;
            i2cState = TX_ACK;
            break;
        case TX_ACK:
            if (i2cNack) { i2cState = IDLE; sdaSlave = true; return; }
            i2cByte = clockReg(i2cAddr++);
            i2cBits = 0;
            sdaSlave = i2cByte & 0x80;
            i2cState = TX;
            break;
        default: break;
    }
}

// ------------------------------------------------------------------ VIDC

uint32_t Archimedes::vidcColour(uint32_t v) const {
    uint32_t r = (v & 15) * 17, g = ((v >> 4) & 15) * 17, b = ((v >> 8) & 15) * 17;
    return 0xFF000000u | r << 16 | g << 8 | b;
}

int Archimedes::cyclesPerLine() const {
    static const int clocks[4] = {8, 12, 16, 24};
    int c = hcr * 8 / clocks[pixClock];
    return std::max(c, 64);
}

void Archimedes::vidcWrite(uint32_t v) {
    uint32_t reg = v >> 24;
    uint32_t d = v & 0xFFFFFF;
    if (reg < 0x40) { palRaw[reg >> 2] = d; palette[reg >> 2] = vidcColour(d); return; }
    if (reg == 0x40) { palRaw[16] = d; border = vidcColour(d); return; }
    if (reg < 0x50) { palRaw[16 + ((reg - 0x40) >> 2)] = d; cursorPal[((reg - 0x44) >> 2)] = vidcColour(d); return; }
    if (reg >= 0x60 && reg < 0x80) { stereo[(((reg - 0x60) >> 2) + 7) & 7] = d & 7; return; }
    static const int xStep[4] = {19, 11, 7, 5};
    switch (reg) {
        case 0x80: hcr = int((d >> 14) << 1) + 2; break;
        case 0x8C: hRaw[0] = int(d >> 14); hdsr = hRaw[0] * 2 + xStep[bpp]; break;
        case 0x90: hRaw[1] = int(d >> 14); hder = hRaw[1] * 2 + xStep[bpp]; break;
        case 0x98: hcsr = int((d >> 13) & 0x7FF) + 6; break;
        case 0xA0: vcr = int(d >> 14) + 1; break;
        case 0xAC: vdsr = int(d >> 14) + 1; break;
        case 0xB0: vder = int(d >> 14) + 1; break;
        case 0xB8: vcsr = int((d >> 14) & 0x3FF) + 1; break;
        case 0xBC: vcer = int((d >> 14) & 0x3FF) + 1; break;
        case 0xC0: soundFreq = int(d & 0xFF); break;
        case 0xE0:
            pixClock = int(d & 3);
            bpp = int((d >> 2) & 3);
            interlace = d & 0x40;
            hdsr = hRaw[0] * 2 + xStep[bpp];
            hder = hRaw[1] * 2 + xStep[bpp];
            break;
        default: break;
    }
}

void Archimedes::renderLine(int dl) {
    int width = hder - hdsr, lines = vder - vdsr;
    if (width <= 0 || lines <= 0 || width > 1280) return;
    int xs = width <= 320 ? 2 : 1, ys = lines <= 288 ? 2 : 1;
    int outW = std::min(width * xs, W);
    int x0 = (W - outW) / 2;
    int y0 = std::max(0, (H - lines * ys) / 2);
    int bits = 1 << bpp;
    int bytes = width * bits / 8;
    // Fetch the line from the screen memory (it wraps from Vend back to Vstart).
    uint8_t buf[1280];
    for (int i = 0; i < bytes; i++) {
        buf[i] = ram[vCur & 0x7FFFF];
        vCur++;
        if (vCur >= vEnd + 16) vCur = vStart;
    }
    if (!videoDma) memset(buf, 0, size_t(bytes));
    uint32_t row[W];
    for (int x = 0; x < W; x++) row[x] = border;
    int mask = (1 << bits) - 1;
    for (int px = 0; px < width && px * xs < outW; px++) {
        int bit = px * bits;
        int v = (buf[bit >> 3] >> (bit & 7)) & mask;
        uint32_t c;
        if (bpp == 3) {
            uint32_t pal = palRaw[v & 15];
            uint32_t r = (pal & 7) | ((v & 0x10) >> 1), g = ((pal >> 4) & 3) | ((v & 0x60) >> 3), b = ((pal >> 8) & 7) | ((v & 0x80) >> 4);
            c = 0xFF000000u | (r * 17) << 16 | (g * 17) << 8 | (b * 17);
        } else {
            c = palette[v];
        }
        for (int k = 0; k < xs; k++) row[x0 + px * xs + k] = c;
    }
    // The pointer: 32 pixels at 2 bits each, colours 1-3 (0 is see-through).
    int cl = dl + vdsr;
    if (cl >= vcsr && cl < vcer) {
        uint32_t ca = (cInit + uint32_t(cl - vcsr) * 8) & 0x7FFFF;
        int cx = hcsr - hdsr;
        for (int px = 0; px < 32; px++) {
            int v = (ram[(ca + uint32_t(px >> 2)) & 0x7FFFF] >> ((px & 3) * 2)) & 3;
            if (!v) continue;
            int ox = x0 + (cx + px) * xs;
            for (int k = 0; k < xs; k++) if (ox + k >= 0 && ox + k < W) row[ox + k] = cursorPal[v - 1];
        }
    }
    for (int k = 0; k < ys; k++) {
        int y = y0 + dl * ys + k;
        if (y >= 0 && y < H) memcpy(fb + y * W, row, sizeof row);
    }
    outY = y0 + (dl + 1) * ys;
}

void Archimedes::endOfDisplay() {
    int lines = vder - vdsr;
    int ys = lines <= 288 ? 2 : 1;
    int y0 = std::max(0, (H - lines * ys) / 2);
    for (int y = 0; y < y0 && y < H; y++) for (int x = 0; x < W; x++) fb[y * W + x] = border;
    for (int y = std::max(outY, 0); y < H; y++) for (int x = 0; x < W; x++) fb[y * W + x] = border;
}

// ------------------------------------------------------------------ sound

void Archimedes::soundTick(int cycles, int16_t* audio, int maxSamples, int& nSamples) {
    if (soundFreq && soundDma) {
        int period = (soundFreq + 2) * 8;                // a byte every (N + 2) µs
        soundSub += cycles;
        while (soundSub >= period) {
            soundSub -= period;
            if (soundFifoPos >= soundFifoLen) {
                // Fetch the next 16 bytes; at the end of the buffer, swap to the next and interrupt.
                for (int i = 0; i < 16; i++) soundFifo[i] = ram[(sCur + uint32_t(i)) & 0x7FFFF];
                soundFifoLen = 16; soundFifoPos = 0;
                sCur += 16;
                if (sCur > sEndCur) {
                    irqB |= IRQB_SOUND; updateIrqs();
                    sCur = sStart; sEndCur = sEnd;
                }
                soundChan = 0;
            }
            int v = ulaw[soundFifo[soundFifoPos++]];
            dacL[soundChan] = v;
            soundChan = (soundChan + 1) & 7;
        }
    }
    int32_t mix = 0;
    for (int c = 0; c < 8; c++) mix += dacL[c];
    mixL += mix * cycles; mixN += cycles;
    sampleAcc += int64_t(cycles) * SAMPLE_RATE;
    while (sampleAcc >= CLOCK) {
        sampleAcc -= CLOCK;
        if (audio && nSamples < maxSamples) {
            int32_t s = mixN ? mixL / mixN / 3 : 0;
            audio[nSamples++] = int16_t(std::clamp(s, -32767, 32767));
        }
        mixL = 0; mixN = 0;
    }
}

// ------------------------------------------------------------------ WD1772

bool Archimedes::setDisk(int d, const uint8_t* data, size_t len, std::string& err) {
    Disk k;
    k.data.assign(data, data + len);
    switch (len) {
        case 819200: k.tracks = 80; k.sides = 2; k.spt = 5; k.size = 1024; k.first = 0; break;    // ADFS D/E
        case 655360: k.tracks = 80; k.sides = 2; k.spt = 16; k.size = 256; k.first = 0; break;    // ADFS L
        case 327680: k.tracks = 80; k.sides = 1; k.spt = 16; k.size = 256; k.first = 0; break;    // ADFS M
        case 163840: k.tracks = 40; k.sides = 1; k.spt = 16; k.size = 256; k.first = 0; break;    // ADFS S
        case 737280: k.tracks = 80; k.sides = 2; k.spt = 9; k.size = 512; k.first = 1; break;     // DOS 720K
        case 368640: k.tracks = 40; k.sides = 2; k.spt = 9; k.size = 512; k.first = 1; break;     // DOS 360K
        case 1638400: k.tracks = 80; k.sides = 2; k.spt = 10; k.size = 1024; k.first = 0; break;  // ADFS F (HD)
        default:
            err = "Unrecognised disk image size";
            return false;
    }
    k.loaded = true;
    disks[d] = std::move(k);
    return true;
}

bool Archimedes::findSector(int track, int sideNo, int sector, uint32_t& offset, int& size) {
    if (drive < 0) return false;
    Disk& k = disks[drive];
    if (!k.loaded || track >= k.tracks || sideNo >= k.sides) return false;
    int s = sector - k.first;
    if (s < 0 || s >= k.spt) return false;
    offset = uint32_t(((track * k.sides + sideNo) * k.spt + s) * k.size);
    size = k.size;
    return offset + uint32_t(size) <= k.data.size();
}

void Archimedes::fdcSetDrq(bool on) {
    fdcDrq = on;
    if (on) fiq |= FIQ_FDRQ; else fiq &= ~FIQ_FDRQ;
    updateIrqs();
}

void Archimedes::fdcSetIntrq(bool on) {
    fdcIntrq = on;
    if (on) fiq |= FIQ_FINTRQ; else fiq &= ~FIQ_FINTRQ;
    updateIrqs();
}

void Archimedes::fdcDone(uint8_t status) {
    fdcBusy = false;
    fdcStatus = uint8_t((status & ~1) | 0x80);           // motor on
    fdcSetDrq(false);
    fdcSetIntrq(true);
    fdcBuf.clear();
}

uint8_t Archimedes::fdcRead(int reg) {
    switch (reg) {
        case 0: {
            fdcSetIntrq(false);
            uint8_t s = fdcStatus;
            if (fdcBusy) s |= 1;
            if (fdcDrq) s |= 2;
            if ((fdcCmd & 0x80) == 0) {                  // type I: track 0 and the index pulse
                s &= ~0x06;
                if (drive >= 0 && headPos[drive] == 0) s |= 4;
                if (drive >= 0 && disks[drive].loaded && totalCycles % REV_CYCLES < REV_CYCLES / 50) s |= 2;   // index pulse
            }
            return s;
        }
        case 1: return fdcTrack;
        case 2: return fdcSector;
        default:
            if (fdcDrq && !fdcWriting) {
                fdcSetDrq(false);
                fdcDelay = 16;
            }
            return fdcData;
    }
}

void Archimedes::fdcWrite(int reg, uint8_t v) {
    switch (reg) {
        case 0: fdcCommand(v); break;
        case 1: if (!fdcBusy) fdcTrack = v; break;
        case 2: if (!fdcBusy) fdcSector = v; break;
        default:
            fdcData = v;
            if (fdcDrq && fdcWriting) {
                fdcSetDrq(false);
                if (fdcPos < fdcBuf.size()) fdcBuf[fdcPos++] = v;
                fdcDelay = 16;
            }
            break;
    }
}

void Archimedes::fdcCommand(uint8_t c) {
    if ((c & 0xF0) == 0xD0) {                            // force interrupt
        fdcBusy = false;
        fdcSetDrq(false);
        fdcBuf.clear();
        fdcStatus = 0x80;
        if (c & 0x0F) fdcSetIntrq(true);
        else fdcSetIntrq(false);
        return;
    }
    if (fdcBusy) return;
    fdcCmd = c;
    fdcSetIntrq(false);
    fdcSetDrq(false);
    fdcBusy = true;
    fdcWriting = false;
    fdcStatus = 0x80;
    fdcDelay = 2000;
    int d = drive >= 0 ? drive : 0;
    if (!(c & 0x80)) {                                   // type I: restore, seek, step
        int target = headPos[d];
        if ((c & 0xF0) == 0x00) { target = 0; fdcTrack = 0; }
        else if ((c & 0xF0) == 0x10) { target = headPos[d] + (fdcData - fdcTrack); fdcTrack = fdcData; }
        else {
            if ((c & 0xE0) == 0x40) fdcDir = 1;
            else if ((c & 0xE0) == 0x60) fdcDir = -1;
            target = headPos[d] + fdcDir;
            if (c & 0x10) fdcTrack = uint8_t(fdcTrack + fdcDir);
        }
        headPos[d] = std::clamp(target, 0, 83);
        fdcDelay = 3000 + 200 * std::abs(target - headPos[d]);
        return;
    }
    // Type II and III set up their transfer when the delay runs out (see fdcTick).
    if ((c & 0xF0) == 0xC0 && disks[d].loaded) {
        // Read address waits for the next ID field to come round (ADFS times a revolution with it).
        int spt = disks[d].spt;
        uint32_t pos = uint32_t(totalCycles % REV_CYCLES);
        int k = int(uint64_t(pos) * uint64_t(spt) / REV_CYCLES) + 1;
        uint32_t at = uint32_t(uint64_t(k) * REV_CYCLES / uint64_t(spt));
        fdcAddrSector = k % spt;
        fdcDelay = int(at - pos) + 200;
    }
}

void Archimedes::fdcTick(int cycles) {
    if (!fdcBusy) return;
    if (fdcDrq) return;                                  // waiting for the processor
    if ((fdcDelay -= cycles) > 0) return;
    int d = drive >= 0 ? drive : 0;
    bool present = drive >= 0 && disks[d].loaded;
    uint8_t c = fdcCmd;
    if (!(c & 0x80)) {                                   // type I finished
        uint8_t s = 0x20;                                // spin-up done
        if (headPos[d] == 0) s |= 4;
        if ((c & 4) && present && headPos[d] != fdcTrack) s |= 0x10;
        fdcDone(s);
        return;
    }
    if (fdcBuf.empty() && fdcPos == 0 && !fdcWriting) {
        // Start of a type II/III command.
        switch (c & 0xF0) {
            case 0x80: case 0x90: case 0xA0: case 0xB0: {    // read / write sector
                uint32_t off; int size;
                if (!present || !findSector(headPos[d], side, fdcSector, off, size) || fdcTrack != headPos[d]) { fdcDone(0x10); return; }
                if ((c & 0xE0) == 0xA0) {
                    fdcWriting = true;
                    fdcWriteOffset = off;
                    fdcBuf.assign(size_t(size), 0);
                    fdcPos = 0;
                    fdcSetDrq(true);
                    return;
                }
                fdcBuf.assign(disks[d].data.begin() + off, disks[d].data.begin() + off + size);
                fdcPos = 0;
                break;
            }
            case 0xC0: {                                 // read address: the next sector's ID
                if (!present) { fdcDone(0x10); return; }
                Disk& k = disks[d];
                int n = k.size == 128 ? 0 : k.size == 256 ? 1 : k.size == 512 ? 2 : 3;
                int r = k.first + fdcAddrSector;
                fdcBuf = {uint8_t(headPos[d]), uint8_t(side), uint8_t(r), uint8_t(n), 0, 0};
                fdcSector = uint8_t(headPos[d]);
                fdcPos = 0;
                break;
            }
            case 0xF0: {                                 // write track (format): take the data, keep the image
                if (!present) { fdcDone(0x10); return; }
                fdcWriting = true;
                fdcBuf.assign(6250, 0);
                fdcPos = 0;
                fdcWriteOffset = 0xFFFFFFFF;
                fdcSetDrq(true);
                return;
            }
            default: fdcDone(0x10); return;                 // read track: not supported
        }
    }
    if (fdcWriting) {
        if (fdcPos < fdcBuf.size()) { fdcSetDrq(true); return; }
        if (fdcWriteOffset != 0xFFFFFFFF) {
            std::copy(fdcBuf.begin(), fdcBuf.end(), disks[d].data.begin() + fdcWriteOffset);
            disks[d].modified = true;
        }
        fdcWriting = false;
        fdcPos = 0;
        if ((c & 0xF0) == 0xB0) { fdcSector++; fdcBuf.clear(); fdcDelay = 200; return; }
        fdcDone(0);
        return;
    }
    if (fdcPos < fdcBuf.size()) {
        fdcData = fdcBuf[fdcPos++];
        fdcSetDrq(true);
        return;
    }
    // All bytes delivered.
    if ((c & 0xF0) == 0x90) { fdcSector++; fdcBuf.clear(); fdcPos = 0; fdcDelay = 200; return; }
    fdcPos = 0;
    fdcDone(0);
}

// ------------------------------------------------------------------ HD63463 (ST506) hard disc controller

namespace {
constexpr uint8_t HS_BUSY = 0x80, HS_PARAMREJECT = 0x40, HS_COMEND = 0x20, HS_SEEKEND = 0x10, HS_ABNEND = 0x04;
constexpr uint8_t HE_TOV = 0x58, HE_IPH = 0x3C, HE_NSC = 0x24, HE_NRY = 0x20;
constexpr int HD_CMD_DELAY = 2000, HD_SECTOR_DELAY = 400;
constexpr uint8_t IRQB_HDC = 0x08;
}

void Archimedes::hdcIrq() {
    // Command ends (unless masked by OM1) and data requests both interrupt (IL3).
    if ((hdcStatus & ~hdcOm1 & 0x38) || hdcDrq) irqB |= IRQB_HDC; else irqB &= ~IRQB_HDC;
    updateIrqs();
}

void Archimedes::hdcEndCommand() {
    // The result: two status bytes, then the parameters moved up.
    for (int c = 9; c >= 0; c--) hdcBuf[c + 2] = hdcBuf[c];
    hdcBuf[0] = hdcBuf[1] = 0;
    hdcRp = hdcWp = 0;
    hdcStatus = uint8_t((hdcStatus | HS_COMEND | HS_PARAMREJECT) & ~HS_BUSY);
    hdcDrq = false;
    hdcIrq();
}

void Archimedes::hdcError(uint8_t err) {
    hdcStatus = HS_ABNEND | HS_COMEND;
    hdcDrq = false;
    hdcSsb = err;
    hdcIrq();
    for (int c = 9; c >= 0; c--) hdcBuf[c + 2] = hdcBuf[c];
    hdcBuf[0] = 0; hdcBuf[1] = err;
    hdcRp = hdcWp = 0;
}

size_t Archimedes::hdcOffset() const {
    return ((size_t(hdcCyl) * size_t(hdcNh + 1) + size_t(hdcHead)) * size_t(hdcNs + 1) + size_t(hdcSect)) * 256;
}

bool Archimedes::hdcCheck() {
    if (hdcCyl > hdcNc) { hdcError(HE_NSC); return false; }
    if (hdcHead > hdcNh) { hdcError(HE_IPH); return false; }
    if (hdcSect > hdcNs || hdcOffset() + 256 > hd.size()) { hdcError(HE_TOV); return false; }
    return true;
}

void Archimedes::hdcAdvance() {
    if (++hdcSect > hdcNs) { hdcSect = 0; hdcHead++; }
    hdcParams();
}

void Archimedes::hdcParams() {
    hdcBuf[2] = uint8_t(hdcCyl >> 8); hdcBuf[3] = uint8_t(hdcCyl);
    hdcBuf[4] = uint8_t(hdcHead); hdcBuf[5] = uint8_t(hdcSect);
    hdcBuf[6] = uint8_t(hdcLen >> 8); hdcBuf[7] = uint8_t(hdcLen);
}

void Archimedes::hdcWrite(uint32_t reg, uint16_t v) {
    switch (reg) {
        case 0x00: {                                         // a new command
            uint8_t cmd = uint8_t(v);
            if ((hdcStatus & HS_BUSY) && cmd != 0xF0) return;
            hdcDrq = false;
            if (cmd != 0xF0) hdcStatus = HS_PARAMREJECT;
            hdcWp = hdcRp = 0;
            hdcCmd = cmd;
            if (cmd != 0x08 && cmd != 0xF0) hdcSsb = 0;
            bool needsDrive = cmd == 0x28 || cmd == 0x40 || cmd == 0x48 || cmd == 0x87 || cmd == 0xA3 || cmd == 0xC0 || cmd == 0xC8;
            if (needsDrive && (hdcBuf[0] != 1 || hd.empty())) { hdcError(HE_NRY); return; }
            switch (cmd) {
                case 0x08: hdcStatus = 0; hdcIrq(); return;                       // recall
                case 0x10: case 0x18: hdcStatus &= ~HS_PARAMREJECT; return;      // polling on/off
                case 0x28:                                                        // check drive
                    hdcStatus = 0;
                    hdcBuf[0] = 0; hdcBuf[1] = 0; hdcBuf[2] = 1; hdcBuf[3] = 0;
                    hdcBuf[4] = hdcTrack ? 0xC0 : 0xE0; hdcBuf[5] = 0;
                    return;
                case 0x40: case 0x48: case 0x87:                                  // read, check, write
                    hdcCyl = hdcBuf[2] << 8 | hdcBuf[3];
                    hdcHead = hdcBuf[4];
                    hdcSect = hdcBuf[5];
                    hdcLen = hdcBuf[6] << 8 | hdcBuf[7];
                    if (!hdcCheck()) return;
                    hdcDelay = HD_CMD_DELAY;
                    hdcStatus |= HS_BUSY;
                    hdcFirst = cmd == 0x87;
                    return;
                case 0xA3:                                                        // write format
                    hdcCyl = hdcTrack;
                    hdcHead = hdcBuf[1];
                    hdcSect = 0;
                    hdcLen = hdcBuf[2] << 8 | hdcBuf[3];
                    if (!hdcCheck()) return;
                    hdcDelay = HD_CMD_DELAY;
                    hdcStatus |= HS_BUSY;
                    hdcFirst = true;
                    return;
                case 0xC0:                                                        // seek
                    hdcTrack = hdcBuf[3] | hdcBuf[2] << 8;
                    hdcBuf[0] = hdcBuf[1] = hdcBuf[2] = 0; hdcBuf[3] = hdcCul;
                    hdcStatus |= HS_COMEND | HS_SEEKEND;
                    hdcIrq();
                    return;
                case 0xC8:                                                        // recalibrate
                    hdcTrack = 0;
                    hdcStatus |= HS_SEEKEND;
                    hdcBuf[0] = hdcBuf[1] = hdcBuf[2] = 0; hdcBuf[3] = hdcCul;
                    return;
                case 0xE8:                                                        // specify
                    hdcStatus = HS_PARAMREJECT;
                    hdcOm1 = hdcBuf[1];
                    hdcCul = hdcBuf[3];
                    if (hdcCul & 2) {
                        hdcNc = hdcBuf[5] | (hdcBuf[4] & 3) << 8;
                        hdcNh = hdcBuf[6];
                        hdcNs = hdcBuf[7];
                    }
                    hdcBuf[0] = hdcBuf[1] = 0;
                    return;
                case 0xF0:                                                        // abort
                    hdcStatus = uint8_t((hdcStatus & HS_PARAMREJECT) | HS_COMEND);
                    hdcBuf[0] = 0; hdcBuf[1] = 4;
                    hdcIrq();
                    return;
                default: return;
            }
        }
        case 0x04:                                           // parameters, two bytes at a time
            if (hdcWp < 16) {
                hdcBuf[hdcWp] = uint8_t(v >> 8);
                hdcBuf[hdcWp + 1] = uint8_t(v);
                hdcWp += 2;
                if (hdcWp >= 16) hdcStatus |= HS_PARAMREJECT;
            }
            return;
        case 0x28: case 0x2C:                                // data to the disc
            if (hdcRp >= 16 && hdcRp < 272) {
                hdcBuf[hdcRp++] = uint8_t(v);                // little-endian on the disc
                hdcBuf[hdcRp++] = uint8_t(v >> 8);
                if (hdcRp == 272) { hdcDrq = false; hdcIrq(); hdcDelay = HD_SECTOR_DELAY; }
            } else if (hdcRp > 16) {
                hdcDrq = false; hdcIrq();
            }
            return;
        default: return;
    }
}

uint16_t Archimedes::hdcRead(uint32_t reg) {
    switch (reg) {
        case 0x08: case 0x0C:                                // data from the disc
            if (hdcRp >= 16 && hdcRp < 272) {
                uint16_t v = uint16_t(hdcBuf[hdcRp] | hdcBuf[hdcRp + 1] << 8);
                hdcRp += 2;
                if (hdcRp == 272) { hdcDrq = false; hdcIrq(); hdcDelay = HD_SECTOR_DELAY; }
                return v;
            }
            if (hdcRp > 16) { hdcDrq = false; hdcIrq(); }
            return 0;
        case 0x20: return uint16_t(hdcStatus << 8);
        case 0x24:
            if (hdcRp < 16) {
                uint16_t v = uint16_t(hdcBuf[hdcRp] << 8 | hdcBuf[hdcRp + 1]);
                hdcRp += 2;
                return v;
            }
            return 0xFF;
        default: return 0xFFFF;
    }
}

void Archimedes::hdcTick(int cycles) {
    if ((hdcDelay -= cycles) > 0) return;
    hdcDelay = 0;
    switch (hdcCmd) {
        case 0x40:                                           // read: the next sector into the buffer
            if (!hdcLen) { hdcEndCommand(); return; }
            if (!hdcCheck()) return;
            memcpy(hdcBuf + 16, hd.data() + hdcOffset(), 256);
            hdcLen--;
            hdcRp = 16;
            hdcDrq = true;
            hdcIrq();
            hdcAdvance();
            return;
        case 0x48:                                           // check: just step through
            if (!hdcLen) { hdcEndCommand(); return; }
            if (!hdcCheck()) return;
            hdcLen--;
            hdcAdvance();
            hdcDelay = HD_SECTOR_DELAY;
            return;
        case 0x87: case 0xA3:                                // write / format: take a sector of data
            if (hdcFirst) { hdcFirst = false; hdcRp = 16; hdcDrq = true; hdcIrq(); return; }
            if (hdcCmd == 0x87) {
                if (!hdcCheck()) return;
                size_t at = hdcOffset();
                memcpy(hd.data() + at, hdcBuf + 16, 256);
                hdChunkDirty[at >> 16] = 1;
                hdDirty = true;
                if (--hdcLen) {
                    if (++hdcSect > hdcNs) { hdcSect = 0; hdcHead++; }
                    if (!hdcCheck()) return;
                    hdcRp = 16; hdcDrq = true; hdcIrq();
                    hdcParams();
                    return;
                }
            } else {
                // The format data covers up to 64 sectors (4 bytes of ID each): blank them.
                for (int c = 0; c < 256 && hdcLen; c += 4) {
                    if (!hdcCheck()) return;
                    size_t at = hdcOffset();
                    memset(hd.data() + at, 0, 256);
                    hdChunkDirty[at >> 16] = 1;
                    hdDirty = true;
                    hdcLen--;
                    if (++hdcSect > hdcNs) { hdcSect = 0; hdcHead++; }
                }
                if (hdcLen) { hdcRp = 16; hdcDrq = true; hdcIrq(); return; }
            }
            hdcEndCommand();
            return;
        default: return;
    }
}

void Archimedes::setHardDisc(const uint8_t* data, size_t len) {
    hd.assign(data, data + len);
    hdChunkDirty.assign((len + 0xFFFF) >> 16, 0);
    hdDirty = false;
}

int Archimedes::attachHardDiskFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> d;
    if (n >= 4096) { d.resize(size_t(n)); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
    fclose(f);
    if (d.empty()) return 1;
    setHardDisc(d.data(), d.size());
    reset();
    return 0;
}

int Archimedes::flushHardDiskFile(const std::string& path) {
    if (!hdDirty || hd.empty()) return 0;
    FILE* f = fopen(path.c_str(), "r+b");
    bool whole = false;
    if (f) { fseek(f, 0, SEEK_END); whole = size_t(ftell(f)) != hd.size(); }
    else { f = fopen(path.c_str(), "wb"); whole = true; if (!f) return 1; }
    bool ok = true;
    for (size_t c = 0; c < hdChunkDirty.size(); c++) {
        if (!whole && !hdChunkDirty[c]) continue;
        size_t at = c << 16, n = std::min<size_t>(0x10000, hd.size() - at);
        if (fseek(f, long(at), SEEK_SET) != 0 || fwrite(hd.data() + at, 1, n, f) != n) { ok = false; break; }
        hdChunkDirty[c] = 0;
    }
    if (fclose(f) != 0) ok = false;
    if (ok) hdDirty = false;
    return ok ? 0 : 1;
}

// ------------------------------------------------------------------ a new hard disc

namespace {
uint8_t zoneCheck(const uint8_t* z, int size) {
    // FileCore's zone check: the zone's words summed from the top with carries, folded to a byte.
    uint32_t v0 = 0, v1 = 0, v2 = 0, v3 = 0;
    for (int i = size - 4; i; i -= 4) {
        v0 += z[i] + (v3 >> 8); v3 &= 0xFF;
        v1 += z[i + 1] + (v0 >> 8); v0 &= 0xFF;
        v2 += z[i + 2] + (v1 >> 8); v1 &= 0xFF;
        v3 += z[i + 3] + (v2 >> 8); v2 &= 0xFF;
    }
    v0 += v3 >> 8;
    v1 += z[1] + (v0 >> 8);
    v2 += z[2] + (v1 >> 8);
    v3 += z[3] + (v2 >> 8);
    return uint8_t(v0 ^ v1 ^ v2 ^ v3);
}

uint8_t dirCheck(const uint8_t* r) {
    auto ror13 = [](uint32_t v) { return (v >> 13) | (v << 19); };
    auto w = [&](int i) { return uint32_t(r[i] | r[i + 1] << 8 | r[i + 2] << 16 | r[i + 3] << 24); };
    uint32_t dc = 0;
    int last = 5 - 26, i = 0;
    do {
        last += 26;
        do { dc = w(i) ^ ror13(dc); i += 4; } while (i < (last & ~3));
    } while (r[last] != 0);
    while (i < last) dc = r[i++] ^ ror13(dc);
    for (int k = 2008; k < 2044; k += 4) dc = w(k) ^ ror13(dc);
    return uint8_t((dc ^ (dc >> 8) ^ (dc >> 16) ^ (dc >> 24)) & 0xFF);
}

void putBits(uint8_t* z, int at, uint32_t v, int n) {
    for (int k = 0; k < n; k++) {
        if (v & (1u << k)) z[(at + k) >> 3] |= uint8_t(1 << ((at + k) & 7));
        else z[(at + k) >> 3] &= uint8_t(~(1 << ((at + k) & 7)));
    }
}

// A fragment: the id, zeros, and a 1 in its last bit.
void putFragment(uint8_t* z, int at, uint32_t id, int len, int idlen) {
    putBits(z, at, id, idlen);
    for (int k = idlen; k < len; k++) putBits(z, at + k, k == len - 1 ? 1 : 0, 1);
}
}

std::vector<uint8_t> Archimedes::makeHardDisc(int megabytes, const std::string& name) {
    // ST506 geometry: 256-byte sectors, 32 to a track, 8 heads (64K a cylinder).
    const int secSize = 256, spt = 32, heads = 8;
    int cylinders = std::clamp(megabytes * 16, 64, 1024);
    size_t physical = size_t(cylinders) * heads * spt * secSize;
    std::vector<uint8_t> d(physical, 0);
    // E format (new map): bytes per map bit grow with the disc so the map stays small.
    int log2bpmb = 8;
    while ((physical >> log2bpmb) > 160000) log2bpmb++;
    const int idlen = 15, zoneSpare = 32, zoneBits = secSize * 8 - zoneSpare, drBits = 480;
    int nzones = int(((physical >> log2bpmb) + drBits) / size_t(zoneBits));
    size_t discSize = (size_t(nzones) * zoneBits - drBits) << log2bpmb;      // whole zones: no partial last zone
    int mapZone = nzones / 2;
    size_t mapBit = size_t(mapZone) * zoneBits - (nzones > 1 ? drBits : 0);
    size_t mapAddr = mapBit << log2bpmb;
    // Object 2 holds the two map copies and the root directory (2K) after them.
    size_t obj2Bytes = size_t(2 * nzones) * secSize + 2048;
    int obj2Bits = std::max(int((obj2Bytes + (size_t(1) << log2bpmb) - 1) >> log2bpmb), idlen + 1);
    // The boot block (C00-DFF) is marked as used (object 1) at the start of zone 0.
    int bootBits = std::max(int((0xE00 + (1 << log2bpmb) - 1) >> log2bpmb), idlen + 1);
    uint32_t rootAddr = 2u << 8 | uint32_t(2 * nzones + 1);

    uint8_t dr[60] = {};
    dr[0] = 8; dr[1] = spt; dr[2] = heads; dr[3] = 0; dr[4] = idlen; dr[5] = uint8_t(log2bpmb);
    dr[6] = 0; dr[7] = 0; dr[8] = 0; dr[9] = uint8_t(nzones);
    dr[10] = uint8_t(zoneSpare); dr[11] = uint8_t(zoneSpare >> 8);
    for (int k = 0; k < 4; k++) { dr[12 + k] = uint8_t(rootAddr >> (8 * k)); dr[16 + k] = uint8_t(discSize >> (8 * k)); }
    uint32_t id = uint32_t(time(nullptr));
    dr[20] = uint8_t(id); dr[21] = uint8_t(id >> 8);
    for (int k = 0; k < 10; k++) dr[22 + k] = k < int(name.size()) ? uint8_t(name[size_t(k)]) : ' ';

    // The map: one sector a zone.
    std::vector<uint8_t> map(size_t(nzones) * secSize, 0);
    for (int zn = 0; zn < nzones; zn++) {
        uint8_t* z = map.data() + size_t(zn) * secSize;
        int start = 32 + (zn == 0 ? drBits : 0), end = 32 + zoneBits;
        if (zn == 0) memcpy(z + 4, dr, 60);
        int p = start;
        if (zn == 0) { putFragment(z, p, 1, bootBits, idlen); p += bootBits; }
        if (zn == mapZone) { putFragment(z, p, 2, obj2Bits, idlen); p += obj2Bits; }
        if (end - p >= idlen + 1) {
            putFragment(z, p, 0, end - p, idlen);              // the zone's free space, one piece
            uint32_t link = uint32_t(p - 8) | 0x8000;
            z[1] = uint8_t(link); z[2] = uint8_t(link >> 8);
        } else {
            z[1] = 0; z[2] = 0x80;
        }
        z[3] = zn == nzones - 1 ? 0xFF : 0x00;                   // cross checks XOR to FF
        z[0] = zoneCheck(z, secSize);
    }
    memcpy(d.data() + mapAddr, map.data(), map.size());
    memcpy(d.data() + mapAddr + map.size(), map.data(), map.size());

    // The root directory ("Nick" format, empty).
    uint8_t* r = d.data() + mapAddr + 2 * map.size();
    r[0] = 0; memcpy(r + 1, "Nick", 4);
    r[2010] = uint8_t(rootAddr); r[2011] = uint8_t(rootAddr >> 8); r[2012] = uint8_t(rootAddr >> 16);
    std::string t = name.substr(0, 9) + "\r";
    memcpy(r + 2013, t.data(), t.size());
    memcpy(r + 2032, t.data(), std::min<size_t>(t.size(), 10));
    r[2042] = 0; memcpy(r + 2043, "Nick", 4);
    r[2047] = dirCheck(r);

    // The boot block: an empty defect list, the disc record, a checksum.
    uint8_t* b = d.data() + 0xC00;
    b[3] = 0x20;                                                 // end of the defect list
    memcpy(b + 0x1C0, dr, 60);
    uint32_t sum = 0;
    for (int i = 510; i >= 0; i--) sum = (sum & 0xFF) + (sum >> 8) + b[i];
    b[511] = uint8_t(sum);
    return d;
}

// ------------------------------------------------------------------ main loop

int Archimedes::stepOne(int16_t* audio, int maxSamples, int& nSamples) {
    int c = cpu.step();
    totalCycles += uint64_t(c);
    iocTick(c);
    if (serial.enabled) { acia.tick(c); serialIrq(); }
    if (econetStation && (econetSub += c) >= 64) {         // 16 cycles at 2 MHz
        econetSub -= 64;
        adlc.tick(16);
        Econet::net().tick(16);
        econetIrq();
    }
    if (fdcBusy) fdcTick(c);
    if (hdcDelay > 0) hdcTick(c);
    soundTick(c, audio, maxSamples, nSamples);
    lineCycles += c;
    int cpl = cyclesPerLine();
    while (lineCycles >= cpl) {
        lineCycles -= cpl;
        if (line >= vdsr && line < vder) renderLine(line - vdsr);
        line++;
        if (line == vdsr) flyback = false;
        if (line == vder) {
            flyback = true;
            irqA |= IRQA_VFLY; updateIrqs();
            vCur = vInit;
            endOfDisplay();
        }
        if (line >= vcr) line = 0;
    }
    if (kbState == KB_IDLE) kbPoll();
    return c;
}

int Archimedes::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    int nSamples = 0;
    int budget = CLOCK / 50;
    while (budget > 0) budget -= stepOne(audio, maxSamples, nSamples);
    frames++;
    if (pixels) memcpy(pixels, fb, sizeof fb);
    return nSamples;
}

// ------------------------------------------------------------------ media and state

bool Archimedes::load(const uint8_t* data, size_t len, const std::string& ext, bool, std::string& err) {
    if (ext == "adf" || ext == "adl" || ext == "img" || ext == "ima" || ext == "ssd" || ext == "dsd") {
        return setDisk(0, data, len, err);
    }
    if (ext == "hdf" || ext == "hdd") {
        if (len < 0xE00) { err = "That hard disc image is too small"; return false; }
        if (data[0xDC0] == 9) {
            err = "That's an IDE hard disc image (512-byte sectors): this A3000 has an ST506 disc with 256-byte sectors";
            return false;
        }
        setHardDisc(data, len);
        reset();
        return true;
    }
    err = "The Archimedes takes ADF and ADL floppy images and HDF hard disc images";
    return false;
}

std::vector<uint8_t> Archimedes::diskImage() { return disks[0].loaded ? disks[0].data : std::vector<uint8_t>(); }
void Archimedes::diskEject() { disks[0] = Disk(); }

int Archimedes::getOption(int id) const {
    switch (id) {
        case OPT_DISK_LOADED: return disks[0].loaded;
        case OPT_DISK_MODIFIED: return disks[0].modified;
        case OPT_DRIVE_BUSY: return fdcBusy;
        case OPT_ECONET: return econetStation;
        default: return 0;
    }
}

std::string Archimedes::debugInfo() {
    char b[256];
    snprintf(b, sizeof b, "PC=%08X mode=%d psr=%08X R13=%08X R14=%08X irqA=%02X/%02X irqB=%02X/%02X fiq=%02X/%02X kb=%d line=%d",
             cpu.pc, cpu.mode(), cpu.psr, cpu.r[13], cpu.r[14], irqA, maskA, irqB, maskB, fiq, maskF, int(kbState), line);
    return b;
}

namespace {
template <class T> void put(StateWriter& w, const T& v) { w.bytes(reinterpret_cast<const uint8_t*>(&v), sizeof v); }
template <class T> void get(StateReader& r, T& v) { r.bytes(reinterpret_cast<uint8_t*>(&v), sizeof v); }
}

std::vector<uint8_t> Archimedes::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_ARCHIMEDES);
    put(w, cpu.r); put(w, cpu.pc); put(w, cpu.psr); put(w, cpu.usrBank); put(w, cpu.fiqBank); put(w, cpu.irqBank); put(w, cpu.svcBank);
    w.bytes(ram.data(), ram.size());
    put(w, latchRom); put(w, pageSize); put(w, videoDma); put(w, soundDma); put(w, osMode);
    put(w, vInit); put(w, vStart); put(w, vEnd); put(w, vCur); put(w, cInit); put(w, sStart); put(w, sEnd); put(w, sCur); put(w, sEndCur);
    put(w, pages); put(w, ppl);
    put(w, iocCtrl); put(w, irqA); put(w, irqB); put(w, fiq); put(w, maskA); put(w, maskB); put(w, maskF); put(w, kartTx); put(w, kartRx);
    put(w, timerLatch); put(w, timerOut); put(w, timerCount); put(w, timerSub); put(w, flyback);
    put(w, kbState); put(w, kbScanKeys); put(w, kbScanMouse); put(w, kbSecond); put(w, toHostDelay); put(w, toKbDelay); put(w, pendingToKb);
    w.u32(uint32_t(toHost.size())); for (auto b : toHost) w.u8(b);
    put(w, cmos); put(w, sclOut); put(w, sdaOut); put(w, sdaSlave); put(w, i2cState); put(w, i2cBits); put(w, i2cByte); put(w, i2cAddr); put(w, i2cRead); put(w, i2cNack); put(w, i2cPurpose);
    put(w, palette); put(w, border); put(w, cursorPal); put(w, palRaw);
    put(w, hcr); put(w, hdsr); put(w, hder); put(w, hcsr); put(w, vcr); put(w, vdsr); put(w, vder); put(w, vcsr); put(w, vcer); put(w, hRaw);
    put(w, bpp); put(w, pixClock); put(w, interlace); put(w, soundFreq); put(w, stereo); put(w, line); put(w, lineCycles);
    put(w, soundSub); put(w, soundChan); put(w, dacL); put(w, soundFifo); put(w, soundFifoLen); put(w, soundFifoPos);
    put(w, latchA); put(w, latchB); put(w, drive); put(w, side); put(w, fdcStatus); put(w, fdcTrack); put(w, fdcSector); put(w, fdcData); put(w, fdcCmd);
    put(w, headPos); put(w, fdcDir); put(w, totalCycles);
    for (auto& k : disks) {
        w.u32(k.loaded ? uint32_t(k.data.size()) : 0);
        if (k.loaded) w.bytes(k.data.data(), k.data.size());
        w.u8(k.modified);
    }
    put(w, hdcBuf); put(w, hdcRp); put(w, hdcWp); put(w, hdcStatus); put(w, hdcSsb); put(w, hdcCmd); put(w, hdcOm1); put(w, hdcCul);
    put(w, hdcDrq); put(w, hdcFirst); put(w, hdcCyl); put(w, hdcHead); put(w, hdcSect); put(w, hdcLen); put(w, hdcTrack);
    put(w, hdcNc); put(w, hdcNh); put(w, hdcNs); put(w, hdcDelay);
    return w.v;
}

bool Archimedes::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_ARCHIMEDES) return false;
    get(r, cpu.r); get(r, cpu.pc); get(r, cpu.psr); get(r, cpu.usrBank); get(r, cpu.fiqBank); get(r, cpu.irqBank); get(r, cpu.svcBank);
    r.bytes(ram.data(), ram.size());
    get(r, latchRom); get(r, pageSize); get(r, videoDma); get(r, soundDma); get(r, osMode);
    get(r, vInit); get(r, vStart); get(r, vEnd); get(r, vCur); get(r, cInit); get(r, sStart); get(r, sEnd); get(r, sCur); get(r, sEndCur);
    get(r, pages); get(r, ppl);
    get(r, iocCtrl); get(r, irqA); get(r, irqB); get(r, fiq); get(r, maskA); get(r, maskB); get(r, maskF); get(r, kartTx); get(r, kartRx);
    get(r, timerLatch); get(r, timerOut); get(r, timerCount); get(r, timerSub); get(r, flyback);
    get(r, kbState); get(r, kbScanKeys); get(r, kbScanMouse); get(r, kbSecond); get(r, toHostDelay); get(r, toKbDelay); get(r, pendingToKb);
    toHost.clear();
    for (uint32_t n = r.u32(); n-- && r.ok;) toHost.push_back(r.u8());
    get(r, cmos); get(r, sclOut); get(r, sdaOut); get(r, sdaSlave); get(r, i2cState); get(r, i2cBits); get(r, i2cByte); get(r, i2cAddr); get(r, i2cRead); get(r, i2cNack); get(r, i2cPurpose);
    get(r, palette); get(r, border); get(r, cursorPal); get(r, palRaw);
    get(r, hcr); get(r, hdsr); get(r, hder); get(r, hcsr); get(r, vcr); get(r, vdsr); get(r, vder); get(r, vcsr); get(r, vcer); get(r, hRaw);
    get(r, bpp); get(r, pixClock); get(r, interlace); get(r, soundFreq); get(r, stereo); get(r, line); get(r, lineCycles);
    get(r, soundSub); get(r, soundChan); get(r, dacL); get(r, soundFifo); get(r, soundFifoLen); get(r, soundFifoPos);
    get(r, latchA); get(r, latchB); get(r, drive); get(r, side); get(r, fdcStatus); get(r, fdcTrack); get(r, fdcSector); get(r, fdcData); get(r, fdcCmd);
    get(r, headPos); get(r, fdcDir); get(r, totalCycles);
    for (int d = 0; d < 2; d++) {
        uint32_t n = r.u32();
        if (!r.ok || r.i + n > r.n) return false;
        disks[d] = Disk();
        if (n) { std::string err; setDisk(d, data + r.i, n, err); }
        r.i += n;
        disks[d].modified = r.u8();
    }
    get(r, hdcBuf); get(r, hdcRp); get(r, hdcWp); get(r, hdcStatus); get(r, hdcSsb); get(r, hdcCmd); get(r, hdcOm1); get(r, hdcCul);
    get(r, hdcDrq); get(r, hdcFirst); get(r, hdcCyl); get(r, hdcHead); get(r, hdcSect); get(r, hdcLen); get(r, hdcTrack);
    get(r, hdcNc); get(r, hdcNh); get(r, hdcNs); get(r, hdcDelay);
    fdcBusy = false; fdcDrq = false; fdcIntrq = false; fdcBuf.clear(); fdcPos = 0; fdcWriting = false;
    kbEvents.clear(); mouseDx = mouseDy = 0;
    updateIrqs();
    return r.ok;
}
