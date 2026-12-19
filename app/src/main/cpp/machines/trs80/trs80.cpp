// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "trs80.h"
#include "trs80_font.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr uint32_t WHITE = 0xFFDDE6FF, BLACK = 0xFF0A0A0C;
constexpr uint16_t CSIN = 0x0235, CSHIN = 0x0296;   // ROM: read a tape byte, find the leader and sync
}

Trs80::Trs80(const uint8_t* roms, size_t romLen) : cpu(this) {
    memset(rom1, 0xFF, sizeof rom1);
    memset(rom3, 0xFF, sizeof rom3);
    if (romLen >= sizeof rom1) memcpy(rom1, roms, sizeof rom1);
    if (romLen >= sizeof rom1 + sizeof rom3) memcpy(rom3, roms + sizeof rom1, sizeof rom3);
    for (auto& p : fb) p = BLACK;
    powerOn();
}

void Trs80::powerOn() {
    memset(ram, 0, sizeof ram);
    memset(keys, 0, sizeof keys);
    portFF = portEC = intMask = 0;
    rtcPending = false;
    fdc.reset(); fdc.drive = nullptr; nmiMask = 0; nmiLast = false; fdcWait = false; eiClock = false; eiClockCount = 0;
    fdc.stepCycles = 12000; fdc.settleCycles = 4000;
    typeQueue.clear(); typeTimer = 0;
    frames = 0;
    cmdAtFrame = -1;
    cpu.reset();
}

void Trs80::reset() {
    tapePos = 0;
    cmd.clear();
    powerOn();
}

// ------------------------------------------------------------------ memory, ports

uint8_t Trs80::read(uint16_t a) {
    if (model == MODEL_III) { if (a < 0x3800) return rom3[a]; }
    else {
        if (a < 0x3000) return rom1[a];
        if (diskMode && a >= 0x37E0 && a < 0x37F0) {
            if ((a & 0xFFFC) == 0x37EC) { uint8_t v = fdc.read(a & 3); fdcLines(); return v; }
            if (a < 0x37E4) {                              // interrupt latch: 7 clock, 6 disk
                uint8_t v = uint8_t((eiClock ? 0x80 : 0) | (fdc.intrq ? 0x40 : 0));
                eiClock = false;
                return v;
            }
            if (a == 0x37E8 || a == 0x37E9) return 0x30;   // the printer: ready (not busy, paper, selected, no fault)
            return 0xFF;
        }
        if (a == 0x37E8 || a == 0x37E9) return 0x30;       // (the printer, on the expansion interface or a printer card)
        if (a < 0x3800) return 0xFF;                       // expansion interface not fitted
    }
    if (a < 0x3C00) {
        // Keyboard: each address line A0-A7 selects a row; pressed keys read as 1.
        uint8_t v = 0;
        for (int r = 0; r < 8; r++) if (a & (1 << r)) v |= keys[r];
        return v;
    }
    return ram[a];
}

void Trs80::write(uint16_t a, uint8_t v) {
    if (model != MODEL_III && (a == 0x37E8 || a == 0x37E9)) { printer.put(v); return; }
    if (model != MODEL_III && diskMode && a >= 0x37E0 && a < 0x37F0) {
        if ((a & 0xFFFC) == 0x37EC) { fdc.write(a & 3, v); fdcLines(); }
        else if (a < 0x37E4) driveSelect(v);
        return;
    }
    if (a < 0x3C00) return;
    ram[a] = v;
}

uint8_t Trs80::in(uint16_t port) {
    uint8_t p = port & 0xFF;
    if (serial.enabled && (p & 0xFC) == 0xE8) {
        switch (p & 3) {
            case 0: return uint8_t(0x80 | 0x40 | (serial.carrier ? 0x20 : 0));   // CTS, DSR, CD
            case 1: return 0xFF;                                                // the setting switches
            case 2: return uint8_t((rsAvail ? 0x80 : 0) | 0x40);                // data ready, THRE
            default: rsAvail = false; return rsData;
        }
    }
    if (model == MODEL_III && diskMode) {
        if ((p & 0xFC) == 0xF0) {
            if ((p & 3) == 3) fdcWaitForDrq();
            uint8_t v = fdc.read(p & 3); fdcLines(); return v;
        }
        if (p == 0xE4) return uint8_t(fdc.intrq ? 0x3F : 0xBF);   // NMI status: bit 7 low for the disk
    }
    if (model == MODEL_III) {
        if ((p & 0xFC) == 0xE0) return uint8_t(~(rtcPending ? 0x04 : 0x00));     // interrupt latch
        if ((p & 0xFC) == 0xEC) { rtcPending = false; return 0xFF; }          // acknowledge the clock
        if ((p & 0xFC) == 0xF8) return 0x30;                                  // the printer: ready (not busy, paper, selected, no fault)
        return 0xFF;
    }
    return 0xFF;
}

