// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "msx.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {

const uint8_t CAS_HEADER[8] = {0x1F, 0xA6, 0xDE, 0xBA, 0xCC, 0x13, 0x7D, 0x74};
constexpr int SAMPLE_RATE = Machine::SAMPLE_RATE;

}  // namespace

Msx::Msx(const uint8_t* roms, size_t len) : cpu(this) {
    bios1.assign(0x8000, 0xFF);
    bios2.assign(0x8000, 0xFF);
    subRom.assign(0x4000, 0xFF);
    if (len >= 0x8000) memcpy(bios1.data(), roms, 0x8000);
    if (len >= 0xC000) diskRom.assign(roms + 0x8000, roms + 0xC000);
    if (len >= 0x14000) memcpy(bios2.data(), roms + 0xC000, 0x8000);
    if (len >= 0x18000) memcpy(subRom.data(), roms + 0x14000, 0x4000);
    if (len >= 0x1C000) rs232Rom.assign(roms + 0x18000, roms + 0x1C000);
    usart.setup(&serial);
    psg.setClock(CLOCK / 2.0, SAMPLE_RATE);
    // MSX2 settings held in the clock's block 2 (the "CMOS"): valid marker,
    // no screen adjust, SCREEN 0 at 39 columns, white on blue, function keys shown.
    static const uint8_t BLOCK2[13] = {0xA, 0, 0, 0, 7, 2, 0xF, 4, 4, 1, 0, 0, 0};
    memcpy(rtcRam[2], BLOCK2, 13);
    rtcRam[1][10] = 1;                                    // 24-hour clock
    powerOn();
}

void Msx::powerOn() {
    std::fill(ram.begin(), ram.end(), 0xFF);
    vdp.tms = model == 1;
    vdp.reset();
    reset();
}

void Msx::reset() {
    usart.reset();
    usart.setBitCycles(double(CLOCK) * 12 / 1843200.0);
    pitCount[0] = pitCount[1] = 12; pitLow[0] = pitLow[1] = pitLow[2] = true; rsIrqMask = 0xFF;
    cpu.reset();
    slotReg = 0; ppiC = 0x50; subSlot = 0;
    for (int i = 0; i < 4; i++) mapReg[i] = uint8_t(3 - i);
    psg.reset();
    for (int i = 0; i < 4; i++) bank[i] = (mapper == MAP_ASCII8 || mapper == MAP_ASCII16) ? (mapper == MAP_ASCII16 ? (i & 1) : 0) : i;
    memset(sccWave, 0, sizeof sccWave); memset(sccFreq, 0, sizeof sccFreq); memset(sccVol, 0, sizeof sccVol); sccEnable = 0;
    fdcCmd = 0; fdcStatus = 0; fdcTrack = 0; fdcSector = 1; fdcIrq = fdcDrq = false; fdcWriting = false;
    headTrack = 0; fdcBuf.clear(); fdcPos = 0;
    lineCycles = 0; line = 0;
    tapePos = 0;
    memset(keys, 0, sizeof keys);
}

void Msx::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) fastDisk = value != 0;
    if (id == OPT_MODEL && (value == 1 || value == 2) && value != model) {
        model = value;
        typeQueue.clear();
        powerOn();
    }
}

int Msx::getOption(int id) const {
    if (id == OPT_TAPE_MODIFIED) return tapeDirty ? 1 : 0;
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return disk.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return diskDirty ? 1 : 0;
        case OPT_DRIVE_BUSY: return motorTimer > 0 ? 1 : 0;
        default: return 0;
    }
}

void Msx::setKey(int key, bool down) {
    if (key >= 0 && key < 11 * 8) keys[key] = down;
}

// ------------------------------------------------------------------ memory

