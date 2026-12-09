// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ti99.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <zlib.h>

namespace {
constexpr int SET_SIZE = 0x2000 + 0x6000 + 0x2000;     // ROM, GROM, DSR
constexpr int SOUND_CLOCK = 3579545;
}

Ti99::Ti99(const uint8_t* roms, size_t len) : cpu(this) {
    romAll.assign(2 * SET_SIZE, 0);
    // roms: the 99/4A set, then (optionally) the 99/4 set
    if (len >= size_t(SET_SIZE)) memcpy(romAll.data(), roms, SET_SIZE);
    if (len >= size_t(2 * SET_SIZE)) memcpy(romAll.data() + SET_SIZE, roms + SET_SIZE, SET_SIZE);
    if (len >= size_t(2 * SET_SIZE) + 0x1000) rsDsr.assign(roms + 2 * SET_SIZE, roms + 2 * SET_SIZE + 0x1000);
    exp32k.assign(0x8000, 0);
    powerOn();
}

void Ti99::powerOn() {
    const uint8_t* set = romAll.data() + (model == MODEL_99_4 ? SET_SIZE : 0);
    rom = set; grom = set + 0x2000; dsr = set + 0x8000;
    memset(scratch, 0, sizeof scratch);
    std::fill(exp32k.begin(), exp32k.end(), 0);
    vdp.tms = true;
    vdp.noBitmap = model == MODEL_99_4;
    vdp.reset();
    snd.reset();
    gromAddr = 0; gromBuf = 0; gromLow = false;
    cartBank = 0;
    if (!cartRam.empty()) std::fill(cartRam.begin(), cartRam.end(), 0);
    clockMode = false; intMask = 0; clockReg = 0; decrementer = 0; clockRead = 0; timerInt = false; timerFrac = 0;
    pOut = 0xFFFF; pDir = 0;
    dsrOn = false; rsDsrOn = false; uart = Tms9902(); waitEnable = false; motorCycles = 0; driveSel = 0; side = 0;
    fdc = Fdc();
    fdc.status = 0x04;
    lineCycles = 0;
    cpu.reset();
}

void Ti99::reset() { powerOn(); }

// ------------------------------------------------------------------ memory

uint8_t Ti99::gromByte(uint16_t a) const {
    if (a < 0x6000) {
        // console GROMs: 6K chips in 8K slots; the top 2K reads both halves ORed
        const uint8_t* g = grom + (a & 0xE000);
        uint16_t o = a & 0x1FFF, b = o & 0x7FF;
        switch (o >> 11) {
            case 0: return g[b];
            case 1: return g[b | 0x800];
            case 2: return g[b | 0x1000];
            default: return uint8_t(g[b | 0x800] | g[b | 0x1000]);
        }
    }
    size_t o = size_t(a - 0x6000);
    return o < cartGrom.size() ? cartGrom[o] : 0;
}

uint16_t Ti99::read16(uint16_t a) {
    if (a < 0x2000) return uint16_t(rom[a] << 8 | rom[a + 1]);
    if (a < 0x4000) { wait += 4; return uint16_t(exp32k[a - 0x2000] << 8 | exp32k[a - 0x2000 + 1]); }
    if (a < 0x6000) {
        wait += 4;
        if (!dsrOn) {
            if (rsDsrOn && rsCard() && (a & 0x1FFF) < 0x1000) return uint16_t(rsDsr[a & 0xFFF] << 8 | rsDsr[(a & 0xFFF) + 1]);
            return 0;
        }
        uint16_t o = a & 0x1FFF;
        uint8_t lo = dsr[o + 1];
        if (o >= 0x1FF0 && !(o & 8)) return uint16_t(fdcRead((o >> 1) & 3) << 8 | lo);
        return uint16_t(dsr[o] << 8 | lo);
    }
    if (a < 0x8000) {
        wait += 4;
        if (!cartRam.empty() && a >= 0x7000) { uint16_t o = a & 0xFFF; return uint16_t(cartRam[o] << 8 | cartRam[o + 1]); }
        if (cartRom.empty()) return 0;
        size_t o = size_t(cartBank) * 0x2000 + (a & 0x1FFF);
        return uint16_t(cartRom[o] << 8 | cartRom[o + 1]);
    }
    if (a < 0x8400) { uint8_t o = uint8_t(a); return uint16_t(scratch[o] << 8 | scratch[o + 1]); }
    if (a < 0x8800) return 0;                                       // sound: write only
    if (a < 0x8C00) {                                               // VDP read
        uint8_t v = (a & 2) ? vdp.readStatus() : vdp.readData();
        updateInt();
        return uint16_t(v << 8);
    }
    if (a < 0x9800) return 0;                                       // VDP write, speech
    if (a < 0x9C00) {                                               // GROM read
        wait += 14;
        if (a & 2) {
            uint8_t v = uint8_t(gromAddr >> 8);
            gromAddr = uint16_t((gromAddr & 0xFF) << 8 | (gromAddr & 0xFF));
            gromLow = false;
            return uint16_t(v << 8);
        }
        uint8_t v = gromBuf;
        gromBuf = gromByte(gromAddr);
        gromAddr = uint16_t((gromAddr & 0xE000) | ((gromAddr + 1) & 0x1FFF));
        gromLow = false;
        return uint16_t(v << 8);
    }
    if (a < 0xA000) return 0;
    wait += 4;
    uint16_t o = uint16_t(a - 0xA000 + 0x2000);
    return uint16_t(exp32k[o] << 8 | exp32k[o + 1]);
}