void Trs80::out(uint16_t port, uint8_t v) {
    uint8_t p = port & 0xFF;
    if (p == 0xFF) portFF = v;
    if (serial.enabled && (p & 0xFC) == 0xE8) {
        if ((p & 3) == 0) rsAvail = false;            // UART reset
        else if ((p & 3) == 1) rsBaud = v;
        else if ((p & 3) == 3) serial.send(v);
    }
    if (model == MODEL_III && diskMode) {
        if ((p & 0xFC) == 0xF0) {
            if ((p & 3) == 3) fdcWaitForDrq();
            fdc.write(p & 3, v); fdcLines(); return;
        }
        if (p == 0xF4) { driveSelect(v); return; }
        if (p == 0xE4) { nmiMask = v; fdcLines(); return; }
    }
    if (model == MODEL_III) {
        if ((p & 0xFC) == 0xE0) intMask = v;
        if ((p & 0xFC) == 0xEC) portEC = v;
        if ((p & 0xFC) == 0xF8) printer.put(v);                                // the printer
    }
}

int Trs80::level() const {
    switch (portFF & 3) {
        case 1: return 1;
        case 2: return -1;
        default: return 0;
    }
}

// A byte from the modem at the receive rate (the BR1941's low nibble).
void Trs80::rsTick(int n) {
    if (rsRxTime > 0) { rsRxTime -= n; return; }
    if (rsAvail || !serial.pending()) return;
    static const double RATE[16] = {50, 75, 110, 134.5, 150, 300, 600, 1200, 1800, 2000, 2400, 3600, 4800, 7200, 9600, 19200};
    rsData = serial.take();
    rsAvail = true;
    rsRxTime = clock() * 10.0 / RATE[rsBaud & 15];
}

// ------------------------------------------------------------------ video

void Trs80::render() {
    const uint8_t* font = model == MODEL_III ? TRS80_CG4 : TRS80_CG2;
    int dots = model == MODEL_III ? 8 : 6;
    bool alt = model == MODEL_III && !(portEC & 0x08);     // katakana unless bit 3 is set
    bool w = wide();
    for (int row = 0; row < 16; row++) {
        for (int col = 0; col < 64; col++) {
            int src = w ? (col & ~1) : col;
            uint8_t c = ram[0x3C00 + row * 64 + src];
            int glyph = -1;
            if (c < 128) glyph = c;
            else if (c >= 192) glyph = model == MODEL_III ? (alt ? 192 : 128) + (c & 63) : -1;
            for (int line = 0; line < 12; line++) {
                uint32_t* out = fb + (16 + row * 12 + line) * W + 16 + col * 8;
                for (int x = 0; x < 8; x++) {
                    // Model I characters are six dots wide, spread over eight pixels.
                    int sx = w ? ((col & 1) * 8 + x) / 2 : x;
                    int dot = model == MODEL_III ? sx : sx * 6 / 8;
                    bool on;
                    if (glyph < 0) {
                        int band = line / 4, half = dot < dots / 2 ? 0 : 1;
                        on = c & (1 << (band * 2 + half));
                    } else {
                        on = font[glyph * 12 + line] & (1 << dot);
                    }
                    out[x] = on ? WHITE : BLACK;
                }
            }
        }
    }
}

// ------------------------------------------------------------------ tape

void Trs80::ret() {
    cpu.PC = uint16_t(read(cpu.SP) | (read(uint16_t(cpu.SP + 1)) << 8));
    cpu.SP += 2;
}