uint8_t Msx::read(uint16_t a) {
    if (model == 2 && a == 0xFFFF && slotOf(a) == 3) return uint8_t(~subSlot);
    switch (slotOf(a)) {
        case 0: return a < 0x8000 ? bios()[a] : 0xFF;
        case 1: return cartRead(a);
        case 2:
            if (diskRomOn && a >= 0x4000 && a < 0x8000) {
                if (a >= 0x7FF8) return fdcRead(a & 7);
                return diskRom[a - 0x4000];
            }
            return 0xFF;
        default:
            if (model == 2 && subOf(a) != 0) return subOf(a) == 1 && a < 0x4000 ? subRom[a] : 0xFF;
            return ramAt(a);
    }
}

void Msx::write(uint16_t a, uint8_t v) {
    switch (slotOf(a)) {
        case 1: cartWrite(a, v); return;
        case 2: if (diskRomOn && a >= 0x7FF8 && a < 0x8000) fdcWrite(a & 7, v); return;
        case 3:
            if (model == 2) {
                if (a == 0xFFFF) { subSlot = v; return; }
                if (subOf(a) != 0) return;
            }
            ramAt(a) = v;
            return;
        default: return;
    }
}

uint8_t Msx::in(uint16_t port) {
    if ((port & 0xFF) == 0x90) return 0xFD;                     // the printer: bit 1 low, not busy
    if (rs232On() && (port & 0xF8) == 0x80) {
        int p = port & 7;
        if (p < 2) return usart.read(p);
        // Status: bit 7 CTS, bit 0 carrier detect (both low = asserted).
        if (p == 2) return uint8_t(serial.carrier ? 0x00 : 0x01);
        if (p >= 4 && p < 7) return uint8_t(pitCount[p - 4]);
        return 0xFF;
    }
    switch (port & 0xFF) {
        case 0x98: return vdp.readData();
        case 0x99: return vdp.readStatus();
        case 0xB5: return model == 2 ? rtcRead() : 0xFF;
        case 0xFC: case 0xFD: case 0xFE: case 0xFF:
            return model == 2 ? uint8_t(mapReg[port & 3] | 0xF8) : 0xFF;
        case 0xA2:
            if (psg.selected() == 14) {
                // Joystick port 1 (active low) unless port B selects port 2; bit 7 is the tape input.
                uint8_t v = 0x7F;
                if (!(psg.regs[15] & 0x40)) {
                    if (joy & JOY_UP) v &= ~0x01;
                    if (joy & JOY_DOWN) v &= ~0x02;
                    if (joy & JOY_LEFT) v &= ~0x04;
                    if (joy & JOY_RIGHT) v &= ~0x08;
                    if (joy & JOY_FIRE) v &= ~0x10;
                }
                return v;
            }
            return psg.read();
        case 0xA8: return slotReg;
        case 0xA9: {
            int row = ppiC & 15;
            uint8_t v = 0xFF;
            if (row < 11) for (int b = 0; b < 8; b++) if (keys[row * 8 + b]) v &= uint8_t(~(1 << b));
            return v;
        }
        case 0xAA: return ppiC;
        default: return 0xFF;
    }
}

