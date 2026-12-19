// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pet.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>

// The ROM file: for each of BASIC 1 and BASIC 2, BASIC (8K, $C000), the
// screen editor (2K, $E000), the KERNAL (4K, $F000) and the characters
// (2K); then BASIC 4 (12K, $B000), its 40 and 80 column editors (CRTC,
// 50 Hz, graphics and business keyboards) and KERNAL; then the SuperPET's
// Waterloo 6809 ROMs ($A000-$E7FF, $F000) and its 4K character ROM.
namespace {
constexpr int SET1 = 0x0000, SET2 = 0x4000, SET4 = 0x8000, SETSP = 0xD000, ROM_SIZE = 0x13800;
constexpr uint8_t DONGLE_LEFT[8] = {1 << 5, 1 << 2, 1 << 6, 1 << 7, 1 << 0, 1 << 2, 1 << 4, 1 << 1};
}

Pet::Pet(const uint8_t* roms, size_t len) : cpu(this), cpu9(this) {
    rom.assign(ROM_SIZE, 0xFF);
    memcpy(rom.data(), roms, std::min<size_t>(len, ROM_SIZE));
    cpu.exact = false;
    powerOn();
}

std::vector<uint8_t> Pet::makeDisk(int kind, const std::string& name) {
    return CbmImage::blank(kind == 1 ? CbmImage::D80 : kind == 2 ? CbmImage::D82 : CbmImage::D64, name, "01");
}

void Pet::powerOn() {
    // Power-on RAM: alternating blocks of $FF and $00, as MAME does.
    uint8_t v = 0xFF;
    for (int i = 0; i < 0x8000; i++) { ram[i] = v; if (!(i % 64)) v ^= 0xFF; }
    for (int i = 0; i < 0x800; i++) vram[i] = uint8_t(0x20 + (i & 0x3F));
    expRam.assign(model == MODEL_8096 || model == MODEL_8296 || model == MODEL_SUPERPET ? 0x10000 : 0, 0);
    memset(crtc, 0, sizeof crtc);
    crtcAddr = 0;
    expCtrl = 0;
    spSystem = 0; spBank = 0;
    dongleReset();
    autoPhase = 0;
    reset();
}

void Pet::reset() {
    via.reset();
    pia1.reset(); pia2.reset();
    pia1.ca1 = pia1.cb1 = pia2.ca1 = pia2.cb1 = true;
    expCtrl = 0;
    if (model == MODEL_SUPERPET) {
        spSystem = 0; spBank = 0;
        sp6809 = true;           // the system latch starts at 0: the 6809 runs
        cpu9.reset();
    } else sp6809 = false;
    cpu.reset();
    ie = Ieee();
    drive.reset();
    line = 0; lineCycles = 0; sync = false;
    srPhase = 0;
    tapeRemain = 0;
}

// ---------------------------------------------------------------- memory

uint8_t Pet::read(uint16_t a) { return busRead(a, sp6809); }
void Pet::write(uint16_t a, uint8_t v) { busWrite(a, v, sp6809); }

uint8_t Pet::busRead(uint16_t a, bool m6809) {
    if (model == MODEL_SUPERPET) {
        if (a >= 0x9000 && a < 0xA000) return expRam[((spBank & 15) << 12) | (a & 0xFFF)];
        if (a >= 0xEF00 && a < 0xF000) {
            if (a >= 0xEFE0 && a <= 0xEFE3) return dongleVal;
            if (a >= 0xEFF0 && a <= 0xEFF3) return (a & 3) == 1 ? 0x10 : 0x00;   // ACIA: transmitter empty
            return 0xFF;
        }
        if (m6809) {
            if (a >= 0xA000 && a < 0xE800) return rom[SETSP + (a - 0xA000)];
            if (a >= 0xF000) return rom[SETSP + 0x4800 + (a - 0xF000)];
        }
    }
    if (hasExp() && (expCtrl & 0x80) && a >= 0x8000) {
        uint16_t lowStart = (expCtrl & 0x20) ? 0x9000 : 0x8000;
        bool ioThrough = expCtrl & 0x40;
        if (a >= lowStart && a < 0xC000) return expRam[((expCtrl & 4) ? 0x4000 : 0) + (a - 0x8000)];
        if (a >= 0xC000 && (!ioThrough || a < 0xE800 || a >= 0xF000))
            return expRam[0x8000 + ((expCtrl & 8) ? 0x4000 : 0) + (a - 0xC000)];
    }
    if (a < 0x8000) return (model == MODEL_2001 && a >= 0x2000) ? uint8_t(a >> 8) : ram[a];
    if (a < 0x9000) return vram[a & (cols80() ? 0x7FF : 0x3FF)];
    if (a >= 0xE800 && a < 0xF000) return ioRead(a);
    int b = basicVer();
    if (a >= 0xF000) return rom[(b == 1 ? SET1 : b == 2 ? SET2 : SET4 + 0x1800) + 0x2800 + (a - 0xF000)];
    if (a >= 0xE000) {
        if (b == 4) return rom[SET4 + (cols80() || model == MODEL_SUPERPET ? 0x3800 : 0x3000) + (a - 0xE000)];
        return rom[(b == 1 ? SET1 : SET2) + 0x2000 + (a - 0xE000)];
    }
    if (b == 4 && a >= 0xB000) return rom[SET4 + (a - 0xB000)];
    if (b != 4 && a >= 0xC000) return rom[(b == 1 ? SET1 : SET2) + (a - 0xC000)];
    return uint8_t(a >> 8);      // empty ROM sockets
}