bool Trs80::tapeTrap() {
    // Writing: the ROM's leader-and-sync (&0287) and write-a-byte (&0264)
    // routines put their bytes on the end of the tape, as a .CAS has them.
    if (cpu.PC == 0x0287) {
        tape.insert(tape.end(), 255, uint8_t(0x00));
        tape.push_back(0xA5);
        tapePos = tape.size(); tapeDirty = true;
        ret();
        return true;
    }
    if (cpu.PC == 0x0264) {
        tape.push_back(cpu.A);
        tapePos = tape.size(); tapeDirty = true;
        ret();
        return true;
    }
    if (tape.empty()) return false;
    // The Model III enters its leader routine at &0243 (from &0293 or &0296).
    bool leader = cpu.PC == CSHIN || (model == MODEL_III && cpu.PC == 0x0243);
    if (leader) {
        // Skip the leader (zeros at 500 baud, &55 at 1500) and take the sync byte.
        size_t p = tapePos;
        while (p < tape.size() && (tape[p] == 0x00 || tape[p] == 0x55)) p++;
        if (p < tape.size() && (tape[p] == 0xA5 || tape[p] == 0x7F)) p++;
        else {
            while (p < tape.size() && tape[p] != 0xA5) p++;
            if (p < tape.size()) p++;
        }
        if (p > tape.size()) p = tape.size();
        tapePos = p;
        ram[0x3C3E] = ram[0x3C3F] = '*';                   // the ROM's two stars
        if (model == MODEL_III) { ram[0x420E] = 0x03; ram[0x420F] = 0x32; }   // byte reader: low speed
        ret();
        return true;
    }
    if (cpu.PC == CSIN && tapePos < tape.size()) {
        cpu.A = tape[tapePos++];
        ret();
        return true;
    }
    return false;
}

void Trs80::loadCmd() {
    // /CMD records: 1 = load block, 2 = entry address, 5 = name, others skipped.
    size_t p = 0;
    uint16_t entry = 0;
    while (p + 2 <= cmd.size()) {
        uint8_t type = cmd[p], len = cmd[p + 1];
        p += 2;
        if (type == 0x01) {
            int n = len < 3 ? len + 256 : len;
            if (p + n > cmd.size()) break;
            uint16_t addr = uint16_t(cmd[p] | (cmd[p + 1] << 8));
            for (int i = 2; i < n; i++) write(uint16_t(addr + i - 2), cmd[p + i]);
            p += n;
        } else if (type == 0x02) {
            if (p + 2 > cmd.size()) break;
            entry = uint16_t(cmd[p] | (cmd[p + 1] << 8));
            break;
        } else {
            p += len;
        }
    }
    if (entry) cpu.PC = entry;
}

// ------------------------------------------------------------------ keyboard

void Trs80::setKey(int key, bool down) {
    if (key < 0 || key >= 64) return;
    if (down) keys[key >> 3] |= 1 << (key & 7); else keys[key >> 3] &= ~(1 << (key & 7));
}

namespace {
int charKey(char ch, bool& shift) {
    static const char* ROWS[7] = {"@ABCDEFG", "HIJKLMNO", "PQRSTUVW", "XYZ\x01\x01\x01\x01\x01", "01234567", "89:;,-./",
                                  "\r\x01\x01\x01\x01\x01\x01 "};
    static const char* SHIFTED = "!\"#$%&'()*+<=>?";
    static const char* BASE = "123456789:;,-./";
    shift = false;
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch == '\n') ch = '\r';
    for (int i = 0; SHIFTED[i]; i++) if (SHIFTED[i] == ch) { shift = true; ch = BASE[i]; break; }
    for (int r = 0; r < 7; r++) for (int c = 0; c < 8; c++) if (ROWS[r][c] == ch && ch != 1) return r * 8 + c;
    return -1;
}
}

void Trs80::typeStep() {
    if (typeQueue.empty() || frames < typeAtFrame) return;
    if (typeQueue[0] == '\x01') { typeQueue.erase(0, 1); typeAtFrame = frames + 60; return; }   // a pause
    bool sh;
    int k = charKey(typeQueue[0], sh);
    if (typeTimer == 0) { if (sh) setKey(KEY_SHIFT, true); if (k >= 0) setKey(k, true); }
    if (typeTimer == 4) { if (k >= 0) setKey(k, false); if (sh) setKey(KEY_SHIFT, false); }
    if (++typeTimer >= 8) {
        typeTimer = 0;
        if (typeQueue[0] == '\r') typeAtFrame = frames + 20;
        typeQueue.erase(0, 1);
    }
}

// ------------------------------------------------------------------ disks