void Msx::out(uint16_t port, uint8_t v) {
    // the printer port: 91h the data, 90h bit 0 the strobe (low: the printer takes the byte)
    if ((port & 0xFF) == 0x91) { lptData = v; return; }
    if ((port & 0xFF) == 0x90) { if (!(v & 1) && (lptStrobe & 1)) printer.put(lptData); lptStrobe = v; return; }
    if (rs232On() && (port & 0xF8) == 0x80) {
        int p = port & 7;
        if (p < 2) usart.write(p, v);
        else if (p == 2) rsIrqMask = v;
        else if (p >= 4 && p < 7) {
            // Counters take low byte then high byte; the baud rate is 1.8432 MHz / count.
            int c = p - 4;
            if (pitLow[c]) pitCount[c] = uint16_t((pitCount[c] & 0xFF00) | v);
            else pitCount[c] = uint16_t((pitCount[c] & 0x00FF) | (v << 8));
            pitLow[c] = !pitLow[c];
            if (c == 0 && pitCount[0]) usart.setBitCycles(double(CLOCK) * pitCount[0] / 1843200.0);
        } else if (p == 7) {
            int c = (v >> 6) & 3;
            if (c < 3) pitLow[c] = true;
        }
        return;
    }
    switch (port & 0xFF) {
        case 0x98: vdp.writeData(v); break;
        case 0x99: vdp.writeCtrl(v); break;
        case 0x9A: if (model == 2) vdp.writePalette(v); break;
        case 0x9B: if (model == 2) vdp.writeIndirect(v); break;
        case 0xB4: if (model == 2) rtcReg = v & 15; break;
        case 0xB5: if (model == 2) rtcWrite(v); break;
        case 0xFC: case 0xFD: case 0xFE: case 0xFF: if (model == 2) mapReg[port & 3] = v & 7; break;
        case 0xA0: psg.select(v); break;
        case 0xA1: psg.write(v); break;
        case 0xA8: slotReg = v; break;
        case 0xAA: ppiC = v; break;
        case 0xAB:
            if (!(v & 0x80)) {                         // set or reset one bit of port C
                int b = (v >> 1) & 7;
                if (v & 1) ppiC |= uint8_t(1 << b); else ppiC &= uint8_t(~(1 << b));
            }
            break;
    }
}

// ------------------------------------------------------------------ cartridges

Msx::Mapper Msx::guessMapper(const std::vector<uint8_t>& rom) {
    // Count the bank-switch writes (LD (nnnn),A) that each mapper would use.
    int konami = 0, scc = 0, ascii8 = 0, ascii16 = 0;
    for (size_t i = 0; i + 2 < rom.size(); i++) {
        if (rom[i] != 0x32) continue;
        int a = rom[i + 1] | (rom[i + 2] << 8);
        switch (a) {
            case 0x5000: case 0x9000: case 0xB000: scc++; break;
            case 0x4000: case 0x8000: case 0xA000: konami++; break;
            case 0x6800: case 0x7800: ascii8++; break;
            case 0x6000: konami++; ascii8++; ascii16++; break;
            case 0x7000: scc++; ascii8++; ascii16++; break;
            case 0x77FF: ascii16++; break;
        }
    }
    if (ascii8) ascii8--;                              // ASCII 8 and 16 share writes; lean to 16
    int best = std::max(std::max(konami, scc), std::max(ascii8, ascii16));
    if (best == 0) return MAP_ASCII16;
    if (scc == best) return MAP_KONAMI_SCC;
    if (konami == best) return MAP_KONAMI;
    if (ascii8 == best) return MAP_ASCII8;
    return MAP_ASCII16;
}

const char* Msx::mapperName() const {
    static const char* N[] = {"none", "plain", "Konami", "Konami SCC", "ASCII 8K", "ASCII 16K"};
    return N[mapper];
}

uint8_t Msx::cartRead(uint16_t a) {
    if (cart.empty()) return (rs232On() && a >= 0x4000 && a < 0x8000) ? rs232Rom[a - 0x4000] : 0xFF;
    if (mapper == MAP_PLAIN) {
        long off = long(a) - long(cartBase);
        if (off < 0 || off >= long(cart.size())) {
            // 16K ROMs also appear in the other half of their 32K window.
            if (cart.size() <= 0x4000 && a >= 0x4000 && a < 0xC000) return cart[(a - 0x4000) & (cart.size() - 1)];
            return 0xFF;
        }
        return cart[size_t(off)];
    }
    if (a < 0x4000 || a >= 0xC000) return 0xFF;
    if (sccActive() && a >= 0x9800 && a < 0xA000) return sccRead(a);
    size_t banks = cart.size() / 0x2000;
    size_t b = size_t(bank[(a - 0x4000) >> 13]) % banks;
    return cart[b * 0x2000 + (a & 0x1FFF)];
}

