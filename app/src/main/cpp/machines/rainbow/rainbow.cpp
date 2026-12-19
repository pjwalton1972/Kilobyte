// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "rainbow.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int KBD_CHAR = Rainbow::CPU_CLOCK * 10 / 4800;      // one byte at 4800 baud
constexpr int MS = Rainbow::CPU_CLOCK / 1000;
// For the test program: run the full power-up test on blank Set-Up memory, to make the
// stored settings bundled in the ROM file.
const bool rbGen = getenv("RBGEN") != nullptr;
}

Rainbow::Rainbow(const uint8_t* roms, size_t len) : cpu(this), z80(&zbus) {
    zbus.m = this;
    memset(rom, 0xFF, sizeof rom);
    memset(charRom, 0, sizeof charRom);
    if (len >= 0x8000) {
        memcpy(rom + 0x0000, roms, 0x4000);              // F0000: boot ROM
        memcpy(rom + 0x4000, roms, 0x4000);              // F4000: its copy
        memcpy(rom + 0x8000, roms + 0x4000, 0x4000);     // F8000: language ROM
        memcpy(rom + 0xC000, roms + 0x4000, 0x4000);     // FC000: its copy
        // As MAME does: skip the ROM checksum, and don't give up on the floppies
        // when the Z80 answers late.
        rom[0x4303] = 0x00;
        rom[0x535E] = 0x00;
        // Skip the power-up test that reads the video signal back through the printer
        // port (diagnostic loopback): the picture isn't drawn as a serial bit stream here.
        for (int i = 0; i < 3; i++) { rom[0x4A76 + i] = 0x90; rom[0x4A7C + i] = 0x90; }
        // After the watchdog test, start as after a reset rather than run the long power-up
        // tests: they time the serial chips against the shared memory to the cycle.
        if (!rbGen) { rom[0x4A21] = 0x90; rom[0x4A22] = 0x90; }
    }
    if (len >= 0x9000) memcpy(charRom, roms + 0x8000, 0x1000);
    ram.assign(256 * 1024, 0);
    memset(nvram, 0, sizeof nvram);
    // Set-up settings as stored after choosing the language (United Kingdom), so the
    // computer starts at its boot menu.
    if (len >= 0x9100 && !rbGen) memcpy(nvram, roms + 0x9000, 256);
    memcpy(nvramDefault, nvram, 256);
    memcpy(nvram896, nvram, 256);
    if (len >= 0x9200 && !rbGen) memcpy(nvram896, roms + 0x9100, 256);
    reset();
}

void Rainbow::reset() {
    std::fill(ram.begin(), ram.end(), 0);
    memset(volRam, 0, sizeof volRam);
    memset(pram, 0, sizeof pram);
    memset(zPrivate, 0, sizeof zPrivate);
    cpu.reset();
    z80.reset();
    z80Halted = true; zflip = true;
    z80Mailbox = i88Mailbox = 0; intz80 = int88 = false;
    diagnostic = 0; irqMask = 0; irqHigh = 0x80; mhfu = false; mhfuCycles = 0;
    usartModeNext = true; usartCmd = 0; rxReady = false; rxGap = 0; txShift = 0; txBufFull = false;
    kbOut.clear(); keysDown.clear(); repeatKey = -1; kbPendingCmd = -1; kbParams.clear();
    kbDefaults();
    powerUpDelay = 70 * MS;
    columns = 80; rows = 24; interlaced = true; is50 = false;
    reverseField = false; basicAttr = false; blinkFF = false;
    scrollLatch = lastScroll = 0; scrollValid = false; screenOn = true;
    diskControl = 0; forceReady = false;
    fdc = Fdc();
    zDebt = 0;
    beepSamples = 0;
    autoBoot = 0;
    mpsc[0] = MpscCh(); mpsc[1] = MpscCh(); kbLoop.clear();
    commRate = 0x0E; printerRate = 7;
}

// ---------------------------------------------------------------- 8088 bus

uint8_t Rainbow::read(uint32_t a) {
    a &= 0xFFFFF;
    if (a < 0xE0000) return a < ram.size() ? ram[a] : 0;
    if (a >= 0xF0000) return rom[a - 0xF0000];
    if (a >= 0xEE000) return pram[a - 0xEE000];
    if (a >= 0xED000 && a < 0xED100) return volRam[a & 0xFF];
    if (a >= 0xED100 && a < 0xED200) return nvram[a & 0xFF];
    return 0xFF;
}

static long rbWatch = getenv("RBWATCH") ? strtol(getenv("RBWATCH"), nullptr, 16) : -1;
void Rainbow::write(uint32_t a, uint8_t v) {
    a &= 0xFFFFF;
    if (long(a) == rbWatch) fprintf(stderr, "W %05X=%02X @%05X\n", a, v, pcForTest());
    if (a < 0xE0000) { if (a < ram.size()) ram[a] = v; return; }
    if (a >= 0xF0000) return;
    if (a >= 0xEE000) { pram[a - 0xEE000] = v; return; }
    if (a >= 0xED000 && a < 0xED100) { volRam[a & 0xFF] = v; return; }
    if (a >= 0xED100 && a < 0xED200) nvram[a & 0xFF] = v;
}