void Ti99::write16(uint16_t a, uint16_t v) {
    uint8_t hi = uint8_t(v >> 8);
    if (a < 0x2000) return;
    if (a < 0x4000) { wait += 4; exp32k[a - 0x2000] = hi; exp32k[a - 0x2000 + 1] = uint8_t(v); return; }
    if (a < 0x6000) {
        wait += 4;
        uint16_t o = a & 0x1FFF;
        if (dsrOn && o >= 0x1FF0 && (o & 8)) fdcWrite((o >> 1) & 3, hi);
        return;
    }
    if (a < 0x8000) {
        wait += 4;
        if (!cartRam.empty() && a >= 0x7000) { uint16_t o = a & 0xFFF; cartRam[o] = hi; cartRam[o + 1] = uint8_t(v); return; }
        int banks = int(cartRom.size() / 0x2000);
        if (banks > 1) {
            int n = (a >> 1) & (banks - 1);
            cartBank = cartInverted ? (banks - 1 - n) : n;
        }
        return;
    }
    if (a < 0x8400) { uint8_t o = uint8_t(a); scratch[o] = hi; scratch[o + 1] = uint8_t(v); return; }
    if (a < 0x8800) { snd.write(hi); return; }
    if (a < 0x8C00) return;
    if (a < 0x9000) {
        if (a & 2) vdp.writeCtrl(hi); else vdp.writeData(hi);
        updateInt();
        return;
    }
    if (a < 0x9C00) return;                                         // speech, GROM read ports
    if (a < 0xA000) {
        wait += 14;
        if (a & 2) {
            gromAddr = uint16_t((gromAddr << 8) | hi);
            gromLow = !gromLow;
            if (!gromLow) {
                gromBuf = gromByte(gromAddr);
                gromAddr = uint16_t((gromAddr & 0xE000) | ((gromAddr + 1) & 0x1FFF));
            }
        }
        return;
    }
    wait += 4;
    uint16_t o = uint16_t(a - 0xA000 + 0x2000);
    exp32k[o] = hi; exp32k[o + 1] = uint8_t(v);
}

uint16_t Ti99::peek16(uint16_t a) {
    a &= 0xFFFE;
    if (a < 0x2000) return uint16_t(rom[a] << 8 | rom[a + 1]);
    if (a >= 0x8000 && a < 0x8400) { uint8_t o = uint8_t(a); return uint16_t(scratch[o] << 8 | scratch[o + 1]); }
    if ((a >= 0x2000 && a < 0x4000)) return uint16_t(exp32k[a - 0x2000] << 8 | exp32k[a - 0x1FFF]);
    if (a >= 0xA000) { uint16_t o = uint16_t(a - 0x8000); return uint16_t(exp32k[o] << 8 | exp32k[o + 1]); }
    if (a >= 0x6000 && a < 0x8000 && !cartRom.empty()) { size_t o = size_t(cartBank) * 0x2000 + (a & 0x1FFF); return uint16_t(cartRom[o] << 8 | cartRom[o + 1]); }
    if (a >= 0x4000 && a < 0x6000 && dsrOn) return uint16_t(dsr[a & 0x1FFF] << 8 | dsr[(a & 0x1FFF) + 1]);
    if (a >= 0x4000 && a < 0x5000 && rsDsrOn && rsCard()) return uint16_t(rsDsr[a & 0xFFF] << 8 | rsDsr[(a & 0xFFF) + 1]);
    return 0;
}

// ------------------------------------------------------------------ CRU: TMS9901 and the disk controller

int Ti99::psiIn(int bit) {
    // the levels of the 9901's input lines (1 = high = inactive)
    switch (bit) {
        case 1: return 1;                                           // INT1: external (nothing raises it)
        case 2: return vdp.irq() ? 0 : 1;                           // INT2: VDP
        case 11: return 1;                                          // cassette in
        case 12: return 1;
        default: break;
    }
    if (bit >= 3 && bit <= 10) {
        int col = keyColumn();
        int joyCol = model == MODEL_99_4 ? 5 : 6;
        uint8_t line = 0;                                           // 1 = pressed
        if (col >= joyCol) {
            if (bit > 7) return 1;
            uint8_t j = col == joyCol ? joy : col == joyCol + 1 ? joy2 : 0;
            if (j & JOY_FIRE) line |= 0x01;
            if (j & JOY_LEFT) line |= 0x02;
            if (j & JOY_RIGHT) line |= 0x04;
            if (j & JOY_DOWN) line |= 0x08;
            if (j & JOY_UP) line |= 0x10;
        } else {
            line = matrix[col];
            if (model == MODEL_99_4A && !p(5)) {                    // P5 low: Alpha Lock on /INT7
                line &= ~0x10;
                if (alphaLock) line |= 0x10;
            }
        }
        return (line >> (bit - 3)) & 1 ? 0 : 1;
    }
    return 1;
}