void Pet::busWrite(uint16_t a, uint8_t v, bool m6809) {
    (void)m6809;
    if (model == MODEL_SUPERPET) {
        if (a >= 0x9000 && a < 0xA000) { expRam[((spBank & 15) << 12) | (a & 0xFFF)] = v; return; }
        if (a >= 0xEF00 && a < 0xF000) {
            if (a >= 0xEFE0 && a <= 0xEFE3) dongleWrite(v);
            else if (a >= 0xEFF8 && a <= 0xEFFB) { if (spBank & 0x80) { spSystem = v; spUpdateCpu(); } }
            else if (a >= 0xEFFC) spBank = v;
            return;
        }
    }
    if (hasExp()) {
        if (a == 0xFFF0) {
            if ((expCtrl & 0x80) && !(expCtrl & 2)) expRam[0x8000 + ((expCtrl & 8) ? 0x4000 : 0) + 0x3FF0] = v;
            expCtrl = v;
            return;
        }
        if ((expCtrl & 0x80) && a >= 0x8000) {
            uint16_t lowStart = (expCtrl & 0x20) ? 0x9000 : 0x8000;
            bool ioThrough = expCtrl & 0x40;
            if (a >= lowStart && a < 0xC000) {
                if (!(expCtrl & 1)) expRam[((expCtrl & 4) ? 0x4000 : 0) + (a - 0x8000)] = v;
                return;
            }
            if (a >= 0xC000 && (!ioThrough || a < 0xE800 || a >= 0xF000)) {
                if (!(expCtrl & 2)) expRam[0x8000 + ((expCtrl & 8) ? 0x4000 : 0) + (a - 0xC000)] = v;
                return;
            }
        }
    }
    if (a < 0x8000) { if (model != MODEL_2001 || a < 0x2000) ram[a] = v; return; }
    if (a < 0x9000) { vram[a & (cols80() ? 0x7FF : 0x3FF)] = v; return; }
    if (a >= 0xE800 && a < 0xF000) ioWrite(a, v);
}

// ---------------------------------------------------------------- SuperPET

void Pet::dongleReset() {
    for (int i = 0; i < 8; i++) dongleShift[i] = ((0xD6 | 1) >> i) & 1 ? DONGLE_LEFT[i] : 0;
    dongleVal = 0xD6; donglePrev = 1; dongleWantOdd = 0;
}

void Pet::dongleWrite(uint8_t v) {
    // The 6702 "dongle" the Waterloo languages check. Based on MAME's
    // mos6702.cpp (BSD-3-Clause, Curt Coder): see licenses/NOTICES.txt.
    if ((v & 1) != dongleWantOdd) return;
    if (dongleWantOdd) {
        uint8_t changed = donglePrev ^ v;
        for (int i = 0; i < 8; i++) {
            uint16_t sh = dongleShift[i];
            if ((changed >> i) & 1) sh ^= DONGLE_LEFT[i];
            if (sh & 1) { dongleVal ^= uint8_t(1 << i); sh |= uint16_t(DONGLE_LEFT[i] << 1); }
            dongleShift[i] = uint16_t(sh >> 1);
        }
        donglePrev = v;
    }
    dongleWantOdd ^= 1;
}