static bool rbLog = getenv("RBLOG") != nullptr;
uint8_t Rainbow::in(uint16_t port) {
    if (rbLog) { uint8_t v = inImpl(port); if ((port & 0x1F0) != 0x60) fprintf(stderr, "IN  %03X=%02X @%05X irq=%02X\n", port, v, pcForTest(), irqMask); return v; }
    return inImpl(port);
}
uint8_t Rainbow::inImpl(uint16_t port) {
    switch (port & 0x1FF) {
        case 0x00: lowerIrq(IRQ_MAILBOX); int88 = false; return i88Mailbox;
        case 0x02: return uint8_t((mhfu ? 0 : 0x20) | (int88 ? 0 : 0x40) | (intz80 ? 0 : 0x80));
        case 0x08: return 0xFD;                       // floppy fitted; no hard disk, no graphics option
        case 0x0A: return uint8_t((diagnostic & 0xF1) | 0x0E);
        case 0x10: rxReady = false; updateKbdIrq(); return rxData;
        case 0x11: return uint8_t((txBufFull ? 0 : 1) | (rxReady ? 2 : 0) | (!txBufFull && txShift <= 0 ? 4 : 0));
        case 0x40: case 0x41: {
            MpscCh& c = mpsc[port & 1];
            uint8_t v = 0;
            if (!c.rx.empty()) { v = c.rx.front(); c.rx.pop_front(); }
            updateCommIrq();
            return v;
        }
        case 0x42: case 0x43: {
            MpscCh& c = mpsc[port & 1];
            int p = c.ptr;
            c.ptr = 0;
            if (p == 0) {
                bool dcd = !serial.enabled || serial.carrier;
                return uint8_t((c.rx.empty() ? 0 : 1) | (c.txBusy ? 0 : 4) | (dcd ? 0x08 : 0) | 0x20 | 0x40);
            }   // 0x40: transmit underrun latch (set when idle)
            if (p == 1) return c.txBusy ? 0 : 1;
            if (p == 2) return mpsc[1].wr[2];
            return 0x00;
        }
        default: return 0xFF;
    }
}

void Rainbow::out(uint16_t port, uint8_t v) {
    if (rbLog) fprintf(stderr, "OUT %03X=%02X @%05X\n", port, v, pcForTest());
    switch (port & 0x1FF) {
        case 0x00: z80Mailbox = v; intz80 = true; return;
        case 0x04:                                     // DC011
            if (!(v & 0x20)) { interlaced = true; columns = (v & 0x10) ? 132 : 80; }
            else { interlaced = false; is50 = v & 0x10; }
            return;
        case 0x0A: diagWrite(v); return;
        case 0x0C: mhfu = true; mhfuCycles = 0; dc012(v); return;
        case 0x10C: mhfu = false; dc012(v); return;
        case 0x10:
            if (txShift <= 0) { txShiftByte = v; txShift = KBD_CHAR; }
            else { txBuf = v; txBufFull = true; }
            updateKbdIrq();
            return;
        case 0x11:
            if (usartModeNext) { usartModeNext = false; return; }
            if (v & 0x40) { usartModeNext = true; usartCmd = 0; irqHigh = 0x80; updateKbdIrq(); return; }
            usartCmd = v;
            irqHigh = (v & 2) ? 0 : 0x80;              // DTR picks the upper or lower vectors
            updateKbdIrq();
            return;
        case 0x06: commRate = v; return;
        case 0x0E: printerRate = v & 7; return;
        case 0x40: case 0x41: {
            MpscCh& c = mpsc[port & 1];
            c.txByte = v; c.txBusy = true; c.txTime = charTime(port & 1); c.txIntPending = false;
            updateCommIrq();
            return;
        }
        case 0x42: case 0x43: {
            MpscCh& c = mpsc[port & 1];
            if (c.ptr == 0) {
                c.ptr = v & 7;
                switch ((v >> 3) & 7) {
                    case 3: c = MpscCh(); break;                    // channel reset
                    case 5: c.txIntPending = false; break;          // reset transmit interrupt
                    default: break;
                }
                if (((v >> 3) & 7) == 3) c.ptr = 0;
            } else { c.wr[c.ptr] = v; c.ptr = 0; }
            updateCommIrq();
            return;
        }
        default: return;
    }
}

uint8_t Rainbow::inta() {
    for (int i = 7; i >= 0; i--) {
        if (irqMask & (1 << i)) {
            if (i == IRQ_VBL) mhfuCycles = 0;          // acknowledging the frame interrupt feeds the watchdog
            return uint8_t((0x27 - i) | irqHigh);
        }
    }
    return uint8_t(0x20 | irqHigh);
}

void Rainbow::diagWrite(uint8_t v) {
    if (!(v & 1)) z80Halted = true;
    if ((v & 1) && z80Halted) {
        zflip = true;
        z80Halted = false;
        z80.reset();
        zDebt = 0;
    }
    if ((diagnostic & 1) != (v & 1)) { int keep[4]; memcpy(keep, fdc.headTrack, sizeof keep); fdc = Fdc(); memcpy(fdc.headTrack, keep, sizeof keep); }
    screenOn = v & 2;
    if (!(v & 0x40) && (diagnostic & 0x40)) memcpy(nvram, volRam, 256);     // store
    if ((v & 0x80) && !(diagnostic & 0x80)) memcpy(volRam, nvram, 256);     // recall
    diagnostic = v;
}

// ---------------------------------------------------------------- Z80 side

uint8_t Rainbow::RbZ80Bus::read(uint16_t a) { return m->zread(a); }
void Rainbow::RbZ80Bus::write(uint16_t a, uint8_t v) { m->zwrite(a, v); }
uint8_t Rainbow::RbZ80Bus::in(uint16_t port) { return m->zin(uint8_t(port)); }
void Rainbow::RbZ80Bus::out(uint16_t port, uint8_t v) { m->zout(uint8_t(port), v); }

uint8_t Rainbow::zread(uint16_t a) {
    if (zflip) {
        if (a < 0x8000) return ram[a + 0x8000];
        if (a < 0x8800) return zPrivate[a & 0x7FF];
        return ram[a ^ 0x8000];
    }
    if (a < 0x800) return zPrivate[a];
    return ram[a];
}