void Ti99::updateInt() {
    bool pending = false;
    if ((intMask & 0x0004) && vdp.irq()) pending = true;
    if ((intMask & 0x0008) && timerInt) pending = true;
    if (!pending && (intMask & 0xFFF0)) {
        for (int n = 4; n <= 15; n++)
            if ((intMask >> n) & 1 && psiIn(n) == 0) { pending = true; break; }
    }
    cpu.intLevel = pending ? 1 : -1;
}

int Ti99::cruIn(uint16_t bit) {
    if (bit < 0x800) {
        int b = bit & 0x1F;
        if (b == 0) return clockMode;
        if (b >= 16) {
            int n = b - 16;
            if ((pDir >> n) & 1) return (pOut >> n) & 1;
            return 1;
        }
        if (clockMode) {
            if (b == 15) return (intMask & 0x0008) && timerInt ? 0 : 1;
            return (clockRead >> (b - 1)) & 1;
        }
        if (b == 3 && timerInt && clockReg) return 0;
        return psiIn(b);
    }
    if ((bit & 0xFF8) == 0x880) {                                   // disk controller
        switch (bit & 7) {
            case 0: return (fdc.status & 0x20) ? 1 : 0;             // head loaded
            case 1: return (driveSel & 1) && motorCycles > 0;
            case 2: return (driveSel & 2) && motorCycles > 0;
            case 3: return (driveSel & 4) && motorCycles > 0;
            case 4: return motorCycles > 0 ? 0 : 1;
            case 5: return 0;
            case 6: return 1;
            default: return side;
        }
    }
    if (rsCard()) {
        if ((bit & 0xFE0) == 0x9A0) return uartIn(bit & 0x1F);              // TMS9902 at >1340
        if ((bit & 0xFE0) == 0x980) return (bit & 0x1F) == 0 ? rsDsrOn : 0;  // the card's own bits
    }
    return 0;
}

void Ti99::cruOut(uint16_t bit, int v) {
    if (bit < 0x800) {
        int b = bit & 0x1F;
        if (b >= 16) {
            int n = b - 16;
            pDir |= uint16_t(1 << n);
            if (v) pOut |= uint16_t(1 << n); else pOut &= uint16_t(~(1 << n));
            return;
        }
        if (b == 0) {
            if (v && !clockMode) clockRead = decrementer;           // entering clock mode latches the count
            clockMode = v;
            return;
        }
        if (clockMode) {
            if (b == 15) { if (!v) { intMask = 0; pDir = 0; clockReg = 0; } updateInt(); return; }
            if (v) clockReg |= uint16_t(1 << (b - 1)); else clockReg &= uint16_t(~(1 << (b - 1)));
            decrementer = clockReg;
            return;
        }
        if (v) intMask |= uint16_t(1 << b); else intMask &= uint16_t(~(1 << b));
        if (b == 3) timerInt = false;
        updateInt();
        return;
    }
    if (rsCard() && (bit & 0xFE0) == 0x9A0) { uartOut(bit & 0x1F, v); return; }
    if ((bit & 0xFE0) == 0x980) { if ((bit & 0x1F) == 0) rsDsrOn = v; return; }
    if ((bit & 0xFF8) == 0x880) {
        switch (bit & 7) {
            case 0: dsrOn = v; break;
            case 1: if (v) motorCycles = CPU_CLOCK * 4; break;      // the motor monoflop: about 4 seconds
            case 2: waitEnable = v; break;
            case 3: break;
            case 4: case 5: case 6: {
                int m = 1 << ((bit & 7) - 4);
                if (v) driveSel |= m; else driveSel &= ~m;
                break;
            }
            default: side = v; break;
        }
    }
}

// ------------------------------------------------------------------ FD1771 (data bus inverted)

long Ti99::sectorIndex(int trk, int sd, int sec) const {
    if (trk < 0 || trk >= 40 || sec < 0 || sec >= 9 || sd >= diskSides()) return -1;
    long n = sd == 0 ? trk * 9 + sec : 360 + (39 - trk) * 9 + sec;
    return size_t(n + 1) * 256 <= disk.size() ? n : -1;
}

uint8_t Ti99::fdcRead(int reg) {
    uint8_t v;
    switch (reg) {
        case 0: {
            uint8_t s = fdc.status;
            if (!ready()) s |= 0x80;
            if (fdc.mode == 3 && fdc.idx >= 2500) finishWriteTrack();
            v = s;
            break;
        }
        case 1: v = fdc.track; break;
        case 2: v = fdc.sector; break;
        default:
            v = fdc.data;
            if ((fdc.mode == 1 || fdc.mode == 4) && fdc.idx < fdc.len) {
                v = fdc.data = fdc.buf[fdc.idx++];
                if (fdc.idx >= fdc.len) {
                    if (fdc.mode == 1 && (fdc.cmd & 0x10) && fdc.sector < 8) {   // multiple sectors
                        fdc.sector++;
                        long n = sectorIndex(fdc.headTrack, side, fdc.sector);
                        if (n >= 0) { memcpy(fdc.buf, &disk[size_t(n) * 256], 256); fdc.idx = 0; fdc.len = 256; break; }
                    }
                    if (fdc.mode == 4) fdc.sector = fdc.buf[0];
                    fdcEnd(0);
                }
            }
            break;
    }
    return uint8_t(~v);
}