void Pet::spUpdateCpu() {
    bool active = !(spSystem & 1);
    if (active == sp6809) return;
    sp6809 = active;
    if (active) cpu9.reset(); else cpu.reset();
}

// ---------------------------------------------------------------- I/O

void Pet::ieeeInputs() {
    ieeeUpdate();
    bool ndac = petNdac() || ie.ndac, nrfd = petNrfd() || ie.nrfd, dav = petDav() || ie.dav, eoi = petEoi() || ie.eoi;
    uint8_t data = uint8_t(petData() | ie.data);
    pia2.inA = uint8_t(~data);
    pia2.setCA1(!petAtn());
    uint8_t diag = model == MODEL_SUPERPET ? ((spSystem & 8) ? 0 : 0x80) : 0x80;
    pia1.inA = uint8_t(0x0F | (tapeDeckPlay || tapePos >= tapePulses.size() ? 0 : 0x10) | 0x20 | (eoi ? 0 : 0x40) | diag);
    int row = pia1.pinsA() & 0x0F;
    uint8_t keys = row < 10 ? keyRows[row] : 0;
    if (shiftLock && row == (business() ? 6 : 8)) keys |= 1;
    pia1.inB = uint8_t(~keys);
    via.inB = uint8_t((ndac ? 0 : 1) | 0x1E | (sync ? 0x20 : 0) | (nrfd ? 0 : 0x40) | (dav ? 0 : 0x80));
    // Joystick on the user port ("Best of the PET Gazette" wiring): right, left, down, up; fire = left + right.
    uint8_t u = 0;
    if (joy & JOY_RIGHT) u |= 1;
    if (joy & JOY_LEFT) u |= 2;
    if (joy & JOY_DOWN) u |= 4;
    if (joy & JOY_UP) u |= 8;
    if (joy & JOY_FIRE) u |= 3;
    via.inA = uint8_t(~u);
}

uint8_t Pet::ioRead(uint16_t a) {
    int o = a & 0xFF;
    ieeeInputs();
    uint8_t d = 0xFF;
    if (o & 0x10) d &= pia1.read(o & 3);
    if (o & 0x20) d &= pia2.read(o & 3);
    if (o & 0x40) d &= via.read(o & 15);
    if (hasCrtc() && (o & 0x80) && (o & 1)) d &= (crtcAddr >= 14 && crtcAddr < 18) ? crtc[crtcAddr] : 0;
    if (!(o & 0xF0)) d = uint8_t(a >> 8);
    updateIrq();
    return d;
}

void Pet::ioWrite(uint16_t a, uint8_t v) {
    int o = a & 0xFF;
    if (o & 0x10) pia1.write(o & 3, v);
    if (o & 0x20) pia2.write(o & 3, v);
    if (o & 0x40) via.write(o & 15, v);
    if (hasCrtc() && (o & 0x80)) {
        if (o & 1) { if (crtcAddr < 18) crtc[crtcAddr] = v; }
        else crtcAddr = v & 31;
    }
    ieeeUpdate();
    updateIrq();
}

void Pet::updateIrq() {
    bool irq = via.irq() || pia1.irq() || pia2.irq();
    cpu.irqLine = irq;
    cpu9.irqLine = irq;
}

// ---------------------------------------------------------------- IEEE-488