void Rainbow::zwrite(uint16_t a, uint8_t v) {
    if (zflip) {
        if (a < 0x8000) { ram[a + 0x8000] = v; return; }
        if (a < 0x8800) { zPrivate[a & 0x7FF] = v; return; }
        ram[a ^ 0x8000] = v;
        return;
    }
    if (a < 0x800) zPrivate[a] = v;
    else ram[a] = v;
}

// Z80 port 20/21 (DEC's table of the general status register): the RX50
// controller's drive signals in the top five bits, then the two mailbox
// interrupt flags and ZFLIP. All active low except TRACK 0. They are read
// from what the controller is doing now: STEP while a type I command is
// moving the head, DIR from the direction it last stepped, WRITE GATE while
// a write command is sending data, TRACK 0 from the selected drive's head.
uint8_t Rainbow::generalStatus() {
    bool stepNow = fdc.mode == 1 && fdc.stepping;
    bool writing = fdc.mode == 3 || fdc.mode == 5;
    bool inward = fdc.stepDir > 0;
    bool home = fdc.headTrack[sel()] == 0;
    uint8_t v = 0;
    if (!stepNow) v |= 0x80;
    if (!writing) v |= 0x40;
    if (home) v |= 0x20;
    if (!inward) v |= 0x10;
    if (!diskReady()) v |= 0x08;
    if (!int88) v |= 0x04;
    if (!intz80) v |= 0x02;
    if (!zflip) v |= 0x01;
    return v;
}

uint8_t Rainbow::zin(uint8_t port) {
    switch (port & 0x7F) {
        case 0x00: intz80 = false; return z80Mailbox;
        case 0x20: case 0x21: return generalStatus();
        case 0x40: {
            // Disk status: DRQ and INTRQ from the FD1793, the two motor-on
            // bits and the drive select as written to the control register,
            // and TG43 (low on tracks 44 and up). The side bit reads 0: the
            // RX50 is single-sided.
            uint8_t d = uint8_t(diskControl & 0x1B);
            d |= fdc.drq ? 0x80 : 0;
            d |= fdc.intrq ? 0x40 : 0;
            d |= fdc.track > 43 ? 0 : 0x04;
            return d;
        }
        case 0x60: case 0x61: case 0x62: case 0x63: return fdcRead(port & 3);
        default: return 0xFF;
    }
}

void Rainbow::zout(uint8_t port, uint8_t v) {
    switch (port & 0x7F) {
        case 0x00: i88Mailbox = v; int88 = true; raiseIrq(IRQ_MAILBOX); return;
        case 0x20: zflip = true; return;
        case 0x21: zflip = false; return;
        case 0x40: {
            int d = v & 3;
            forceReady = !(v & 4);
            v |= d < 2 ? 8 : 16;
            diskControl = uint8_t((v & ~3) | d);
            return;
        }
        case 0x60: case 0x61: case 0x62: case 0x63: fdcWrite(port & 3, v); return;
        default: return;
    }
}

// ---------------------------------------------------------------- FD1793 (high level)

void Rainbow::fdcDone(uint8_t extra) {
    fdc.mode = 0;
    fdc.drq = false;
    fdc.status = uint8_t((fdc.status & ~0x03) | extra);
    fdc.intrq = true;
}

bool Rainbow::fdcFindSector(int& off) {
    SectorDisk& d = drive[sel()];
    int side = (diskControl & 0x20) ? 1 : 0;
    int cyl = fdc.headTrack[sel()];
    if (!d.loaded() || fdc.track != cyl) return false;
    if (side >= d.heads) side = 0;
    off = d.offset(cyl, side, fdc.sector);
    return off >= 0;
}

static bool fdcLog = getenv("FDCLOG") != nullptr;
void Rainbow::fdcCommand(uint8_t c) {
    if (fdcLog) fprintf(stderr, "FDC cmd %02X trk=%d sec=%d data=%d head=%d ctl=%02X z80pc=%04X\n", c, fdc.track, fdc.sector, fdc.data, fdc.headTrack[sel()], diskControl, z80.PC);
    fdc.cmd = c;
    fdc.intrq = false;
    fdc.indexIrq = false;
    int d = sel();
    if ((c & 0xF0) == 0xD0) {                         // force interrupt
        fdc.mode = 0; fdc.drq = false;
        fdc.status &= uint8_t(~1);
        if (c & 0x08) fdc.intrq = true;                   // at once
        fdc.indexIrq = (c & 0x04) != 0;                   // at the next index pulse
        return;
    }
    if (!(c & 0x80)) {                                // type I
        int steps = 0;
        switch (c >> 4) {
            case 0: steps = fdc.headTrack[d]; fdc.stepDir = -1; fdc.headTrack[d] = 0; fdc.track = 0; break;   // restore
            case 1: {                                                                       // seek
                int t = fdc.data;
                steps = std::abs(t - fdc.headTrack[d]);
                fdc.stepDir = t > fdc.headTrack[d] ? 1 : -1;
                fdc.headTrack[d] = std::clamp(t, 0, 83);
                fdc.track = uint8_t(t);
                break;
            }
            default: {                                                                      // step, step in, step out
                int k = c >> 5;                          // 1 step, 2 step in, 3 step out
                if (k == 2) fdc.stepDir = 1; else if (k == 3) fdc.stepDir = -1;
                fdc.headTrack[d] = std::clamp(fdc.headTrack[d] + fdc.stepDir, 0, 83);
                if (c & 0x10) fdc.track = uint8_t(fdc.track + fdc.stepDir);
                steps = 1;
                break;
            }
        }
        fdc.status = 0x01;
        fdc.mode = 1;
        fdc.stepping = steps > 0;
        fdc.delay = 600 + steps * 200;
        return;
    }
    fdc.status = 0x01;
    if (!diskReady() || !drive[d].loaded()) { fdc.status = 0; fdcDone(0x80); return; }
    switch (c & 0xF0) {
        case 0x80: case 0x90: fdc.mode = 6; fdc.len = 2; break;       // read sector (starts after a short delay)
        case 0xA0: case 0xB0: fdc.mode = 6; fdc.len = 3; break;       // write sector
        case 0xC0: fdc.mode = 6; fdc.len = 4; break;                  // read address
        case 0xE0: fdc.status = 0; fdcDone(0x10); return;             // read track: not supported
        case 0xF0: fdc.mode = 6; fdc.len = 5; break;                  // write track
    }
    fdc.delay = 400;
}