void Ti99::fdcWrite(int reg, uint8_t v) {
    v = uint8_t(~v);
    switch (reg) {
        case 0: fdcCommand(v); break;
        case 1: fdc.track = v; break;
        case 2: fdc.sector = v; break;
        default:
            fdc.data = v;
            if (fdc.mode == 2 && fdc.idx < fdc.len) {
                fdc.buf[fdc.idx++] = v;
                if (fdc.idx >= fdc.len) {
                    long n = sectorIndex(fdc.headTrack, side, fdc.sector);
                    if (n >= 0) { memcpy(&disk[size_t(n) * 256], fdc.buf, 256); diskDirty = true; }
                    fdcEnd(n >= 0 ? 0 : 0x10);
                }
            } else if (fdc.mode == 3 && fdc.idx < int(sizeof fdc.buf)) {
                fdc.buf[fdc.idx++] = v;
                if (fdc.idx >= 3125) finishWriteTrack();
            }
            break;
    }
}

void Ti99::fdcEnd(uint8_t status) {
    fdc.mode = 0;
    fdc.status = uint8_t(status | 0x20);
    fdc.intrq = true;
}

void Ti99::fdcCommand(uint8_t c) {
    fdc.cmd = c;
    fdc.intrq = false;
    if ((c & 0xF0) == 0xD0) {                               // force interrupt
        fdc.mode = 0;
        fdc.status = uint8_t((fdc.headTrack == 0 ? 0x04 : 0) | 0x20);
        return;
    }
    if (!(c & 0x80)) {                                      // type I: restore, seek, step
        int t = fdc.headTrack;
        switch (c >> 4) {
            case 0: t = 0; fdc.track = 0; break;
            case 1: t = fdc.data; fdc.track = fdc.data; break;
            case 2: case 3: t += fdc.stepDir; break;
            case 4: case 5: fdc.stepDir = 1; t++; break;
            default: fdc.stepDir = -1; t--; break;
        }
        if (t < 0) t = 0;
        if (t > 79) t = 79;
        if ((c >> 4) >= 2 && (c & 0x10)) fdc.track = uint8_t(t);
        fdc.headTrack = t;
        uint8_t s = 0x20;
        if (t == 0) s |= 0x04;
        if ((c & 4) && fdc.track != t) s |= 0x10;           // verify
        fdc.mode = 0;
        fdc.status = s;
        fdc.intrq = true;
        return;
    }
    if (!ready()) { fdc.mode = 0; fdc.status = 0x80; fdc.intrq = true; return; }
    switch (c >> 5) {
        case 4: {                                           // read sector
            long n = fdc.track == fdc.headTrack ? sectorIndex(fdc.headTrack, side, fdc.sector) : -1;
            if (n < 0) { fdcEnd(0x10); return; }
            memcpy(fdc.buf, &disk[size_t(n) * 256], 256);
            fdc.idx = 0; fdc.len = 256; fdc.mode = 1;
            fdc.status = 0x03;
            return;
        }
        case 5: {                                           // write sector
            long n = fdc.track == fdc.headTrack ? sectorIndex(fdc.headTrack, side, fdc.sector) : -1;
            if (n < 0) { fdcEnd(0x10); return; }
            fdc.idx = 0; fdc.len = 256; fdc.mode = 2;
            fdc.status = 0x03;
            return;
        }
        case 6:                                             // read address
            fdc.buf[0] = uint8_t(fdc.headTrack); fdc.buf[1] = uint8_t(side);
            fdc.buf[2] = uint8_t(fdc.idSector); fdc.buf[3] = 1; fdc.buf[4] = 0; fdc.buf[5] = 0;
            fdc.idSector = (fdc.idSector + 1) % 9;
            fdc.idx = 0; fdc.len = 6; fdc.mode = 4;
            fdc.status = 0x03;
            return;
        default:
            if ((c & 0xF0) == 0xF0) {                       // write track (format)
                fdc.idx = 0; fdc.mode = 3;
                fdc.status = 0x03;
            } else {                                        // read track: not supported
                fdcEnd(0x10);
            }
            return;
    }
}

// Pick the sectors out of the formatted track the DSR wrote.
void Ti99::finishWriteTrack() {
    int n = fdc.idx;
    int sec = -1;
    for (int i = 0; i < n; i++) {
        uint8_t b = fdc.buf[i];
        if (b == 0xFE && i + 4 < n) { sec = fdc.buf[i + 3]; i += 4; continue; }
        if (b >= 0xF8 && b <= 0xFB && sec >= 0 && i + 256 < n) {
            long s = sectorIndex(fdc.headTrack, side, sec);
            if (s >= 0) { memcpy(&disk[size_t(s) * 256], &fdc.buf[i + 1], 256); diskDirty = true; }
            i += 256;
            sec = -1;
        }
    }
    fdcEnd(0);
}