void Trs80::driveSelect(uint8_t v) {
    int d = (v & 1) ? 0 : (v & 2) ? 1 : (v & 4) ? 2 : (v & 8) ? 3 : -1;
    fdc.drive = (d >= 0 && disks[d].present()) ? &disks[d] : nullptr;
    if (model == MODEL_III) {
        fdc.side = (v >> 4) & 1;
        fdcWait = v & 0x40;
        fdc.cyclesPerByte = (v & 0x80) ? 65 : 130;          // 32 / 64 us at 2.03 MHz
    } else {
        fdc.side = 0;
        fdc.cyclesPerByte = 113;                           // single density at 1.77 MHz
    }
}

// The Model III's NMI: INTRQ, when the mask (port E4 bit 7) lets it through.
void Trs80::fdcLines() {
    if (model != MODEL_III) return;
    bool n = fdc.intrq && (nmiMask & 0x80);
    if (n && !nmiLast) nmiPending = true;               // taken between instructions
    nmiLast = n;
}

// With WAIT enabled (port F4 bit 6) the Model III holds the CPU on the data
// port until the controller has a byte (or has finished).
void Trs80::fdcWaitForDrq() {
    if (!fdcWait) return;
    for (int guard = 0; guard < 200000 && fdc.busy() && !fdc.drq; guard++) fdc.tick(16);
    fdcWait = false;
}

// JV1: 10 single density sectors of 256 a track, from 0, the directory (track
// 17) marked deleted. JV3: a table of every sector (track, sector, flags) and
// then their data.
bool Trs80::insertDisk(const uint8_t* d, size_t len, std::string& err) {
    WdDisk k;
    k.data.assign(d, d + len);
    bool jv3 = false;
    if (len > 8704 && len % 2560 != 0) jv3 = true;
    else if (len > 8704) {
        // a JV3 header starts with plausible entries (track, sector, flags)
        int good = 0;
        for (int i = 0; i < 16; i++) { uint8_t t = d[i * 3]; if (t == 0 || (t < 96 && d[i * 3 + 1] < 32)) good++; }
        jv3 = good == 16 && d[1] != d[4];
    }
    if (jv3) {
        long off = 2901 * 3 + 1;
        for (int i = 0; i < 2901; i++) {
            uint8_t t = d[i * 3], s = d[i * 3 + 1], f = d[i * 3 + 2];
            static const int SIZE[4] = {256, 128, 1024, 512};
            int size = SIZE[f & 3];
            if (t == 0xFF) { off += SIZE[(f & 3) ^ 1]; continue; }
            bool dd = f & 0x80;
            int dam = f & 0x60;
            bool deleted = dd ? dam == 0x60 : (dam == 0x20 || dam == 0x60);
            if (off + size <= long(len)) k.secs.push_back({t, (f & 0x10) ? 1 : 0, s, size, off, deleted});
            off += size;
        }
        if (k.secs.empty()) { err = "That JV3 disk has no sectors"; return false; }
    } else {
        if (len < 2560 || len % 256) { err = "That isn't a TRS-80 disk image (JV1 or JV3)"; return false; }
        k.sectors = 10; k.secSize = 256; k.firstSector = 0; k.sides = 1;
        k.tracks = int(len / 2560);
        k.deletedTrack = 17;
    }
    disks[0] = std::move(k);
    diskMode = true;
    return true;
}

// ------------------------------------------------------------------ frame

int Trs80::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    typeStep();
    if (cmdAtFrame >= 0 && frames >= cmdAtFrame) { cmdAtFrame = -1; loadCmd(); }
    int perFrame = clock() / 60;
    if (model == MODEL_III && (frames & 1) == 0) rtcPending = true;   // 30 Hz clock
    const double perCycle = double(SAMPLE_RATE) / clock();
    int done = 0;
    while (done < perFrame) {
        int n;
        if (tapeTrap()) n = 20;
        else n = cpu.step();
        if (model == MODEL_III && rtcPending && (intMask & 0x04)) n += cpu.interrupt();
        if (diskMode) {
            fdc.tick(n); fdcLines();
            if (nmiPending) { nmiPending = false; n += cpu.nmi(); }
            if (model != MODEL_III) {
                // the Expansion Interface's 40 Hz clock, and the disk's INTRQ, on INT
                eiClockCount += n;
                if (eiClockCount >= clock() / 40) { eiClockCount -= clock() / 40; eiClock = true; }
                if (eiClock || fdc.intrq) n += cpu.interrupt();
            }
        }
        if (serial.enabled) rsTick(n);
        done += n;
        sampleAcc += n * perCycle;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            double x = level() * 9000.0;
            double o = x - dcIn + 0.997 * dcOut;
            dcIn = x; dcOut = o;
            if (audioN < audioMax) audioOut[audioN++] = int16_t(o);
        }
    }
    frames++;
    render();
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ loading