void Rainbow::fdcNextRead() {
    int off;
    if (!fdcFindSector(off)) { fdc.status = 0; fdcDone(0x10); return; }
    SectorDisk& dk = drive[sel()];
    memcpy(fdc.buf, &dk.data[off], size_t(dk.size));
    fdc.len = dk.size; fdc.idx = 0;
    fdc.mode = 2; fdc.drq = true;
}

void Rainbow::fdcTick(int zc) {
    uint32_t before = indexClock % 800000u;
    indexClock += uint32_t(zc);
    if (fdc.indexIrq && indexClock % 800000u < before && diskReady()) fdc.intrq = true;
    if (fdc.mode == 1 || fdc.mode == 6) {
        fdc.delay -= zc;
        if (fdc.delay > 0) return;
        if (fdc.mode == 1) {
            uint8_t s = 0;
            if ((fdc.cmd & 0x04) && drive[sel()].loaded() && fdc.headTrack[sel()] >= drive[sel()].cyls) s |= 0x10;
            fdc.status = 0;
            fdcDone(s);
            return;
        }
        int what = fdc.len;
        if (what == 2) fdcNextRead();
        else if (what == 3) {
            int off;
            if (!fdcFindSector(off)) { fdc.status = 0; fdcDone(0x10); return; }
            fdc.len = drive[sel()].size; fdc.idx = 0; fdc.mode = 3; fdc.drq = true;
        } else if (what == 4) {
            SectorDisk& dk = drive[sel()];
            static int next = 0;
            next = next % std::max(1, dk.spt) + 1;
            int cyl = fdc.headTrack[sel()];
            uint8_t sc = uint8_t(dk.size == 128 ? 0 : dk.size == 256 ? 1 : dk.size == 1024 ? 3 : 2);
            uint8_t id[6] = {uint8_t(cyl), uint8_t((diskControl & 0x20) ? 1 : 0), uint8_t(next), sc, 0, 0};
            memcpy(fdc.buf, id, 6);
            fdc.sector = uint8_t(cyl);
            fdc.len = 6; fdc.idx = 0; fdc.mode = 4; fdc.drq = true;
        } else if (what == 5) {
            fdc.mode = 5; fdc.drq = true; fdc.wtCount = 0; fdc.wtState = 0; fdc.idx = 0;
        }
    }
}

uint8_t Rainbow::fdcRead(int r) {
    switch (r) {
        case 0: {
            fdc.intrq = false;
            if (fdc.mode == 0 && (!(fdc.cmd & 0x80) || (fdc.cmd & 0xF0) == 0xD0)) {
                // type I status: index, track 0, head loaded, not ready
                uint8_t s = fdc.status & 0x10;
                if (fdc.headTrack[sel()] == 0) s |= 0x04;
                if (fdc.cmd & 0x08) s |= 0x20;
                if (!diskReady()) s |= 0x80;
                else if ((indexClock % 800000u) < 8000u) s |= 0x02;
                return s;
            }
            uint8_t s = fdc.status;
            if (fdc.drq) s |= 0x02;
            if (fdc.mode) s |= 0x01;
            if (!diskReady()) s |= 0x80;
            return s;
        }
        case 1: return fdc.track;
        case 2: return fdc.sector;
        default:
            if ((fdc.mode == 2 || fdc.mode == 4) && fdc.drq) {
                fdc.data = fdc.buf[fdc.idx++];
                if (fdc.idx >= fdc.len) {
                    if (fdc.mode == 2 && (fdc.cmd & 0x10)) { fdc.sector++; fdcNextRead(); if (fdc.mode != 2) fdc.status = 0; }
                    else { fdc.status = 0; fdcDone(0); }
                }
            }
            return fdc.data;
    }
}

void Rainbow::fdcWrite(int r, uint8_t v) {
    switch (r) {
        case 0: fdcCommand(v); return;
        case 1: fdc.track = v; return;
        case 2: fdc.sector = v; return;
        default:
            fdc.data = v;
            if (fdc.mode == 3 && fdc.drq) {
                fdc.buf[fdc.idx++] = v;
                if (fdc.idx >= fdc.len) {
                    int off;
                    if (fdcFindSector(off)) {
                        memcpy(&drive[sel()].data[off], fdc.buf, size_t(fdc.len));
                        drive[sel()].dirty = true;
                    }
                    if (fdc.cmd & 0x10) {
                        fdc.sector++;
                        if (fdcFindSector(off)) { fdc.idx = 0; return; }
                    }
                    fdc.status = 0; fdcDone(0);
                }
            } else if (fdc.mode == 5 && fdc.drq) {
                // Write track: pick the sectors out of the stream (ID mark 0xFE, data mark 0xFB).
                fdc.wtCount++;
                SectorDisk& dk = drive[sel()];
                if (fdc.wtState == 0 && v == 0xFE) { fdc.wtState = 1; fdc.idx = 0; }
                else if (fdc.wtState == 1) {
                    fdc.buf[fdc.idx++] = v;
                    if (fdc.idx == 4) { fdc.wtSector = fdc.buf[2]; fdc.wtSize = 128 << (fdc.buf[3] & 3); fdc.wtState = 2; }
                } else if (fdc.wtState == 2 && (v == 0xFB || v == 0xF8)) { fdc.wtState = 3; fdc.idx = 0; }
                else if (fdc.wtState == 3) {
                    fdc.buf[fdc.idx++] = v;
                    if (fdc.idx >= fdc.wtSize) {
                        int side = (diskControl & 0x20) ? 1 : 0;
                        int off = dk.offset(fdc.headTrack[sel()], std::min(side, dk.heads - 1), fdc.wtSector);
                        if (off >= 0) { memcpy(&dk.data[off], fdc.buf, size_t(std::min(fdc.wtSize, dk.size))); dk.dirty = true; }
                        fdc.wtState = 0;
                    }
                }
                if (fdc.wtCount >= 6250) { fdc.status = 0; fdcDone(0); }
            }
    }
}