// The printer (device 4, always there) and the drive (device 8, while a disk
// is in) answer the computer's handshakes at once: as a listener it
// takes each byte as soon as DAV goes low, as a talker it puts the next byte
// on the bus as soon as the computer is ready for it.
void Pet::ieeeUpdate() {
    bool atn = petAtn();
    if (atn && !ie.atnPrev) {
        ie.accepted = false;
        ie.nobody = false;
        ie.dav = ie.eoi = false; ie.data = 0;
    }
    ie.atnPrev = atn;
    if (atn || ((ie.listening || ie.prnListening) && !ie.talking)) {
        ie.dav = ie.eoi = false; ie.data = 0;
        bool dav = petDav();
        if (dav && !ie.accepted) {
            uint8_t b = petData();
            ie.accepted = true;
            ie.nrfd = true; ie.ndac = false;
            ieeeByte(b, atn);
        } else if (!dav && ie.accepted) {
            ie.accepted = false;
            ie.ndac = true; ie.nrfd = false;
            // Talking or listening to a device that isn't on the bus: let go of
            // it, so that the computer finds no one there (DEVICE NOT PRESENT).
            if (atn && ie.nobody) ie.ndac = false;
        } else if (!ie.accepted) {
            ie.ndac = !(atn && ie.nobody); ie.nrfd = false;
        }
        return;
    }
    if (ie.talking) {
        ie.ndac = ie.nrfd = false;
        if (!ie.dav) {
            // The computer is ready for a byte (NRFD released, NDAC held). A real
            // drive takes a while to put it on the bus: wait a little, so that a
            // computer just letting go of the bus (to send a command) isn't given one.
            if (!petNrfd() && petNdac()) {
                if (ie.readySince < 0) ie.readySince = int64_t(cycles);
                uint8_t b; bool last;
                if (int64_t(cycles) - ie.readySince >= 20 && drive.peek(ie.sa, b, last)) { ie.data = b; ie.eoi = last; ie.dav = true; ie.readySince = -1; }
            } else ie.readySince = -1;
        } else if (!petNdac()) {
            drive.advance(ie.sa);
            ie.dav = false; ie.eoi = false; ie.data = 0;
        }
        return;
    }
    ie.dav = ie.ndac = ie.nrfd = ie.eoi = false; ie.data = 0;
}

void Pet::ieeeByte(uint8_t b, bool atn) {
    if (!atn) {
        if (ie.prnListening) {
            if ((ie.prnSa & 0xF0) != 0xF0) CbmPrinter::put(b, (ie.prnSa & 15) == 7, printer, ie.prnCr);   // not an OPEN's name
            return;
        }
        if (!ie.listening) return;
        if (ie.opening) ie.name.push_back(b);
        else if (ie.sa == 15) ie.cmd.push_back(b);
        else drive.write(ie.sa, b);
        return;
    }
    if (b == 0x3F) {                         // UNLISTEN
        if (ie.listening) {
            if (ie.opening) { drive.open(ie.sa, ie.name); ie.opening = false; ie.name.clear(); }
            else if (ie.sa == 15 && !ie.cmd.empty()) { drive.command(ie.cmd); ie.cmd.clear(); }
        }
        ie.listening = false;
        ie.prnListening = false;
    } else if (b == 0x5F) {                  // UNTALK
        ie.talking = false;
    } else if ((b & 0xE0) == 0x20) {         // LISTEN
        ie.lastMe = drive.disk.loaded() && (b & 0x1F) == drive.device;
        if (ie.lastMe) ie.listening = true;
        ie.prnMe = (b & 0x1F) == 4;
        if (ie.prnMe) { ie.prnListening = true; ie.prnSa = 0; }
        ie.nobody = !ie.lastMe && !ie.prnMe;
    } else if ((b & 0xE0) == 0x40) {         // TALK
        ie.lastMe = drive.disk.loaded() && (b & 0x1F) == drive.device;
        ie.talking = ie.lastMe;
        ie.prnMe = false;
        ie.nobody = !ie.lastMe;
    } else if (b >= 0x60 && ie.prnMe) {      // the printer's secondary address (kept whole: F0-FF is an OPEN's name)
        ie.prnSa = b;
    } else if (b >= 0x60 && ie.lastMe) {     // secondary address
        ie.sa = b & 15;
        switch (b & 0xF0) {
            case 0xE0: drive.close(ie.sa); ie.opening = false; break;
            case 0xF0: ie.opening = true; ie.name.clear(); break;
            default: ie.opening = false; if (ie.sa == 15) ie.cmd.clear(); break;
        }
    }
}

// ---------------------------------------------------------------- keyboard

void Pet::setKey(int key, bool down) {
    if (key == KEY_SHIFT_LOCK) { if (down) shiftLock = !shiftLock; return; }
    if (key >= 100 && key < 114) {
        // Keys named the same on both keyboards (for the controls): RETURN, SPACE, STOP,
        // SHIFT, CRSR down, CRSR right, DEL, HOME, keypad 8 2 4 6 5, RVS.
        static const int graphicsKb[14] = {53, 74, 76, 64, 14, 7, 15, 6, 30, 62, 38, 39, 46, 72};
        static const int businessKb[14] = {28, 66, 76, 48, 44, 5, 39, 68, 4, 63, 47, 31, 23, 64};
        key = (business() ? businessKb : graphicsKb)[key - 100];
    }
    if (key < 0 || key >= 80) return;
    if (down) keyRows[key >> 3] |= uint8_t(1 << (key & 7));
    else keyRows[key >> 3] &= uint8_t(~(1 << (key & 7)));
}