bool Trs80::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    // Both models first ask questions at start-up (Model III: Cass?, both: Memory Size?).
    std::string answers = model == MODEL_III ? "\r\x01\r\x01\x01" : "\r\x01\x01";
    if (ext == "dsk" || ext == "jv1" || ext == "jv3") {
        if (!insertDisk(data, len, err)) return false;
        if (autoStart) powerOn();                           // the ROM boots the disk in drive 0
        return true;
    }
    if (ext == "cas") {
        tape.assign(data, data + len);
        tapePos = 0;
        tapeDirty = false;
        if (autoStart) {
            powerOn();
            size_t p = 0;
            while (p < len && (data[p] == 0x00 || data[p] == 0x55)) p++;
            if (p < len && (data[p] == 0xA5 || data[p] == 0x7F)) p++;
            bool system = p < len && data[p] == 0x55;
            std::string q = answers;
            if (system) {
                std::string name;
                for (size_t i = p + 1; i < p + 7 && i < len && data[i] > ' ' && data[i] < 0x7F; i++) name += char(data[i]);
                q += "SYSTEM\r" + name + "\r\x01\x01/\r";
            } else {
                q += "CLOAD\r\x01\x01RUN\r";
            }
            typeQueue = q;
            typeAtFrame = 60;
        }
        return true;
    }
    if (ext == "cmd") {
        if (len < 4) { err = "That program file is empty"; return false; }
        cmd.assign(data, data + len);
        powerOn();
        typeQueue = answers;
        typeAtFrame = 60;
        cmdAtFrame = 200;
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

void Trs80::setOption(int id, int value) {
    if (id == OPT_MODEL) {
        int m = value == MODEL_III ? MODEL_III : MODEL_I;
        if (m != model) { model = m; powerOn(); }
    }
}

int Trs80::getOption(int id) const {
    if (id == OPT_TAPE_MODIFIED) return tapeDirty ? 1 : 0;
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return disks[0].present();
        case OPT_DISK_MODIFIED: return disks[0].dirty;
        case OPT_DRIVE_BUSY: return diskMode && fdc.busy();
        default: return 0;
    }
}

// ------------------------------------------------------------------ snapshots

std::vector<uint8_t> Trs80::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_TRS80);
    w.u8(uint8_t(model));
    w.u8(cpu.A); w.u8(cpu.F); w.u16(cpu.BC); w.u16(cpu.DE); w.u16(cpu.HL);
    w.u8(cpu.A_); w.u8(cpu.F_); w.u16(cpu.BC_); w.u16(cpu.DE_); w.u16(cpu.HL_);
    w.u16(cpu.IX); w.u16(cpu.IY); w.u16(cpu.SP); w.u16(cpu.PC);
    w.u8(cpu.I); w.u8(cpu.R); w.u8(cpu.iff1); w.u8(cpu.iff2); w.u8(cpu.im); w.u8(cpu.halted);
    w.bytes(ram + 0x3C00, 0x10000 - 0x3C00);
    w.u8(portFF); w.u8(portEC); w.u8(intMask); w.u8(rtcPending);
    w.u32(uint32_t(tapePos));
    return w.v;
}

bool Trs80::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_TRS80) return false;
    model = r.u8();
    cpu.A = r.u8(); cpu.F = r.u8(); cpu.BC = r.u16(); cpu.DE = r.u16(); cpu.HL = r.u16();
    cpu.A_ = r.u8(); cpu.F_ = r.u8(); cpu.BC_ = r.u16(); cpu.DE_ = r.u16(); cpu.HL_ = r.u16();
    cpu.IX = r.u16(); cpu.IY = r.u16(); cpu.SP = r.u16(); cpu.PC = r.u16();
    cpu.I = r.u8(); cpu.R = r.u8(); cpu.iff1 = r.u8(); cpu.iff2 = r.u8(); cpu.im = r.u8(); cpu.halted = r.u8();
    r.bytes(ram + 0x3C00, 0x10000 - 0x3C00);
    portFF = r.u8(); portEC = r.u8(); intMask = r.u8(); rtcPending = r.u8();
    tapePos = std::min<size_t>(r.u32(), tape.size());
    memset(keys, 0, sizeof keys);
    typeQueue.clear();
    return r.ok;
}