// ---------------------------------------------------------------- 7201 MPSC

int Rainbow::charTime(int ch) const {
    static const int rates[16] = {50, 75, 110, 134, 150, 300, 600, 1200, 1800, 2000, 2400, 3600, 4800, 7200, 9600, 19200};
    int baud = ch == 0 ? rates[commRate & 15] : (75 << printerRate);
    return CPU_CLOCK * 10 / baud;
}

void Rainbow::updateCommIrq() {
    bool irq = false;
    for (auto& c : mpsc)
        if ((!c.rx.empty() && (c.wr[1] & 0x18)) || (c.txIntPending && (c.wr[1] & 2))) irq = true;
    if (irq) raiseIrq(IRQ_COMM); else lowerIrq(IRQ_COMM);
}

void Rainbow::mpscTick(int cyc) {
    // The modem's bytes come in on channel A at the communications rate.
    if (serial.enabled && !loopback()) {
        if (commRxTime > 0) commRxTime -= cyc;
        MpscCh& a = mpsc[0];
        if (commRxTime <= 0 && a.rx.empty() && (a.wr[3] & 1) && serial.pending()) {
            a.rx.push_back(serial.take());
            commRxTime = charTime(0);
            updateCommIrq();
        }
    }
    for (int i = 0; i < 2; i++) {
        MpscCh& c = mpsc[i];
        if (!c.txBusy) continue;
        c.txTime -= cyc;
        if (c.txTime > 0) continue;
        c.txBusy = false;
        c.txIntPending = true;
        if (loopback()) {
            if (i == 0) { if (c.wr[3] & 1) c.rx.push_back(c.txByte); }
            else kbLoop.push_back(c.txByte);
        } else if (i == 0) {
            serial.send(c.txByte);
        } else printer.put(c.txByte);                  // the printer port: a serial printer
        updateCommIrq();
    }
}

// ---------------------------------------------------------------- keyboard: 8251 and LK201

void Rainbow::updateKbdIrq() {
    if (rxReady || txRdyPin()) raiseIrq(IRQ_KBD); else lowerIrq(IRQ_KBD);
}

void Rainbow::kbDefaults() {
    for (auto& m : divMode) m = 0;
    divMode[1] = 1; divMode[3] = 1; divMode[4] = 1; divMode[6] = 3;
    clickOn = true; bellOn = true; ctrlClick = false; kbInhibit = false; repeatOn = true;
    leds = 0;
}

int Rainbow::division(int code) {
    if (code >= 0xBF) return 1;
    if (code >= 0xBC) return 3;
    if (code >= 0xB0 && code <= 0xB2) return 7;
    if (code == 0xAE || code == 0xAF) return 6;
    if (code >= 0xA7 && code <= 0xAA) return 4;
    if (code >= 0x91 && code <= 0xA5) return 2;
    if (code >= 0x8A && code <= 0x8F) return 14;
    if (code >= 0x80 && code <= 0x83) return 13;
    if (code >= 0x7C && code <= 0x7D) return 12;
    if (code >= 0x73 && code <= 0x78) return 11;
    if (code >= 0x71 && code <= 0x72) return 10;
    if (code >= 0x64 && code <= 0x68) return 9;
    if (code >= 0x56 && code <= 0x5A) return 8;
    return 5;
}

void Rainbow::beep(int ms, int hz, int vol) {
    beepSamples = SAMPLE_RATE * ms / 1000;
    beepHalf = std::max(1, SAMPLE_RATE / (2 * hz));
    beepAmp = 5000.f * float(8 - std::clamp(vol, 0, 7)) / 8.f;
}

void Rainbow::kbCommand(uint8_t b) {
    if (kbPendingCmd >= 0) {
        kbParams.push_back(b);
        if (!(b & 0x80)) return;
    } else if (!(b & 0x80)) {
        kbPendingCmd = b; kbParams.clear();
        return;
    }
    int cmd = kbPendingCmd >= 0 ? kbPendingCmd : b;
    uint8_t param = kbParams.empty() ? 0 : kbParams[0];
    kbPendingCmd = -1;
    if (!(cmd & 1)) {                                   // mode set
        int div = (cmd >> 3) & 15, mode = (cmd >> 1) & 3;
        if (div >= 1 && div <= 14) divMode[div] = uint8_t(mode);
        kbOut.push_back(0xBA);
        return;
    }
    switch (cmd | 0x80) {
        case 0x91: leds = uint8_t(leds & ~(param & 0x0F)); break;
        case 0x93: leds = uint8_t(leds | (param & 0x0F)); break;
        case 0x99: clickOn = false; break;
        case 0x9B: clickOn = true; clickVol = param & 7; break;
        case 0xB9: ctrlClick = false; break;
        case 0xBB: ctrlClick = true; break;
        case 0x9F: if (clickOn) beep(2, 2000, clickVol); break;
        case 0xA1: bellOn = false; break;
        case 0xA3: bellOn = true; bellVol = param & 7; break;
        case 0xA7: if (bellOn) beep(125, 1400, bellVol); break;
        case 0xC1: repeatKey = -1; break;
        case 0xE1: repeatOn = false; break;
        case 0xE3: repeatOn = true; break;
        case 0xD9: for (auto& m : divMode) if (m == 1) m = 0; break;
        case 0x8B: kbInhibit = false; break;
        case 0x89: kbInhibit = true; kbOut.push_back(0xB7); break;
        case 0xAB: kbOut.push_back(0x01); kbOut.push_back(0x00); break;
        case 0xFD: kbDefaults(); kbOut.clear(); powerUpDelay = 20 * MS; break;
        case 0xCB: kbOut.push_back(0xB8); break;
        case 0xD3: kbDefaults(); break;
        default: break;
    }
}