std::vector<uint8_t> Ti99::makeDisk(bool doubleSided, const std::string& name) {
    int sectors = doubleSided ? 720 : 360;
    std::vector<uint8_t> d(size_t(sectors) * 256, 0);
    std::string nm = name.substr(0, 10);
    for (size_t i = 0; i < 10; i++) d[i] = i < nm.size() ? uint8_t(toupper(nm[i])) : ' ';
    d[0x0A] = uint8_t(sectors >> 8); d[0x0B] = uint8_t(sectors);
    d[0x0C] = 9;
    d[0x0D] = 'D'; d[0x0E] = 'S'; d[0x0F] = 'K';
    d[0x10] = ' ';
    d[0x11] = 40; d[0x12] = uint8_t(doubleSided ? 2 : 1); d[0x13] = 1;
    // allocation bitmap: sectors 0 and 1 used; bits past the end set
    d[0x38] = 0x03;
    for (int i = sectors / 8; i < 0xEC - 0x38; i++) d[0x38 + size_t(i)] = 0xFF;
    return d;
}

// ------------------------------------------------------------------ cartridges

void Ti99::clearCart() {
    cartRom.clear(); cartGrom.clear(); cartRam.clear();
    cartBank = 0; cartInverted = false;
    cartHasRom = cartHasRom2 = cartHasGrom = false;
}

void Ti99::addCartPart(int kind, const uint8_t* d, size_t n) {
    if (kind == 2) {
        if (cartHasGrom) clearCart();
        cartGrom.assign(d, d + std::min<size_t>(n, 0xA000));
        cartHasGrom = true;
        return;
    }
    if (kind == 1) {                                        // the second bank (a "D" file)
        if (cartHasRom2) clearCart();
        if (cartRom.size() < 0x2000) cartRom.resize(0x2000, 0);
        cartRom.resize(0x2000);
        cartRom.insert(cartRom.end(), d, d + std::min<size_t>(n, 0x2000));
        cartRom.resize(0x4000, 0);
        cartHasRom2 = true;
        return;
    }
    if (cartHasRom) clearCart();
    std::vector<uint8_t> second;
    if (cartHasRom2 && cartRom.size() >= 0x4000) second.assign(cartRom.begin() + 0x2000, cartRom.begin() + 0x4000);
    size_t banks = 1;
    while (banks * 0x2000 < n) banks <<= 1;
    if (n <= 0x2000) banks = 1;
    cartRom.assign(banks * 0x2000, 0);
    memcpy(cartRom.data(), d, n);
    if (banks == 1 && !second.empty()) cartRom.insert(cartRom.end(), second.begin(), second.end());
    cartInverted = kind == 4;
    cartHasRom = true;
}

namespace {

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24); }

struct ZipEntry { std::string name; std::vector<uint8_t> data; };

bool unzip(const uint8_t* d, size_t len, std::vector<ZipEntry>& out) {
    // find the end of central directory
    if (len < 22) return false;
    size_t e = len - 22;
    while (e > 0 && le32(d + e) != 0x06054B50) e--;
    if (le32(d + e) != 0x06054B50) return false;
    size_t n = le16(d + e + 10), cd = le32(d + e + 16);
    for (size_t i = 0; i < n && cd + 46 <= len; i++) {
        if (le32(d + cd) != 0x02014B50) return false;
        int method = le16(d + cd + 10);
        size_t csize = le32(d + cd + 20), usize = le32(d + cd + 24);
        size_t nl = le16(d + cd + 28), xl = le16(d + cd + 30), cl = le16(d + cd + 32);
        size_t lh = le32(d + cd + 42);
        ZipEntry z;
        z.name.assign(reinterpret_cast<const char*>(d + cd + 46), nl);
        cd += 46 + nl + xl + cl;
        if (lh + 30 > len || le32(d + lh) != 0x04034B50) continue;
        size_t off = lh + 30 + le16(d + lh + 26) + le16(d + lh + 28);
        if (off + csize > len || usize > (16u << 20)) continue;
        if (method == 0) z.data.assign(d + off, d + off + csize);
        else if (method == 8) {
            z.data.resize(usize);
            z_stream zs{};
            zs.next_in = const_cast<Bytef*>(d + off); zs.avail_in = uInt(csize);
            zs.next_out = z.data.data(); zs.avail_out = uInt(usize);
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) continue;
            inflate(&zs, Z_FINISH);
            z.data.resize(zs.total_out);
            inflateEnd(&zs);
        } else continue;
        out.push_back(std::move(z));
    }
    return true;
}

std::string lower(std::string s) { for (auto& c : s) c = char(tolower(c)); return s; }