void Msx::cartWrite(uint16_t a, uint8_t v) {
    switch (mapper) {
        case MAP_KONAMI:
            if (a >= 0x6000 && a < 0xC000) bank[(a - 0x4000) >> 13] = v;
            break;
        case MAP_KONAMI_SCC:
            if (a >= 0x9800 && a < 0xA000 && sccActive()) { sccWrite(a, v); break; }
            if ((a & 0x1800) == 0x1000 && a >= 0x4000 && a < 0xC000) bank[(a - 0x4000) >> 13] = v;
            break;
        case MAP_ASCII8:
            if (a >= 0x6000 && a < 0x8000) bank[(a >> 11) & 3] = v;
            break;
        case MAP_ASCII16:
            if (a >= 0x6000 && a < 0x6800) { bank[0] = v * 2; bank[1] = v * 2 + 1; }
            else if (a >= 0x7000 && a < 0x7800) { bank[2] = v * 2; bank[3] = v * 2 + 1; }
            break;
        default: break;
    }
}

// ------------------------------------------------------------------ Konami SCC

uint8_t Msx::sccRead(uint16_t a) {
    int r = a & 0xFF;
    if (r < 0x80) return uint8_t(sccWave[r >> 5][r & 31]);
    if (r < 0xA0) return 0xFF;
    if (r < 0xC0) return uint8_t(sccWave[4][r & 31]);      // channel 5 mirrors channel 4's wave on reads
    return 0xFF;
}

void Msx::sccWrite(uint16_t a, uint8_t v) {
    int r = a & 0xFF;
    if (r < 0x80) {
        sccWave[r >> 5][r & 31] = int8_t(v);
        if ((r >> 5) == 3) sccWave[4][r & 31] = int8_t(v);   // channels 4 and 5 share a wave
        return;
    }
    r &= 0x8F;
    if (r < 0x8A) {
        int ch = (r - 0x80) >> 1;
        if (r & 1) sccFreq[ch] = uint16_t((sccFreq[ch] & 0xFF) | ((v & 0x0F) << 8));
        else sccFreq[ch] = uint16_t((sccFreq[ch] & 0xF00) | v);
    } else if (r < 0x8F) sccVol[r - 0x8A] = v & 15;
    else sccEnable = v & 0x1F;
}

void Msx::sample() {
    double s = (psg.sample() - 0.5) * 40000.0;
    if (mapper == MAP_KONAMI_SCC) {
        int mix = 0;
        for (int c = 0; c < 5; c++) {
            uint32_t p = sccFreq[c];
            if (p < 9 || !(sccEnable & (1 << c))) continue;
            sccPos[c] += uint32_t((uint64_t(CLOCK) << 16) / (uint64_t(p + 1) * SAMPLE_RATE));
            mix += sccWave[c][(sccPos[c] >> 16) & 31] * sccVol[c];
        }
        s += mix * 2.5;
    }
    if (ppiC & 0x80) s += 2500;                        // key click
    dcOut = s - dcIn + dcOut * 0.995;
    dcIn = s;
    if (audioOut && audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, dcOut)));
}

// ------------------------------------------------------------------ RP5C01 clock

uint8_t Msx::rtcRead() {
    if (rtcReg == 13) return uint8_t(rtcMode | 0xF0);
    if (rtcReg > 12) return 0xFF;
    int block = rtcMode & 3;
    if (block != 0) return uint8_t(rtcRam[block][rtcReg] | 0xF0);
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    int yr = (t.tm_year + 1900 - 1980) % 100;
    const int v[13] = {t.tm_sec % 10, t.tm_sec / 10, t.tm_min % 10, t.tm_min / 10, t.tm_hour % 10, t.tm_hour / 10,
                       t.tm_wday, t.tm_mday % 10, t.tm_mday / 10, (t.tm_mon + 1) % 10, (t.tm_mon + 1) / 10,
                       yr % 10, yr / 10};
    return uint8_t(v[rtcReg] | 0xF0);
}

void Msx::rtcWrite(uint8_t v) {
    v &= 15;
    if (rtcReg == 13) { rtcMode = v; return; }
    if (rtcReg > 12) return;
    int block = rtcMode & 3;
    if (block != 0) rtcRam[block][rtcReg] = v;          // setting the time itself is ignored
}