void Rainbow::setKey(int key, bool down) {
    if (key < 0x41 || key > 0xFF) return;
    auto it = std::find(keysDown.begin(), keysDown.end(), key);
    int mode = divMode[division(key)];
    if (down) {
        if (it != keysDown.end()) return;
        keysDown.push_back(key);
        kbOut.push_back(uint8_t(key));
        if (mode == 1 && repeatOn) { repeatKey = key; repeatTimer = 500 * MS; }
        else repeatKey = -1;
        if (clickOn && (mode != 3 || ctrlClick) && key != LK_SHIFT) beep(2, 2000, clickVol);
    } else {
        if (it == keysDown.end()) return;
        keysDown.erase(it);
        if (repeatKey == key) repeatKey = -1;
        if (mode == 3) kbOut.push_back(keysDown.empty() ? uint8_t(0xB3) : uint8_t(key));
    }
}

void Rainbow::kbTick(int c) {
    if (powerUpDelay > 0) {
        powerUpDelay -= c;
        if (powerUpDelay <= 0) { kbOut.push_back(0x01); kbOut.push_back(0x00); kbOut.push_back(0x00); kbOut.push_back(0x00); }
    }
    if (repeatKey >= 0) {
        repeatTimer -= c;
        if (repeatTimer <= 0) { kbOut.push_back(0xB4); repeatTimer += CPU_CLOCK / 30; }
    }
}

void Rainbow::usartTick(int c) {
    if (txShift > 0) {
        txShift -= c;
        if (txShift <= 0) {
            if (loopback()) {
                // Port loopback: the keyboard's output goes into the printer port (unless the
                // diagnostic loopback has given that to the video signal).
                if (!(diagnostic & 0x10) && (mpsc[1].wr[3] & 1)) mpsc[1].rx.push_back(txShiftByte);
                updateCommIrq();
            }
            else kbCommand(txShiftByte);
            if (txBufFull) { txShiftByte = txBuf; txBufFull = false; txShift = KBD_CHAR; }
            updateKbdIrq();
        }
    }
    if (rxGap > 0) rxGap -= c;
    std::deque<uint8_t>& src = loopback() ? kbLoop : kbOut;
    if (!rxReady && rxGap <= 0 && !src.empty() && (loopback() || !kbInhibit) && (usartCmd & 4)) {
        rxData = src.front(); src.pop_front();
        rxReady = true;
        rxGap = KBD_CHAR;
        updateKbdIrq();
    }
}

std::string Rainbow::keyboardDisplay() {
    std::string s;
    if (leds & 4) s += "LOCK ";
    if (leds & 8) s += "HOLD SCREEN ";
    if (leds & 1) s += "WAIT ";
    if (leds & 2) s += "COMPOSE ";
    if (!s.empty()) s.pop_back();
    return s;
}

// ---------------------------------------------------------------- video (DC011 / DC012)
// The DC012 commands and the character drawing are based on MAME's vtvideo.cpp
// (BSD-3-Clause, Miodrag Milanovic and Karl-Ludwig Deisenhofer): see
// licenses/NOTICES.txt.

void Rainbow::dc012(uint8_t v) {
    if (!(v & 0x08)) {
        if (!(v & 0x04)) { scrollValid = false; scrollLatch = v & 3; }
        else { scrollLatch = uint8_t((scrollLatch & 3) | ((v & 3) << 2)); scrollValid = true; }
        return;
    }
    switch (v & 0x0F) {
        case 0x08: blinkFF = !blinkFF; break;
        case 0x09:
            lowerIrq(IRQ_VBL);
            if (scrollValid) lastScroll = scrollLatch;
            break;
        case 0x0A: reverseField = true; break;
        case 0x0B: reverseField = false; break;
        case 0x0C: blinkFF = false; basicAttr = false; break;
        case 0x0D: blinkFF = false; basicAttr = true; rows = 24; break;
        case 0x0E: blinkFF = false; break;
        case 0x0F: blinkFF = false; basicAttr = true; rows = 48; break;
    }
}