std::string attr(const std::string& tag, const char* name) {
    std::string key = std::string(name) + "=\"";
    size_t p = tag.find(key);
    if (p == std::string::npos) return "";
    p += key.size();
    size_t q = tag.find('"', p);
    return q == std::string::npos ? "" : tag.substr(p, q - p);
}

} // namespace

// The kind of a cartridge file from its name: C/D/G (TI's), 3/8 (banked), 9 (banked, inverted).
static int kindFromName(const std::string& nm) {
    std::string n = lower(nm);
    size_t slash = n.find_last_of('/');
    if (slash != std::string::npos) n = n.substr(slash + 1);
    size_t dot = n.find_last_of('.');
    std::string base = dot == std::string::npos ? n : n.substr(0, dot);
    std::string ext = dot == std::string::npos ? "" : n.substr(dot + 1);
    if (ext != "bin" && ext != "rom" && ext != "grm" && ext != "c" && ext != "g" && ext != "d") return -1;
    if (ext == "grm" || ext == "g") return 2;
    if (ext == "d") return 1;
    char last = base.empty() ? 0 : base.back();
    switch (last) {
        case 'g': return 2;
        case 'd': return 1;
        case '3': case '8': return 3;
        case '9': return 4;
        default: return 0;
    }
}

bool Ti99::loadZip(const uint8_t* data, size_t len, std::string& err) {
    std::vector<ZipEntry> files;
    if (!unzip(data, len, files) || files.empty()) { err = "Can't read this cartridge archive"; return false; }
    clearCart();
    const ZipEntry* layout = nullptr;
    for (auto& f : files) if (lower(f.name) == "layout.xml") layout = &f;
    auto find = [&](const std::string& nm) -> const ZipEntry* {
        for (auto& f : files) if (lower(f.name) == lower(nm)) return &f;
        return nullptr;
    };
    if (layout) {
        // MAME .rpk: <pcb type="..."> <rom id="x" file="y"/> <socket id="rom_socket" uses="x"/>
        std::string x(layout->data.begin(), layout->data.end());
        std::string pcbType;
        std::vector<std::pair<std::string, std::string>> roms;      // id -> file
        size_t p = 0;
        while ((p = x.find('<', p)) != std::string::npos) {
            size_t q = x.find('>', p);
            if (q == std::string::npos) break;
            std::string tag = x.substr(p, q - p + 1);
            if (tag.compare(0, 4, "<pcb") == 0) pcbType = attr(tag, "type");
            else if (tag.compare(0, 4, "<rom") == 0 || tag.compare(0, 4, "<ram") == 0) roms.push_back({attr(tag, "id"), attr(tag, "file")});
            else if (tag.compare(0, 7, "<socket") == 0) {
                std::string id = attr(tag, "id"), uses = attr(tag, "uses"), file;
                for (auto& r : roms) if (r.first == uses) file = r.second;
                const ZipEntry* f = file.empty() ? nullptr : find(file);
                if (f) {
                    int kind = id == "grom_socket" ? 2 : id == "rom2_socket" ? 1 : id == "rom_socket" ? 0 : -1;
                    if (kind == 0 && pcbType == "paged379i") kind = 4;
                    else if (kind == 0 && (pcbType == "paged378" || pcbType == "paged377")) kind = 3;
                    if (kind >= 0) addCartPart(kind, f->data.data(), f->data.size());
                }
            }
            p = q + 1;
        }
        if (pcbType == "minimem") cartRam.assign(0x1000, 0);
    } else {
        // loose files: TI's C/D/G naming, or 8/9 for banked ROMs
        for (int pass = 0; pass < 3; pass++)
            for (auto& f : files) {
                int k = kindFromName(f.name);
                if (k < 0) continue;
                bool want = pass == 0 ? (k == 0 || k == 3 || k == 4) : pass == 1 ? k == 1 : k == 2;
                if (want) addCartPart(k, f.data.data(), f.data.size());
            }
    }
    if (!cartHasRom && !cartHasRom2 && !cartHasGrom) {
        // perhaps a disk in a zip
        for (auto& f : files) {
            std::string n = lower(f.name);
            if (n.size() > 4 && n.substr(n.size() - 4) == ".dsk" && f.data.size() >= 92160) {
                disk = f.data; diskDirty = false;
                return true;
            }
        }
        err = "No TI-99 cartridge in this archive";
        return false;
    }
    return true;
}

bool Ti99::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    std::string e = lower(ext);
    if (e == "dsk" || e == "tidisk" || e == "v9t9") {
        if (len < 92160 || len % 256) { err = "Not a TI-99 disk image (a V9T9 sector dump of 90K, 180K or 360K)"; return false; }
        disk.assign(data, data + len);
        diskDirty = false;
        if (autoStart) powerOn();
        return true;
    }
    if (e == "rpk" || e == "zip") {
        if (!loadZip(data, len, err)) return false;
        powerOn();
        return true;
    }
    // .bin: the frontend adds the part named by the file (binc, bind, bing, bin8, bin9)
    int kind = 0;
    if (e == "bing" || e == "grm") kind = 2;
    else if (e == "bind") kind = 1;
    else if (e == "bin8" || e == "bin3") kind = 3;
    else if (e == "bin9") kind = 4;
    else if (e == "bin" || e == "binc" || e == "rom") kind = 0;
    else { err = "Unsupported TI-99 file"; return false; }
    if (len == 0 || len > 0x200000) { err = "Not a TI-99 cartridge"; return false; }
    addCartPart(kind, data, len);
    if (autoStart) powerOn();
    return true;
}