// ---------------------------------------------------------------- video

int Pet::cyclesPerLine() const {
    if (!hasCrtc() || crtc[0] < 20) return 64;
    return crtc[0] + 1;
}

int Pet::frameLines() const {
    if (!hasCrtc() || crtc[4] == 0) return 260;
    int n = (crtc[4] + 1) * ((crtc[9] & 31) + 1) + (crtc[5] & 31);
    return std::clamp(n, 150, 400);
}

bool Pet::syncAt(int ln) const {
    if (!hasCrtc() || crtc[4] == 0) return ln >= 19 && ln < 219;
    int scan = (crtc[9] & 31) + 1;
    int start = crtc[7] * scan, len = (crtc[3] >> 4) ? (crtc[3] >> 4) : 16;
    return ln >= start && ln < start + len;
}

void Pet::render() {
    uint32_t on = model == MODEL_2001 ? 0xFFD8E8FF : 0xFF40FF60, off = 0xFF000000;
    std::fill(fb, fb + W * H, off);
    bool graphic = via.ca2High();
    const uint8_t* chars;
    int charMask;
    if (model == MODEL_SUPERPET) { chars = &rom[SETSP + 0x5800]; charMask = 0xFFF; }
    else { chars = &rom[(model == MODEL_2001 ? SET1 : SET2) + 0x3800]; charMask = 0x7FF; }
    if (!hasCrtc() || crtc[1] == 0 || crtc[6] == 0) {
        shownW = 640; shownH = 200;
        // The old boards blank the picture while CA2 of PIA 1 is low.
        if (!pia1.ca2Out()) return;
        for (int y = 0; y < 200; y++) {
            uint32_t* d = fb + y * W;
            for (int c = 0; c < 40; c++) {
                uint8_t ch = vram[(y >> 3) * 40 + c];
                uint8_t bits = chars[(((graphic ? 1 : 0) << 10) | ((ch & 0x7F) << 3) | (y & 7)) & charMask];
                if (ch & 0x80) bits ^= 0xFF;
                for (int x = 0; x < 8; x++) { uint32_t p = (bits & (0x80 >> x)) ? on : off; d[0] = d[1] = p; d += 2; }
            }
        }
        return;
    }
    int cols = std::min<int>(crtc[1], cols80() ? 40 : 80);
    int rows = crtc[6] & 0x7F, scan = (crtc[9] & 31) + 1;
    int start = ((crtc[12] & 0x3F) << 8) | crtc[13];
    int pxW = cols * (cols80() ? 16 : 8) * (cols80() ? 1 : 2);
    shownW = std::min(W, pxW);
    shownH = std::min(H, rows * scan);
    for (int r = 0; r < rows; r++) {
        int ma = start + r * crtc[1];
        bool normal = ma & 0x1000;
        int charBase = (((ma >> 13) & 1) << 11) | ((graphic ? 1 : 0) << 10);
        for (int l = 0; l < scan; l++) {
            int y = r * scan + l;
            if (y >= H) return;
            uint32_t* d = fb + y * W;
            if (l >= 8) {
                if (!normal) std::fill(d, d + shownW, on);
                continue;
            }
            for (int c = 0; c < cols; c++) {
                int n = cols80() ? 2 : 1;
                for (int k = 0; k < n; k++) {
                    uint8_t ch = cols80() ? vram[(((ma + c) << 1) + k) & 0x7FF] : vram[(ma + c) & 0x3FF];
                    uint8_t bits = chars[(charBase | ((ch & 0x7F) << 3) | l) & charMask];
                    if (ch & 0x80) bits ^= 0xFF;
                    if (!normal) bits ^= 0xFF;
                    if (d + (cols80() ? 8 : 16) > fb + y * W + W) break;
                    for (int x = 0; x < 8; x++) {
                        uint32_t p = (bits & (0x80 >> x)) ? on : off;
                        if (cols80()) *d++ = p; else { d[0] = d[1] = p; d += 2; }
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------- sound

void Pet::sound(int n) {
    bool level;
    if ((via.acr & 0x1C) == 0x10) {
        uint32_t per = 2u * (via.t2LatchLow() + 2u);
        srPhase += uint32_t(n);
        uint32_t bit = (srPhase / per) & 7;
        level = (via.sr >> (7 - bit)) & 1;
    } else if ((via.pcr & 0xC0) == 0xC0) {
        level = via.pcr & 0x20;
    } else level = false;
    levelAcc += level ? n : 0;
    levelN += n;
    sampleDebt += n;
    const double cps = double(CLOCK) / SAMPLE_RATE;
    while (sampleDebt >= cps) {
        sampleDebt -= cps;
        float x = levelN > 0 ? float(levelAcc / levelN) : 0.f;
        levelAcc = 0; levelN = 0;
        float y = x - dcIn + 0.995f * dcOut;
        dcIn = x; dcOut = y;
        if (audioOut && audioN < audioMax) audioOut[audioN++] = int16_t(std::clamp(y * 9000.f, -32000.f, 32000.f));
    }
}

// ---------------------------------------------------------------- saving to tape

void Pet::flushRecording() {
    if (!rec.hasData()) { rec.take(); return; }
    bool first = rec.firstLevel;
    std::vector<uint32_t> p = rec.take();
    if (tapRaw.size() < 20) tapRaw = tapefile::cbmTapHeader("C64-TAPE-RAW", 0);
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

// ---------------------------------------------------------------- timing

void Pet::tick(int n) {
    cycles += uint64_t(n);
    via.tick(n);
    {
        bool mo = motorOn();
        if (mo) rec.edge((via.orb & via.ddrb & 0x08) != 0, int64_t(cycles));
        else if (lastMotorRec) flushRecording();
        lastMotorRec = mo;
    }
    if (tapeDeckPlay && motorOn() && !tapePulses.empty()) {
        tapeRemain -= n;
        while (tapeRemain <= 0) {
            if (tapePos >= tapePulses.size()) { tapeDeckPlay = false; break; }
            tapeRemain += tapePulses[tapePos++];
            pia1.setCA1(false); pia1.setCA1(true);      // one edge per pulse
        }
    }
    sound(n);
    updateIrq();
}

int Pet::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    int lines = frameLines();
    for (line = 0; line < lines; line++) {
        bool s = syncAt(line);
        if (s != sync) { sync = s; pia1.setCB1(s); updateIrq(); }
        int cpl = cyclesPerLine();
        while (lineCycles < cpl) {
            int c = sp6809 ? cpu9.step() : cpu.step();
            if (c <= 0) c = 1;
            tick(c);
            lineCycles += c;
        }
        lineCycles -= cpl;
    }
    render();
    memcpy(pixels, fb, sizeof fb);
    frameCount++;
    autostartStep();
    audioOut = nullptr;
    return audioN;
}

// ---------------------------------------------------------------- loading

void Pet::typeText(const std::string& s) {
    bool b1 = basicVer() == 1;
    uint16_t buf = b1 ? 0x020F : 0x026F, cnt = b1 ? 0x020D : 0x9E;
    int n = std::min<int>(int(s.size()), 10);
    for (int i = 0; i < n; i++) ram[buf + i] = uint8_t(s[i]);
    ram[cnt] = uint8_t(n);
}

bool Pet::screenReady() const {
    static const uint8_t ready[] = {0x12, 0x05, 0x01, 0x04, 0x19, 0x2E};
    int n = cols80() ? 2000 : 1000;
    for (int i = 0; i + 6 <= n; i++) if (memcmp(vram + i, ready, 6) == 0) return true;
    return false;
}

void Pet::injectNow() {
    if (injectPrg.size() < 3) return;
    uint16_t addr = uint16_t(injectPrg[0] | (injectPrg[1] << 8));
    size_t n = injectPrg.size() - 2;
    for (size_t i = 0; i < n; i++) busWrite(uint16_t(addr + i), injectPrg[2 + i], false);
    uint16_t end = uint16_t(addr + n);
    if (addr == 0x0401) {
        uint16_t p = basicVer() == 1 ? 0x7C : 0x2A;
        for (int k = 0; k < 3; k++) { ram[p + 2 * k] = uint8_t(end); ram[p + 2 * k + 1] = uint8_t(end >> 8); }
    }
}

void Pet::autostartStep() {
    if (!autoPhase) return;
    if (sp6809) { autoPhase = 0; return; }
    uint16_t cnt = basicVer() == 1 ? 0x020D : 0x9E;
    switch (autoPhase) {
        case 1:
            if (frameCount < 20 || !screenReady() || ram[cnt]) return;
            if (autoKind == 2 && basicVer() == 1) {
                // BASIC 1 can't load from disk drives: put the first program straight in.
                injectPrg.clear();
                for (auto& e : drive.disk.directory())
                    if ((e.type & 7) == 2) { drive.disk.readFile(e, injectPrg); break; }
                autoKind = 1;
            }
            if (autoKind == 1) {
                injectNow();
                uint16_t addr = injectPrg.size() >= 2 ? uint16_t(injectPrg[0] | (injectPrg[1] << 8)) : 0x0401;
                typeText(addr == 0x0401 ? "RUN\r" : "SYS" + std::to_string(addr) + "\r");
                autoPhase = 0;
            } else if (autoKind == 2) {
                typeText("LOAD\"*\",8\r");
                autoFiles = drive.filesClosed;
                autoPhase = 2;
            } else {
                typeText("LOAD\r");
                tapeDeckPlay = true;
                tapeWasOn = false;
                autoPhase = 2;
            }
            return;
        case 2:
            if (autoKind == 2) {
                if (drive.filesClosed != autoFiles) { autoWait = 20; autoPhase = 3; }
            } else {
                if (motorOn()) tapeWasOn = true;
                else if (tapeWasOn) { autoWait = 30; autoPhase = 3; }
            }
            return;
        case 3:
            if (--autoWait > 0 || ram[cnt]) return;
            typeText("RUN\r");
            autoPhase = 0;
            return;
    }
}

bool Pet::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "d64" || ext == "d80" || ext == "d82") {
        if (!drive.disk.open(data, len)) { err = "Not a ." + ext + " disk image"; return false; }
        drive.reset();
        if (autoStart) { powerOn(); autoKind = 2; autoPhase = 1; frameCount = 0; }
        return true;
    }
    if (ext == "prg" || ext == "p00" || ext == "t64") {
        std::vector<uint8_t> prg;
        if (ext == "p00") {
            if (len < 28 || memcmp(data, "C64File", 7) != 0) { err = "Not a .P00 file"; return false; }
            prg.assign(data + 26, data + len);
        } else if (ext == "t64") {
            if (len < 0x60) { err = "Not a .T64 tape image"; return false; }
            int entries = data[0x24] | (data[0x25] << 8);
            bool found = false;
            for (int i = 0; i < std::max(entries, 1) && 0x40 + 32 * i + 32 <= (int)len; i++) {
                const uint8_t* e = data + 0x40 + 32 * i;
                if (e[0] != 1) continue;
                uint16_t start = uint16_t(e[2] | (e[3] << 8)), end = uint16_t(e[4] | (e[5] << 8));
                uint32_t off = e[8] | (e[9] << 8) | (e[10] << 16) | (uint32_t(e[11]) << 24);
                size_t n = end > start ? size_t(end - start) : 0;
                if (off >= len) continue;
                n = std::min(n ? n : len - off, len - off);
                prg = {uint8_t(start), uint8_t(start >> 8)};
                prg.insert(prg.end(), data + off, data + off + n);
                found = true;
                break;
            }
            if (!found) { err = "No program in this .T64"; return false; }
        } else prg.assign(data, data + len);
        if (prg.size() < 3) { err = "The program is empty"; return false; }
        injectPrg = prg;
        if (autoStart) { powerOn(); autoKind = 1; autoPhase = 1; frameCount = 0; }
        else injectNow();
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
        if (autoStart) { powerOn(); autoKind = 3; autoPhase = 1; frameCount = 0; }
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

// ---------------------------------------------------------------- options, state

void Pet::setOption(int id, int value) {
    if (id == OPT_MODEL) {
        static const int models[] = {MODEL_2001, MODEL_3032, MODEL_4032, MODEL_8032, MODEL_8096, MODEL_8296, MODEL_SUPERPET};
        int m = MODEL_4032;
        for (int x : models) if (x == value) m = x;
        if (m != model) { model = m; powerOn(); }
    }
}

int Pet::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return drive.disk.loaded();
        case OPT_DISK_MODIFIED: return drive.disk.dirty;
        case OPT_TAPE_MODIFIED: return tapDirty || (rec.hasData() && !motorOn());
        case OPT_DRIVE_BUSY: return drive.busy;
        default: return 0;
    }
}

std::vector<uint8_t> Pet::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_PET);
    w.u16(uint16_t(model));
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending); w.u8(cpu.jammed);
    w.u8(cpu9.A); w.u8(cpu9.B); w.u8(cpu9.DP); w.u8(cpu9.CC);
    w.u16(cpu9.X); w.u16(cpu9.Y); w.u16(cpu9.U); w.u16(cpu9.S); w.u16(cpu9.PC);
    w.u8(cpu9.nmiArmed); w.u8(cpu9.waiting); w.u8(cpu9.syncing);
    w.bytes(ram, sizeof ram);
    w.bytes(vram, sizeof vram);
    w.u32(uint32_t(expRam.size())); if (!expRam.empty()) w.bytes(expRam.data(), expRam.size());
    w.u8(expCtrl);
    w.u8(sp6809); w.u8(spSystem); w.u8(spBank);
    w.u8(dongleVal); w.u8(donglePrev); w.u8(dongleWantOdd);
    for (auto s : dongleShift) w.u16(s);
    via.save(w);
    for (Pia6520* p : {&pia1, &pia2}) {
        w.u8(p->ora); w.u8(p->orb); w.u8(p->ddra); w.u8(p->ddrb); w.u8(p->cra); w.u8(p->crb); w.u8(p->ca1); w.u8(p->cb1);
    }
    w.u8(crtcAddr); w.bytes(crtc, sizeof crtc);
    w.u8(sync); w.u32(uint32_t(lineCycles));
    w.u8(shiftLock);
    w.u32(uint32_t(tapePos)); w.u32(uint32_t(tapeRemain)); w.u8(tapeDeckPlay);
    w.u8(ie.atnPrev); w.u8(ie.listening); w.u8(ie.talking); w.u8(ie.lastMe); w.u8(ie.opening); w.u8(ie.accepted);
    w.u8(uint8_t(ie.sa)); w.u8(ie.dav); w.u8(ie.ndac); w.u8(ie.nrfd); w.u8(ie.eoi); w.u8(ie.data);
    return w.v;
}

bool Pet::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_PET) return false;
    int m = r.u16();
    if (m != model) { model = m; powerOn(); }
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8(); cpu.jammed = r.u8();
    cpu9.A = r.u8(); cpu9.B = r.u8(); cpu9.DP = r.u8(); cpu9.CC = r.u8();
    cpu9.X = r.u16(); cpu9.Y = r.u16(); cpu9.U = r.u16(); cpu9.S = r.u16(); cpu9.PC = r.u16();
    cpu9.nmiArmed = r.u8(); cpu9.waiting = r.u8(); cpu9.syncing = r.u8();
    r.bytes(ram, sizeof ram);
    r.bytes(vram, sizeof vram);
    uint32_t n = r.u32();
    if (n > 0x10000) return false;
    expRam.assign(n, 0); if (n) r.bytes(expRam.data(), n);
    expCtrl = r.u8();
    sp6809 = r.u8(); spSystem = r.u8(); spBank = r.u8();
    dongleVal = r.u8(); donglePrev = r.u8(); dongleWantOdd = r.u8();
    for (auto& s : dongleShift) s = r.u16();
    via.load(r);
    for (Pia6520* p : {&pia1, &pia2}) {
        p->ora = r.u8(); p->orb = r.u8(); p->ddra = r.u8(); p->ddrb = r.u8(); p->cra = r.u8(); p->crb = r.u8(); p->ca1 = r.u8(); p->cb1 = r.u8();
    }
    crtcAddr = r.u8(); r.bytes(crtc, sizeof crtc);
    sync = r.u8(); lineCycles = int(r.u32());
    shiftLock = r.u8();
    size_t tp = r.u32(); int64_t trm = int32_t(r.u32()); bool deck = r.u8();
    if (!tapePulses.empty()) { tapePos = std::min(tp, tapePulses.size()); tapeRemain = trm; tapeDeckPlay = deck; }
    ie.atnPrev = r.u8(); ie.listening = r.u8(); ie.talking = r.u8(); ie.lastMe = r.u8(); ie.opening = r.u8(); ie.accepted = r.u8();
    ie.sa = r.u8(); ie.dav = r.u8(); ie.ndac = r.u8(); ie.nrfd = r.u8(); ie.eoi = r.u8(); ie.data = r.u8();
    autoPhase = 0;
    updateIrq();
    return r.ok;
}