void Rainbow::drawChar(uint8_t code, int x, int y, bool scrollRegion, int type, bool invert, bool bold, bool blink, bool underline, bool blank) {
    static const uint32_t pens[4] = {0xFF000000, 0xFF23914B, 0xFF5AC882, 0xFF91FFB9};
    int cw = columns == 132 ? 9 : 10;
    bool doubleW = type != 3;
    int px = x * cw * (doubleW ? 2 : 1);
    int py = y * 10;
    bool underlined = underline || (!basicAttr && invert);
    bool reversed = (basicAttr && invert) != reverseField;
    bool blinkOn = blink && blinkFF;
    bool reverse = reversed && !blinkOn;
    int fg = reverse ? 0 : (int(bold) + 2 - ((blinkOn && !reversed) ? 1 : 0));
    int bg = reverse ? int(bold) + 1 : 0;
    int smooth = scrollRegion ? lastScroll : 0;
    int width = doubleW ? 2 * cw : cw;
    for (int scan = 0; scan < 10; scan++) {
        int yy = py + scan;
        if (yy >= H) return;
        int i = scan + smooth;
        uint8_t line = 0;
        if (i <= 9) {
            int j = type == 0 ? (i >> 1) + 5 : type == 2 ? (i >> 1) : i;
            j = j == 0 ? 15 : j - 1;
            line = charRom[((code << 4) + j) & 0xFFF];
            if (underlined && i == 8) line = 0xFF;
        }
        if (blank) line = 0;
        uint32_t* d = fb + yy * W + px;
        if (px + width > W) continue;
        int pixels[24];
        for (int b = 0; b < cw; b++) {
            int bit = b < 8 ? (line >> (7 - b)) & 1 : line & 1;
            pixels[b] = blank ? (reverseField ? 1 : 0) : (bit ? fg : bg);
        }
        // DEC's dot stretching: every lit dot also lights the one to its right.
        for (int b = cw - 1; b > 0; b--) if (pixels[b - 1] == fg && pixels[b] != fg && !blank) pixels[b] = fg;
        for (int b = 0; b < cw; b++) {
            uint32_t p = pens[pixels[b]];
            if (doubleW) { d[2 * b] = p; d[2 * b + 1] = p; } else d[b] = p;
        }
    }
}

void Rainbow::render() {
    shownW = columns * (columns == 132 ? 9 : 10);
    shownH = rows * 10;
    uint32_t bgc = reverseField ? 0xFF23914B : 0xFF000000;
    std::fill(fb, fb + W * H, 0xFF000000);
    for (int y = 0; y < shownH; y++) std::fill(fb + y * W, fb + y * W + shownW, bgc);
    if (!screenOn || pram[0] != 0xFF) return;
    int addr = 0, type = 3, line = 0, xpos = 0, ypos = 0;
    bool region = false;
    for (int k = 0; k < 6; k++) {
        int attrAddr = 0x1000 | ((addr + 1) & 0x0FFF);
        int temp = pram[(addr + 2) & 0x1FFF] * 256 + pram[(addr + 1) & 0x1FFF];
        addr = temp & 0x0FFF;
        int at = pram[attrAddr];
        region = at & 1; type = (at >> 1) & 3;
        if (addr >= 0x12) break;
    }
    int guard = 0;
    while (line < rows && guard++ < 20000) {
        uint8_t code = pram[(addr + xpos) & 0x0FFF];
        if (code == 0xFF) {
            int attrAddr = 0x1000 | ((addr + xpos + 1) & 0x0FFF);
            int temp = pram[(addr + xpos + 2) & 0x0FFF] * 256 + pram[(addr + xpos + 1) & 0x0FFF];
            addr = temp & 0x0FFF;
            int at = pram[attrAddr];
            region = at & 1; type = (at >> 1) & 3;
            ypos++; xpos = 0; line++;
        } else {
            int at = pram[0x1000 | ((addr + xpos) & 0x0FFF)] & 15;
            int maxX = type != 3 ? columns / 2 : columns;
            if (xpos < maxX)
                drawChar(code, xpos, ypos, region, type, at & 1, !(at & 2), !(at & 4), !(at & 8), code == 0);
            xpos++;
            if (xpos > columns) { xpos = 0; line++; ypos++; }
        }
    }
}

std::string Rainbow::screenText() const {
    std::string out;
    if (pram[0] != 0xFF) return "(no screen)\n";
    int addr = 0;
    for (int k = 0; k < 6; k++) {
        int temp = pram[(addr + 2) & 0x1FFF] * 256 + pram[(addr + 1) & 0x1FFF];
        addr = temp & 0x0FFF;
        if (addr >= 0x12) break;
    }
    int line = 0, xpos = 0, guard = 0;
    std::string cur;
    while (line < rows && guard++ < 20000) {
        uint8_t code = pram[(addr + xpos) & 0x0FFF];
        if (code == 0xFF || xpos > columns) {
            int temp = pram[(addr + xpos + 2) & 0x0FFF] * 256 + pram[(addr + xpos + 1) & 0x0FFF];
            addr = temp & 0x0FFF;
            while (!cur.empty() && cur.back() == ' ') cur.pop_back();
            out += "|" + cur + "\n"; cur.clear();
            xpos = 0; line++;
        } else {
            cur += (code >= 0x20 && code < 0x7F) ? char(code) : (code == 0 ? ' ' : '.');
            xpos++;
        }
    }
    return out;
}

// ---------------------------------------------------------------- timing

void Rainbow::runCycles(int total) {
    int done = 0;
    while (done < total) {
        int c = cpu.step();
        if (c <= 0) c = 4;
        done += c;
        totalCycles += uint64_t(c);
        if (mhfu && !rbGen) {
            // The DC012's watchdog ("MHFU"): with no frame interrupt taken for about 80 ms,
            // it resets the 8088 (the power-up test checks that it does).
            mhfuCycles += c;
            if (mhfuCycles > CPU_CLOCK / 1000 * 82) { mhfuCycles = 0; cpu.reset(); }
        }
        frameCyc += c;
        if (frameCyc >= CPU_CLOCK / (is50 ? 50 : 60)) {
            frameCyc -= CPU_CLOCK / (is50 ? 50 : 60);
            raiseIrq(IRQ_VBL);
            frameEnded = true;
        }
        usartTick(c);
        kbTick(c);
        mpscTick(c);
        if (z80Halted) { zDebt = 0; continue; }
        zDebt += int64_t(c) * Z80_CLOCK;
        while (zDebt > 0) {
            if (intz80 && z80.iff1 && !z80.eiDelay) z80.interrupt(0xF7);
            int zc = z80.step();
            if (zc <= 0) zc = 4;
            zDebt -= int64_t(zc) * CPU_CLOCK;
            fdcTick(zc);
        }
    }
}