// ------------------------------------------------------------------ running

void Ti99::setKey(int key, bool down) {
    if (key == KEY_ALPHA_LOCK) { if (down) alphaLock = !alphaLock; return; }
    // Keys named the same on both keyboards (for the controls): ENTER, SPACE, 1.
    if (key >= 65 && key <= 67) key = model == MODEL_99_4 ? (key == 65 ? 0 : key == 66 ? 5 : 7) : (key == 65 ? 2 : key == 66 ? 1 : 44);
    if (key < 0 || key >= 64) return;
    if (down) matrix[key >> 3] |= uint8_t(1 << (key & 7));
    else matrix[key >> 3] &= uint8_t(~(1 << (key & 7)));
}

// ------------------------------------------------------------------ TMS9902

int Ti99::uartIn(int n) const {
    const Tms9902& u = uart;
    switch (n) {
        case 31: return (u.rienb && u.rbrl) || u.xbienb;              // INT
        case 30: return u.ldctrl || u.ldir || u.lrdr || u.lxdr || u.brk;   // FLAG
        case 28: return 1;                                           // CTS
        case 27: return 1;                                           // DSR
        case 26: return u.rts;
        case 23: case 22: return 1;                                  // XSRE, XBRE: sent at once
        case 21: return u.rbrl;
        case 17: return u.xbienb;                                    // XBINT
        case 16: return u.rienb && u.rbrl;                           // RBINT
        case 15: return 1;                                           // RIN idles at mark
        default: return n < 8 ? (u.rbr >> n) & 1 : 0;
    }
}

void Ti99::uartOut(int n, int v) {
    Tms9902& u = uart;
    switch (n) {
        case 31:
            if (v) { u = Tms9902(); }
            return;
        case 21: u.dscenb = v; return;
        case 20: u.timenb = v; return;
        case 19: u.xbienb = v; return;
        case 18: u.rienb = v; u.rbrl = false; return;                // also frees the receive buffer
        case 17: u.brk = v; return;
        case 16: u.rts = v; return;
        case 15: return;
        case 14: u.ldctrl = v; return;
        case 13: u.ldir = v; return;
        case 12: u.lrdr = v; return;
        case 11: u.lxdr = v; return;
        default: break;
    }
    if (n > 10) return;
    auto setBit = [&](auto& r) { if (v) r |= (1 << n); else r &= ~(1 << n); };
    if (u.ldctrl) { if (n < 8) setBit(u.ctrl); if (n == 7) u.ldctrl = false; }
    else if (u.ldir) { if (n < 8) setBit(u.interval); if (n == 7) u.ldir = false; }
    else if (u.lrdr || u.lxdr) {
        if (u.lrdr) setBit(u.rdr);
        if (u.lxdr) setBit(u.xdr);
        if (n == 10) u.lrdr = u.lxdr = false;
    } else if (n < 8) {
        setBit(u.xbr);
        if (n == 7) {                                                // the last bit loads the byte
            int bits = 5 + (u.ctrl & 3);
            serial.send(uint8_t(u.xbr & ((1 << bits) - 1)));
        }
    }
}

// Received bytes at the receive data rate: 3 MHz / 3 (or 4), / 2 x RDR (x 8).
void Ti99::uartTick(int c) {
    Tms9902& u = uart;
    if (u.rxTime > 0) { u.rxTime -= c; return; }
    if (u.rbrl || !serial.pending()) return;
    u.rbr = serial.take();
    u.rbrl = true;
    double fint = 3000000.0 / ((u.ctrl & 0x08) ? 4 : 3);
    int div = (u.rdr & 0x3FF) * ((u.rdr & 0x400) ? 8 : 1);
    double baud = div ? fint / (2.0 * div) : 9600.0;
    u.rxTime = int32_t(CPU_CLOCK * 10.0 / std::max(50.0, baud));
}

void Ti99::step(int c) {
    if (serial.enabled) uartTick(c);
    // 9901 timer: one count every 64 clocks
    timerFrac += c;
    while (timerFrac >= 64) {
        timerFrac -= 64;
        decrementer = uint16_t((decrementer - 1) & 0x3FFF);
        if (!clockMode) clockRead = decrementer;
        if (decrementer == 0) {
            if (clockReg) { timerInt = true; updateInt(); }
            decrementer = clockReg;
        }
    }
    if (motorCycles > 0) motorCycles -= c;
    // sound
    sndFrac += c * (SOUND_CLOCK / 1000);
    int sc = sndFrac / (CPU_CLOCK / 1000);
    sndFrac -= sc * (CPU_CLOCK / 1000);
    snd.run(sc);
    if (audioOut) {
        sampleAcc += long(snd.output()) * c; sampleCount += c;
        sampleFrac += c * SAMPLE_RATE;
        while (sampleFrac >= CPU_CLOCK) {
            sampleFrac -= CPU_CLOCK;
            if (audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32767L, std::min(32767L, sampleCount ? sampleAcc / sampleCount : 0)));
            sampleAcc = 0; sampleCount = 0;
        }
    }
}