// ------------------------------------------------------------------ disk (WD2793, Philips interface)

long Msx::sectorOffset() const {
    return ((long(headTrack) * diskSides + (diskSides == 2 ? fdcSide : 0)) * 9 + (fdcSector - 1)) * 512;
}

uint8_t Msx::fdcRead(int reg) {
    switch (reg) {
        case 0: {
            fdcIrq = false;
            uint8_t s = fdcStatus;
            if (disk.empty()) s |= 0x80;
            return s;
        }
        case 1: return fdcTrack;
        case 2: return fdcSector;
        case 3:
            if (fdcDrq && !fdcWriting) {
                fdcData = fdcBuf[fdcPos++];
                if (fdcPos >= fdcBuf.size()) {
                    if ((fdcCmd & 0xE0) == 0x80 && (fdcCmd & 0x10) && fdcSector < 9) {
                        // Multiple sectors: carry on with the next one.
                        fdcSector++;
                        long off = sectorOffset();
                        if (off + 512 <= long(disk.size())) { memcpy(fdcBuf.data(), &disk[off], 512); fdcPos = 0; return fdcData; }
                    }
                    fdcDrq = false; fdcIrq = true; fdcStatus = 0;
                }
            }
            return fdcData;
        case 4: return uint8_t(0xFE | fdcSide);
        case 5: return uint8_t(fdcDrive | 0x7C);
        case 7: return uint8_t((fdcIrq ? 0 : 0x40) | (fdcDrq ? 0 : 0x80) | 0x3F);
        default: return 0xFF;
    }
}

void Msx::fdcWrite(int reg, uint8_t v) {
    switch (reg) {
        case 0: {
            motorTimer = 50;
            if ((v & 0xF0) == 0xD0) {                      // force interrupt
                fdcDrq = false; fdcWriting = false;
                fdcStatus = uint8_t((headTrack == 0 ? 4 : 0) | 0x20);
                fdcIrq = (v & 0x0F) != 0;
                return;
            }
            fdcCmd = v;
            fdcIrq = false;
            if (!(v & 0x80)) {
                // Type I: restore, seek, step.
                switch (v >> 5) {
                    case 0: if (v & 0x10) { headTrack = fdcData; fdcTrack = fdcData; } else { headTrack = 0; fdcTrack = 0; } break;
                    case 1: headTrack += stepIn ? 1 : -1; if (v & 0x10) fdcTrack = uint8_t(fdcTrack + (stepIn ? 1 : -1)); break;
                    case 2: stepIn = true; headTrack++; if (v & 0x10) fdcTrack++; break;
                    case 3: stepIn = false; headTrack--; if (v & 0x10) fdcTrack--; break;
                }
                headTrack = std::max(0, std::min(81, headTrack));
                fdcStatus = uint8_t((headTrack == 0 ? 4 : 0) | 0x20);
                if ((v & 4) && fdcTrack != headTrack) fdcStatus |= 0x10;
                fdcIrq = true;
                return;
            }
            long off = sectorOffset();
            bool ok = !disk.empty() && fdcDrive == 0 && fdcSector >= 1 && fdcSector <= 9 && headTrack < 80 &&
                      off + 512 <= long(disk.size()) && fdcTrack == headTrack;
            switch (v >> 4) {
                case 0x8: case 0x9:                         // read sector
                    if (!ok) { fdcStatus = 0x10; fdcIrq = true; return; }
                    fdcBuf.assign(disk.begin() + off, disk.begin() + off + 512);
                    fdcPos = 0; fdcDrq = true; fdcWriting = false; fdcStatus = 0x03;
                    return;
                case 0xA: case 0xB:                         // write sector
                    if (!ok) { fdcStatus = 0x10; fdcIrq = true; return; }
                    fdcBuf.assign(512, 0);
                    fdcPos = 0; fdcDrq = true; fdcWriting = true; fdcStatus = 0x03;
                    return;
                case 0xC:                                   // read address
                    if (disk.empty()) { fdcStatus = 0x10; fdcIrq = true; return; }
                    fdcBuf = {uint8_t(headTrack), fdcSide, 1, 2, 0, 0};
                    fdcPos = 0; fdcDrq = true; fdcWriting = false; fdcStatus = 0x03;
                    fdcSector = uint8_t(headTrack);
                    return;
                case 0xE:                                   // read track: not supported
                    fdcStatus = 0x10; fdcIrq = true;
                    return;
                default:                                    // write track (formatting): take the bytes, keep the data
                    fdcBuf.assign(6250, 0);
                    fdcPos = 0; fdcDrq = true; fdcWriting = true; fdcStatus = 0x03;
                    return;
            }
        }
        case 1: fdcTrack = v; break;
        case 2: fdcSector = v; break;
        case 3:
            fdcData = v;
            if (fdcDrq && fdcWriting) {
                fdcBuf[fdcPos++] = v;
                if (fdcPos >= fdcBuf.size()) {
                    if ((fdcCmd >> 5) == 5) {
                        long off = sectorOffset();
                        if (off + 512 <= long(disk.size()) && memcmp(&disk[off], fdcBuf.data(), 512) != 0) {
                            memcpy(&disk[off], fdcBuf.data(), 512);
                            diskDirty = true;
                        }
                    }
                    fdcDrq = false; fdcWriting = false; fdcIrq = true; fdcStatus = 0;
                }
            }
            break;
        case 4: fdcSide = v & 1; break;
        case 5: fdcDrive = v & 1; if (v & 0x80) motorTimer = 50; break;
    }
}