int Rainbow::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    frameEnded = false;
    while (!frameEnded) runCycles(2000);
    render();
    memcpy(pixels, fb, sizeof fb);
    frameCount++;
    // Starting a disk: press A at the boot menu.
    if (autoBoot >= 2 && ++autoBoot == 40) setKey(0xC2, true);       // a moment after the menu appears
    if (autoBoot == 45) { setKey(0xC2, false); autoBoot = 0; }
    if (autoBoot == 1 && frameCount % 10 == 0 && screenText().find("start from Drive A") != std::string::npos) autoBoot = 2;
    int n = std::min(maxSamples, SAMPLE_RATE / (is50 ? 50 : 60));
    for (int i = 0; i < n; i++) {
        int16_t s = 0;
        if (beepSamples > 0) {
            beepSamples--;
            s = int16_t(((beepPhase / beepHalf) & 1) ? beepAmp : -beepAmp);
            beepPhase++;
        }
        audio[i] = s;
    }
    return n;
}

// ---------------------------------------------------------------- loading, options, state

bool Rainbow::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext != "img" && ext != "td0" && ext != "imd") { err = "Unsupported file type: ." + ext; return false; }
    SectorDisk d;
    if (!d.load(data, len, ext, err)) return false;
    drive[0] = std::move(d);
    if (autoStart) { reset(); autoBoot = 1; }
    return true;
}

void Rainbow::setOption(int id, int value) {
    if (id == OPT_MODEL) {
        size_t k = value == 896 ? 896 : 256;
        if (ram.size() != k * 1024) {
            ram.assign(k * 1024, 0);
            // The Set-Up memory has the memory size in it.
            memcpy(nvram, k == 896 ? nvram896 : nvramDefault, 256);
            reset();
        }
    }
}

int Rainbow::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return int(ram.size() / 1024);
        case OPT_DISK_LOADED: return drive[0].loaded();
        case OPT_DISK_MODIFIED: return drive[0].dirty;
        case OPT_DRIVE_BUSY: return fdc.mode != 0;
        default: return 0;
    }
}

std::vector<uint8_t> Rainbow::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_RAINBOW);
    w.u32(uint32_t(ram.size()));
    for (int i = 0; i < 8; i++) w.u16(cpu.r[i]);
    for (int i = 0; i < 4; i++) w.u16(cpu.sr[i]);
    w.u16(cpu.ip); w.u16(cpu.flags); w.u8(cpu.halted);
    w.cpu(z80);
    w.bytes(ram.data(), ram.size());
    w.bytes(volRam, 256); w.bytes(nvram, 256); w.bytes(pram, sizeof pram); w.bytes(zPrivate, sizeof zPrivate);
    w.u8(z80Mailbox); w.u8(i88Mailbox); w.u8(intz80); w.u8(int88); w.u8(zflip); w.u8(z80Halted);
    w.u8(diagnostic); w.u8(irqMask); w.u8(irqHigh);
    w.u8(usartModeNext); w.u8(usartCmd); w.u8(rxData); w.u8(rxReady);
    for (auto m : divMode) w.u8(m);
    w.u8(leds); w.u8(clickOn); w.u8(bellOn); w.u8(kbInhibit); w.u8(repeatOn);
    w.u16(uint16_t(columns)); w.u8(uint8_t(rows)); w.u8(interlaced); w.u8(is50);
    w.u8(reverseField); w.u8(basicAttr); w.u8(blinkFF); w.u8(scrollLatch); w.u8(lastScroll); w.u8(scrollValid); w.u8(screenOn);
    w.u8(diskControl); w.u8(forceReady);
    w.u8(fdc.status); w.u8(fdc.track); w.u8(fdc.sector); w.u8(fdc.data); w.u8(fdc.cmd);
    for (int i = 0; i < 4; i++) w.u8(uint8_t(fdc.headTrack[i]));
    return w.v;
}

bool Rainbow::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_RAINBOW) return false;
    uint32_t n = r.u32();
    if (n > 1024 * 1024) return false;
    ram.assign(n, 0);
    for (int i = 0; i < 8; i++) cpu.r[i] = r.u16();
    for (int i = 0; i < 4; i++) cpu.sr[i] = r.u16();
    cpu.ip = r.u16(); cpu.flags = r.u16(); cpu.halted = r.u8();
    r.cpu(z80);
    r.bytes(ram.data(), n);
    r.bytes(volRam, 256); r.bytes(nvram, 256); r.bytes(pram, sizeof pram); r.bytes(zPrivate, sizeof zPrivate);
    z80Mailbox = r.u8(); i88Mailbox = r.u8(); intz80 = r.u8(); int88 = r.u8(); zflip = r.u8(); z80Halted = r.u8();
    diagnostic = r.u8(); irqMask = r.u8(); irqHigh = r.u8();
    usartModeNext = r.u8(); usartCmd = r.u8(); rxData = r.u8(); rxReady = r.u8();
    for (auto& m : divMode) m = r.u8();
    leds = r.u8(); clickOn = r.u8(); bellOn = r.u8(); kbInhibit = r.u8(); repeatOn = r.u8();
    columns = r.u16(); rows = r.u8(); interlaced = r.u8(); is50 = r.u8();
    reverseField = r.u8(); basicAttr = r.u8(); blinkFF = r.u8(); scrollLatch = r.u8(); lastScroll = r.u8(); scrollValid = r.u8(); screenOn = r.u8();
    diskControl = r.u8(); forceReady = r.u8();
    fdc = Fdc();
    fdc.status = r.u8(); fdc.track = r.u8(); fdc.sector = r.u8(); fdc.data = r.u8(); fdc.cmd = r.u8();
    for (int i = 0; i < 4; i++) fdc.headTrack[i] = r.u8();
    kbOut.clear(); keysDown.clear(); repeatKey = -1; txShift = 0; txBufFull = false;
    return r.ok;
}