void Ti99::runCycles(int n) {
    int done = 0;
    while (done < n) { int c = cpu.step(); step(c); done += c; }
}

int Ti99::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    for (int line = 0; line < LINES; line++) {
        while (lineCycles < CYCLES_PER_LINE) {
            int c = cpu.step();
            step(c);
            lineCycles += c;
        }
        lineCycles -= CYCLES_PER_LINE;
        vdp.scanline(line);
        updateInt();
    }
    vdp.endFrame();
    memcpy(pixels, vdp.fb, sizeof vdp.fb);
    audioOut = nullptr;
    return audioN;
}

void Ti99::setOption(int id, int value) {
    if (id == OPT_MODEL) {
        int m = value == MODEL_99_4 ? MODEL_99_4 : MODEL_99_4A;
        if (m != model) { model = m; powerOn(); }
    }
}

int Ti99::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return !disk.empty();
        case OPT_DISK_MODIFIED: return diskDirty;
        case OPT_DRIVE_BUSY: return motorCycles > 0 && fdc.mode != 0;
        default: return 0;
    }
}

std::vector<uint8_t> Ti99::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_TI99);
    w.u8(uint8_t(model));
    cpu.save(w);
    w.bytes(scratch, sizeof scratch);
    w.bytes(exp32k.data(), exp32k.size());
    vdp.save(w);
    snd.save(w);
    w.u16(gromAddr); w.u8(gromBuf); w.u8(gromLow);
    w.u32(uint32_t(cartBank));
    w.u16(uint16_t(cartRam.size())); if (!cartRam.empty()) w.bytes(cartRam.data(), cartRam.size());
    w.u8(clockMode); w.u16(intMask); w.u16(clockReg); w.u16(decrementer); w.u16(clockRead); w.u8(timerInt);
    w.u16(pOut); w.u16(pDir);
    w.u8(alphaLock);
    w.u8(dsrOn); w.u8(waitEnable); w.u32(uint32_t(motorCycles)); w.u8(uint8_t(driveSel)); w.u8(uint8_t(side));
    w.u8(fdc.status); w.u8(fdc.track); w.u8(fdc.sector); w.u8(fdc.data); w.u8(fdc.cmd);
    w.u8(uint8_t(fdc.headTrack)); w.u8(uint8_t(fdc.stepDir + 1)); w.u8(uint8_t(fdc.mode));
    w.u16(uint16_t(fdc.idx)); w.u16(uint16_t(fdc.len)); w.bytes(fdc.buf, 256);
    w.u32(uint32_t(lineCycles));
    return w.v;
}

bool Ti99::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_TI99) return false;
    int m = r.u8();
    if (m != model) { model = m; powerOn(); }
    cpu.load(r);
    r.bytes(scratch, sizeof scratch);
    r.bytes(exp32k.data(), exp32k.size());
    vdp.load(r);
    snd.load(r);
    gromAddr = r.u16(); gromBuf = r.u8(); gromLow = r.u8();
    cartBank = int(r.u32());
    size_t rs = r.u16();
    if (rs == cartRam.size() && rs) r.bytes(cartRam.data(), rs); else for (size_t i = 0; i < rs; i++) r.u8();
    if (!cartRom.empty()) cartBank %= int(cartRom.size() / 0x2000); else cartBank = 0;
    clockMode = r.u8(); intMask = r.u16(); clockReg = r.u16(); decrementer = r.u16(); clockRead = r.u16(); timerInt = r.u8();
    pOut = r.u16(); pDir = r.u16();
    alphaLock = r.u8();
    dsrOn = r.u8(); waitEnable = r.u8(); motorCycles = int(r.u32()); driveSel = r.u8(); side = r.u8();
    fdc.status = r.u8(); fdc.track = r.u8(); fdc.sector = r.u8(); fdc.data = r.u8(); fdc.cmd = r.u8();
    fdc.headTrack = r.u8(); fdc.stepDir = int(r.u8()) - 1; fdc.mode = r.u8();
    fdc.idx = r.u16(); fdc.len = r.u16(); r.bytes(fdc.buf, 256);
    lineCycles = int(r.u32());
    memset(matrix, 0, sizeof matrix);
    updateInt();
    return r.ok;
}

std::string Ti99::debugInfo() {
    char b[300];
    snprintf(b, sizeof b, "pc=%04X wp=%04X st=%04X grom=%04X mask=%04X clk=%d col=%d bank=%d dsr=%d fdc:st=%02X trk=%d sec=%d mode=%d",
             cpu.pc, cpu.wp, cpu.st, gromAddr, intMask, clockMode, keyColumn(), cartBank, dsrOn, fdc.status, fdc.headTrack, fdc.sector, fdc.mode);
    return b;
}