// ------------------------------------------------------------------ tape

bool Msx::tapeTrap() {
    uint16_t pc = cpu.PC;
    if (pc < 0xE1 || pc > 0xF3 || slotOf(pc) != 0) return false;
    auto ret = [&]() { cpu.PC = uint16_t(read(cpu.SP) | (read(uint16_t(cpu.SP + 1)) << 8)); cpu.SP += 2; };
    switch (pc) {
        case 0xE1: {                                        // TAPION: find the next header
            size_t p = (tapePos + 7) & ~size_t(7);
            bool found = false;
            for (; p + 8 <= tape.size(); p += 8)
                if (memcmp(&tape[p], CAS_HEADER, 8) == 0) { tapePos = p + 8; found = true; break; }
            if (found) cpu.F &= ~1; else cpu.F |= 1;
            ret();
            return true;
        }
        case 0xE4:                                          // TAPIN: one byte
            if (tapePos < tape.size()) { cpu.A = tape[tapePos++]; cpu.F &= ~1; } else cpu.F |= 1;
            ret();
            return true;
        case 0xE7: case 0xF3: cpu.F &= ~1; ret(); return true;   // TAPIOF, STMOTR
        case 0xEA:                                          // TAPOON: a block header, 8-byte aligned
            while (tape.size() & 7) tape.push_back(0);
            tape.insert(tape.end(), CAS_HEADER, CAS_HEADER + 8);
            tapePos = tape.size(); tapeDirty = true;
            cpu.F &= ~1; ret(); return true;
        case 0xED:                                          // TAPOUT: one byte
            tape.push_back(cpu.A); tapePos = tape.size(); tapeDirty = true;
            cpu.F &= ~1; ret(); return true;
        case 0xF0: cpu.F &= ~1; ret(); return true;         // TAPOOF
        default: return false;
    }
}

// ------------------------------------------------------------------ autostart typing

void Msx::typeStep() {
    if (typeQueue.empty()) return;
    if (typeDelay > 0) { typeDelay--; return; }
    // Straight into the BIOS keyboard buffer (FBF0-FC17), between GETPNT and PUTPNT.
    uint16_t put = uint16_t(ramAt(0xF3F8) | (ramAt(0xF3F9) << 8)), get = uint16_t(ramAt(0xF3FA) | (ramAt(0xF3FB) << 8));
    if (put < 0xFBF0 || put > 0xFC17) return;
    for (int n = 0; n < 4 && !typeQueue.empty(); n++) {
        uint16_t next = uint16_t(put + 1 == 0xFC18 ? 0xFBF0 : put + 1);
        if (next == get) break;
        ramAt(put) = uint8_t(typeQueue[0]);
        typeQueue.erase(0, 1);
        put = next;
    }
    ramAt(0xF3F8) = uint8_t(put); ramAt(0xF3F9) = uint8_t(put >> 8);
}

// ------------------------------------------------------------------ frame

int Msx::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    typeStep();
    for (line = 0; line < LINES; line++) {
        while (lineCycles < LINE) {
            if (cpu.PC >= 0xE1 && cpu.PC <= 0xF3 && tapeTrap()) { lineCycles += 20; continue; }
            if ((vdp.irq() || (rs232On() && usart.rxReady())) && cpu.iff1) {
                int t = cpu.interrupt(0xFF);
                if (t) { lineCycles += t; sampleAcc += t * SAMPLE_RATE; }
            }
            int c = cpu.step() + 1;                       // MSX adds a wait state to every M1
            lineCycles += c;
            if (serial.enabled) usart.tick(c);
            sampleAcc += c * SAMPLE_RATE;
            while (sampleAcc >= CLOCK) { sampleAcc -= CLOCK; sample(); }
        }
        lineCycles -= LINE;
        vdp.scanline(line);
    }
    vdp.endFrame();
    if (motorTimer > 0) motorTimer--;
    frames++;
    memcpy(pixels, vdp.fb, sizeof vdp.fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ loading, state

bool Msx::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "cas" || (len >= 8 && memcmp(data, CAS_HEADER, 8) == 0)) {
        tape.assign(data, data + len);
        tapePos = 0;
        tapeDirty = false;
        if (autoStart) {
            // Pick the load command from the first block's type.
            uint8_t t = len > 9 ? data[8] : 0;
            typeQueue = t == 0xD3 ? "CLOAD\rRUN\r" : t == 0xD0 ? "BLOAD\"CAS:\",R\r" : "RUN\"CAS:\"\r";
            typeDelay = 100;
            diskRomOn = false;
            cart.clear(); mapper = MAP_NONE;
            powerOn();
        }
        return true;
    }
    if (ext == "dsk" || ext == "di1" || ext == "di2") {
        if (len != 737280 && len != 368640) { err = "MSX disks are 360K or 720K images"; return false; }
        disk.assign(data, data + len);
        diskSides = len == 737280 ? 2 : 1;
        diskDirty = false;
        if (diskRom.empty()) { err = "The MSX disk ROM is missing"; return false; }
        if (autoStart) {
            diskRomOn = true;
            cart.clear(); mapper = MAP_NONE;
            typeQueue.clear();
            powerOn();
        }
        return true;
    }
    // A cartridge.
    if (len < 0x2000 || len > 0x400000) { err = "Not an MSX cartridge image"; return false; }
    cart.assign(data, data + len);
    size_t p2 = 1;
    while (p2 < cart.size()) p2 <<= 1;
    if (p2 != cart.size() && cart.size() > 0x8000) cart.resize(p2, 0xFF);
    int init = cart.size() >= 4 && cart[0] == 'A' && cart[1] == 'B' ? cart[2] | (cart[3] << 8) : 0x4000;
    if (cart.size() <= 0x4000) { mapper = MAP_PLAIN; cartBase = init >= 0x8000 ? 0x8000 : 0x4000; }
    else if (cart.size() <= 0x8000) { mapper = MAP_PLAIN; cartBase = (cart[0] != 'A' && cart.size() == 0x8000 && cart[0x4000] == 'A' && cart[0x4001] == 'B') ? 0x0000 : 0x4000; }
    else if (cart.size() == 0xC000 && !(cart[0] == 'A' && cart[1] == 'B') && cart[0x4000] == 'A') { mapper = MAP_PLAIN; cartBase = 0x0000; }
    else mapper = guessMapper(cart);
    if (autoStart) {
        diskRomOn = false;
        typeQueue.clear();
        powerOn();
    }
    return true;
}

std::vector<uint8_t> Msx::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(2);
    w.u8(MACHINE_MSX); w.u8(uint8_t(model));
    w.u8(cpu.A); w.u8(cpu.F); w.u16(cpu.BC); w.u16(cpu.DE); w.u16(cpu.HL);
    w.u8(cpu.A_); w.u8(cpu.F_); w.u16(cpu.BC_); w.u16(cpu.DE_); w.u16(cpu.HL_);
    w.u16(cpu.IX); w.u16(cpu.IY); w.u16(cpu.SP); w.u16(cpu.PC); w.u16(cpu.WZ);
    w.u8(cpu.I); w.u8(cpu.R); w.u8(cpu.iff1); w.u8(cpu.iff2); w.u8(cpu.halted); w.u8(cpu.im);
    w.bytes(ram.data(), model == 2 ? 0x20000 : 0x10000);
    vdp.save(w);
    w.bytes(mapReg, 4); w.u8(subSlot); w.u8(rtcReg); w.u8(rtcMode);
    for (auto& b : rtcRam) w.bytes(b, 13);
    w.u8(slotReg); w.u8(ppiC);
    w.u8(psg.selected()); w.bytes(psg.regs, 16);
    for (int b : bank) w.u16(uint16_t(b));
    w.bytes(reinterpret_cast<const uint8_t*>(sccWave), sizeof sccWave);
    for (auto f : sccFreq) w.u16(f);
    w.bytes(sccVol, sizeof sccVol); w.u8(sccEnable);
    w.u8(diskRomOn); w.u8(uint8_t(headTrack)); w.u8(fdcTrack); w.u8(fdcSector); w.u8(fdcSide);
    w.u32(uint32_t(tapePos));
    return w.v;
}

bool Msx::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 2) return false;
    if (r.u8() != MACHINE_MSX) return false;
    int m = r.u8();
    if (m != 1 && m != 2) return false;
    if (m != model) { model = m; vdp.tms = model == 1; vdp.reset(); }
    cpu.A = r.u8(); cpu.F = r.u8(); cpu.BC = r.u16(); cpu.DE = r.u16(); cpu.HL = r.u16();
    cpu.A_ = r.u8(); cpu.F_ = r.u8(); cpu.BC_ = r.u16(); cpu.DE_ = r.u16(); cpu.HL_ = r.u16();
    cpu.IX = r.u16(); cpu.IY = r.u16(); cpu.SP = r.u16(); cpu.PC = r.u16(); cpu.WZ = r.u16();
    cpu.I = r.u8(); cpu.R = r.u8(); cpu.iff1 = r.u8(); cpu.iff2 = r.u8(); cpu.halted = r.u8(); cpu.im = r.u8();
    r.bytes(ram.data(), model == 2 ? 0x20000 : 0x10000);
    vdp.load(r);
    r.bytes(mapReg, 4); subSlot = r.u8(); rtcReg = r.u8(); rtcMode = r.u8();
    for (auto& b : rtcRam) r.bytes(b, 13);
    slotReg = r.u8(); ppiC = r.u8();
    psg.select(r.u8()); uint8_t regs[16]; r.bytes(regs, 16);
    for (int i = 0; i < 16; i++) psg.writeReg(i, regs[i]);
    for (int& b : bank) b = r.u16();
    r.bytes(reinterpret_cast<uint8_t*>(sccWave), sizeof sccWave);
    for (auto& f : sccFreq) f = r.u16();
    r.bytes(sccVol, sizeof sccVol); sccEnable = r.u8();
    diskRomOn = r.u8(); headTrack = r.u8(); fdcTrack = r.u8(); fdcSector = r.u8(); fdcSide = r.u8();
    tapePos = r.u32();
    fdcDrq = false; fdcIrq = false; fdcWriting = false;
    memset(keys, 0, sizeof keys);
    typeQueue.clear();
    return r.ok;
}
