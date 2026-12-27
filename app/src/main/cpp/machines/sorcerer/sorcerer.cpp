// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sorcerer.h"
#include <algorithm>
#include <cstring>

namespace {

constexpr int K(int row, int bit) { return row * 8 + bit; }
// The matrix, for typing: each character's key; the second of each pair needs SHIFT.
struct Pair { char plain, shifted; int key; };
const Pair PAIRS[] = {
    {'1', '!', K(2, 4)}, {'2', '"', K(3, 4)}, {'3', '#', K(4, 4)}, {'4', '$', K(4, 3)}, {'5', '%', K(5, 4)}, {'6', '&', K(6, 4)},
    {'7', '\'', K(7, 4)}, {'8', '(', K(8, 4)}, {'9', ')', K(8, 3)}, {'0', 0, K(9, 4)}, {';', '+', K(9, 2)}, {'.', '>', K(9, 1)},
    {'/', '?', K(9, 0)}, {':', '*', K(10, 4)}, {'[', '{', K(10, 3)}, {']', '}', K(10, 2)}, {'@', '`', K(10, 1)}, {'\\', '|', K(10, 0)},
    {'-', '=', K(11, 4)}, {'^', '~', K(11, 3)}, {'\r', 0, K(11, 1)}, {'_', 0x7F, K(11, 0)}, {' ', 0, K(1, 2)}, {',', '<', K(8, 0)},
};
const int LETTERS[26] = {K(2, 2), K(5, 0), K(3, 0), K(3, 1), K(4, 2), K(4, 0), K(5, 2), K(6, 2), K(7, 1), K(7, 2), K(7, 0), K(8, 1), K(6, 0),
                         K(6, 1), K(8, 2), K(9, 3), K(2, 3), K(4, 1), K(3, 2), K(5, 3), K(7, 3), K(5, 1), K(3, 3), K(2, 0), K(6, 3), K(2, 1)};

constexpr int BYTE_T = Sorcerer::CLOCK / 1200 * 11;          // a byte at 1200 baud: 11 bits
constexpr int SECTOR_T = Sorcerer::CLOCK / 5 / 16;           // 300 rpm, 16 sectors

}  // namespace

Sorcerer::Sorcerer(const uint8_t* roms, size_t len) : cpu(this) {
    memcpy(rom, roms, std::min(len, sizeof rom));
    reset();
}

void Sorcerer::reset() {
    cpu.reset();
    shadow = true;
    fe = 0; dac = 0x80; asked = 0;
    memset(keys, 0, sizeof keys);
    dav = false; tapeWait = serWait = 0;
    drive = -1; sector = sectorT = at = motorT = 0;
    newSector = ready = writing = false;
    discs = false;
    for (auto& d : disc) discs = discs || !d.empty();
    typeKey = -1;
    pacHidden = programWait = 0;
}

// ------------------------------------------------------------------ memory and ports

uint8_t Sorcerer::read(uint16_t a) {
    if (a < 0x1000) return shadow ? rom[a] : ram[a];
    if (a < 0xBC00) return ram[a];
    if (a < 0xC000) {
        if (!discs) return ram[a];
        return a < 0xBD00 ? rom[0x1400 + (a & 0xFF)] : a >= 0xBE00 && a < 0xBF00 ? discRead(a & 3) : 0xFF;
    }
    if (a < 0xE000) { const uint8_t* p = pac(); return p ? p[a - 0xC000] : 0xFF; }
    if (a < 0xF000) { shadow = false; return rom[a - 0xE000]; }
    if (a >= 0xF800 && a < 0xFC00) return rom[0x1000 + a - 0xF800];
    return ram[a];
}

void Sorcerer::write(uint16_t a, uint8_t v) {
    if (a >= 0xBC00 && a < 0xC000 && discs) { if (a >= 0xBE00 && a < 0xBF00) discWrite(a & 3, v); return; }
    if ((a >= 0xC000 && a < 0xF000) || (a >= 0xF800 && a < 0xFC00)) return;
    ram[a] = v;
}

uint8_t Sorcerer::in(uint16_t port) {
    switch (port & 0xFF) {
        case 0xFC: dav = false; return rx;
        case 0xFD: return uint8_t(0xE1 | (dav ? 2 : 0));             // it can always take another byte
        case 0xFE: {
            // bits 6 and 7: the parallel port's handshakes; 5: low in the vertical blanking
            bool blank = lineT >= FRAME * 240 / 262;
            return uint8_t(0xC0 | (blank ? 0 : 0x20) | (~(keys[fe & 15] | ((fe & 15) == 0 && lock ? 1 << KEY_LOCK : 0)) & 0x1F));
        }
        case 0xFF: asked = 1; return 0x7F;                        // (bit 7: the printer isn't busy)
        default: return 0xFF;
    }
}

void Sorcerer::out(uint16_t port, uint8_t v) {
    switch (port & 0xFF) {
        case 0xFC:
            if (fe & 0x80) serial.send(v);
            else if (fe & 0x30) { tape.push_back(v); tapePos = tape.size(); tapeDirty = true; }       // recording goes on the end
            break;
        case 0xFE: fe = v; break;
        case 0xFF:
            // the monitor's printer routine lowers bit 7 over each character; a program's own writes are sound
            // (and the plain parallel output, SET O=P, just writes each character). Other programs' printing asks
            // whether it's busy first, then write the character with bit 7 up and down (a sound's next value would be a
            // chance match)
            if (cpu.PC >= 0xE000 && cpu.PC < 0xF000) { if (cpu.PC < 0xE800 || ((par & 0x80) && !(v & 0x80))) printer.put(v & 0x7F); }
            else {
                if (asked == 2 && v == (par & 0x7F)) printer.put(v);
                dac = v;
            }
            asked = asked == 1 && (v & 0x80) ? 2 : 0;
            par = v;
            break;
    }
}

void Sorcerer::uartTick(int t) {
    if (fe & 0x80) {
        if (serWait > 0) serWait -= t;
        else if (!dav && serial.pending()) { rx = serial.take(); dav = true; serWait = (fe & 0x40) ? BYTE_T : 4 * BYTE_T; }
        return;
    }
    if (!motor() || !tapeOn || tapePos >= tape.size()) return;
    tapeWait += t;
    if (fastLoad ? dav || tapeWait < 200 : tapeWait < ((fe & 0x40) ? BYTE_T : 4 * BYTE_T)) return;
    tapeWait = 0;
    rx = tape[tapePos++];
    dav = true;
}

// ------------------------------------------------------------------ the Micropolis discs

uint8_t Sorcerer::discRead(int reg) {
    bool on = drive >= 0 && motorT > 0;
    if (on) motorT = 8 * CLOCK;
    if (reg == 0) {                                                  // the sector, bit 7 as each arrives
        if (!on) return 0;
        uint8_t v = uint8_t(sector | (newSector ? 0x80 : 0));
        newSector = false;
        return v;
    }
    if (reg == 1) return !on ? 0x40 : uint8_t(drive | 0x20 | (track[drive] == 0 ? 0x08 : 0) | (ready ? 0x80 : 0));
    if (!on || at >= SECTOR) return 0;
    return disc[drive][size_t((track[drive] * SECTORS + sector) * SECTOR + at++)];
}

void Sorcerer::discWrite(int reg, uint8_t v) {
    if (reg >= 2) {
        if (drive < 0 || motorT <= 0 || at >= SECTOR || !writing) return;
        uint8_t& b = disc[drive][size_t((track[drive] * SECTORS + sector) * SECTOR + at++)];
        if (b != v) { b = v; modified[drive] = true; }
        return;
    }
    auto settle = [&] { at = SECTOR; ready = newSector = writing = false; sectorT = 0; };
    switch (v >> 5) {
        case 1:                                                      // select a drive
            drive = v & 3;
            if (disc[drive].empty()) { drive = -1; break; }
            if (motorT <= 0) settle();
            motorT = 8 * CLOCK;
            break;
        case 3:                                                      // step in or out
            if (drive < 0) break;
            track[drive] = std::clamp(track[drive] + (v & 1 ? 1 : -1), 0, TRACKS - 1);
            settle();
            break;
        case 4: writing = true; break;                               // write this sector
        case 5: writing = false; break;                              // reset
    }
}

void Sorcerer::discTick(int t) {
    if (drive < 0 || motorT <= 0) return;
    if (disc[drive].empty()) { drive = -1; return; }
    motorT -= t;
    sectorT += t;
    if (sectorT < SECTOR_T) return;
    if (at > 0 && at < SECTOR && sectorT < 2 * SECTOR_T) return;     // let a sector being read or written finish
    sectorT = 0;
    sector = (sector + 1) % SECTORS;
    at = 0;
    newSector = ready = true;
    writing = false;
}

bool Sorcerer::driveLoad(int d, const uint8_t* data, size_t len, const std::string&, std::string& err) {
    if (!ok(d)) { err = "The Sorcerer has four drives"; return false; }
    if (len != size_t(DISC)) { err = "Not a Sorcerer (Micropolis) disc: 332,640 bytes, 77 tracks of 16 sectors"; return false; }
    disc[d].assign(data, data + len);
    modified[d] = false;
    return true;
}

// ------------------------------------------------------------------ keys

void Sorcerer::setKey(int key, bool down) {
    if (key == KEY_RESET) { if (down) reset(); return; }
    if (key < 0 || key >= 128 || (key & 7) > 4) return;
    if (key == KEY_LOCK) { if (down) lock = !lock; return; }          // it stays down until pressed again
    uint8_t bit = uint8_t(1 << (key & 7));
    if (down) keys[key >> 3] |= bit; else keys[key >> 3] &= uint8_t(~bit);
}

void Sorcerer::typeStep() {
    if (motor()) { typeWait = 20; return; }                          // after the tape has stopped
    if (typeWait > 0) { typeWait--; return; }
    if (typeKey >= 0 && typeDown) {
        setKey(typeKey, false);
        if (typeShift) setKey(KEY_SHIFT, false);
        typeWait = typeKey == K(11, 1) ? 20 : 2;
        typeKey = -1;
        return;
    }
    while (typeKey < 0 && !typeQueue.empty()) {
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        int key = -1;
        typeShift = false;
        if (c >= 'a' && c <= 'z') key = LETTERS[c - 'a'];
        else if (c >= 'A' && c <= 'Z') { key = LETTERS[c - 'A']; typeShift = true; }
        else for (auto& p : PAIRS) {
            if (p.plain == c) key = p.key;
            else if (p.shifted && p.shifted == c) { key = p.key; typeShift = true; }
        }
        if (key < 0) continue;
        typeKey = key;
        typeDown = false;
        if (typeShift) { setKey(KEY_SHIFT, true); typeWait = 2; return; }
        break;
    }
    if (typeKey >= 0) { setKey(typeKey, true); typeDown = true; typeWait = 3; }
}

// ------------------------------------------------------------------ running

int Sorcerer::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    if (typeKey >= 0 || !typeQueue.empty()) typeStep();
    if (pacHidden > 0) pacHidden--;
    if (programWait > 0 && --programWait == 0) startProgram();
    int n = 0;
    while (lineT < FRAME) {
        int t = cpu.step();
        lineT += t;
        uartTick(t);
        if (discs) discTick(t);
        sampleAcc += t * (double(SAMPLE_RATE) / CLOCK);
        while (sampleAcc >= 1) {
            sampleAcc -= 1;
            double x = (dac - 128) * 90.0, o = x - dcIn + 0.998 * dcOut;
            dcIn = x; dcOut = o;
            if (n < maxSamples) audio[n++] = int16_t(std::clamp(o, -32000.0, 32000.0));
        }
    }
    lineT -= FRAME;
    frames++;
    std::fill(pixels, pixels + W * H, 0xFF000000u);
    for (int row = 0; row < 30; row++) for (int col = 0; col < 64; col++) {
        int ch = ram[0xF080 + row * 64 + col];
        const uint8_t* g = ch < 128 ? rom + 0x1000 + ch * 8 : ram + 0xF800 + ch * 8;
        for (int y = 0; y < 8; y++) {
            uint8_t b = g[y];
            if (!b) continue;
            uint32_t* o = pixels + (TOP + row * 8 + y) * W + LEFT + col * 8;
            for (int x = 0; x < 8; x++) if (b & (0x80 >> x)) o[x] = 0xFFFFFFFFu;
        }
    }
    return n;
}

std::string Sorcerer::textForTest() const {
    std::string s;
    for (int r = 0; r < 30; r++) {
        std::string l;
        for (int c = 0; c < 64; c++) { uint8_t v = ram[0xF080 + r * 64 + c]; l += v < 0x20 || v >= 0x7F ? ' ' : char(v); }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ loading

int Sorcerer::tapeLoadsAt() const {
    // the leader (zeroes, then 01) and the header: name (5), 55h, type, length, load address, start address
    size_t i = 0;
    while (i < tape.size() && tape[i] != 1) i++;
    return i + 12 < tape.size() ? tape[i + 10] | tape[i + 11] << 8 : -1;
}

bool Sorcerer::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    auto startWith = [&](const std::string& cmd, bool toBasic) {
        std::fill(ram, ram + 0xE000, 0);
        reset();
        // a PAC starts by itself: for the monitor, it isn't seen until the monitor has started
        typeQueue = cmd;
        typeWait = toBasic ? 210 : 100;
        pacHidden = toBasic ? 0 : 90;
    };
    const bool basic = ownPac.empty() && model == BASIC;
    if (ext == "dsk") {
        if (!driveLoad(0, data, len, ext, err)) return false;
        if (autoStart) startWith("GO BC00\r", false);
        return true;
    }
    if (ext == "tape" || ext == "tap") {
        if (len < 32) { err = "Not a Sorcerer tape"; return false; }
        tape.assign(data, data + len);
        tapePos = 0; tapeDirty = false; tapeOn = true;
        // BASIC's programs start at 01D5h; anything else is the monitor's to load and go
        if (autoStart) { bool b = basic && tapeLoadsAt() == 0x1D5; startWith(b ? "CLOAD\rRUN\r" : "LOG\r", b); }
        return true;
    }
    if (ext == "rom") {
        if (len < 0x400 || len > 0x2000) { err = "A Sorcerer ROM PAC is up to 8K"; return false; }
        ownPac.assign(data, data + len);
        ownPac.resize(0x2000, 0xFF);
        reset();
        return true;
    }
    if (ext == "bin") {
        // the file it was saved from: 7 bytes, its name to 1Ah, then where it runs, starts and ends
        size_t i = 7;
        while (i < len && data[i] != 0x1A) i++;
        auto w = [&](size_t k) { return size_t(data[k] | data[k + 1] << 8); };
        if (i + 8 > len || w(i + 5) < w(i + 3) || w(i + 5) - w(i + 3) >= len - i - 7 + 1) { err = "Not a Sorcerer program (.BIN)"; return false; }
        if (w(i + 3) == 0x1D5 && !basic) { err = "This program needs the BASIC ROM PAC"; return false; }
        startWith("", basic);
        program.assign(data + i + 1, data + len);
        programWait = basic ? 210 : 100;
        return true;
    }
    if (ext == "snp") {
        // a snapshot: the Z80's registers, then all 64K
        if (len != 0x1001C) { err = "Not a Sorcerer snapshot (.SNP, 65,564 bytes)"; return false; }
        const uint8_t* h = data;
        const uint8_t* m = data + 28;
        auto w = [&](int i) { return uint16_t(h[i] | h[i + 1] << 8); };
        reset();
        memcpy(ram, m, 0xC000);
        memcpy(ram + 0xF000, m + 0xF000, 0x800);
        memcpy(ram + 0xFC00, m + 0xFC00, 0x400);
        shadow = false;
        cpu.I = h[0]; cpu.HL_ = w(1); cpu.DE_ = w(3); cpu.BC_ = w(5); cpu.F_ = h[7]; cpu.A_ = h[8];
        cpu.HL = w(9); cpu.DE = w(11); cpu.BC = w(13); cpu.IY = w(15); cpu.IX = w(17);
        cpu.iff1 = h[19] & 2; cpu.iff2 = h[19] & 4; cpu.R = h[20]; cpu.F = h[21]; cpu.A = h[22];
        cpu.SP = w(23); cpu.im = h[25]; cpu.PC = w(26);
        return true;
    }
    err = "The Sorcerer takes discs (.DSK), tapes (.TAPE), snapshots (.SNP), programs (.BIN) and ROM PACs (.ROM)";
    return false;
}

void Sorcerer::startProgram() {
    auto w = [&](size_t k) { return uint16_t(program[k] | program[k + 1] << 8); };
    uint16_t run = w(0), from = w(2), to = w(4);
    for (size_t k = 0; k + 6 < program.size() && from + k <= to; k++) write(uint16_t(from + k), program[k + 6]);
    if (from == 0x1D5 && pac()) {
        // a BASIC program: tell BASIC where it ends, then tidy up as CLOAD does
        ram[0x1B7] = uint8_t(to); ram[0x1B8] = uint8_t(to >> 8);
        static const uint8_t STUB[] = {0xCD, 0x26, 0xC4, 0x21, 0xD4, 0x01, 0x36, 0x00, 0xC3, 0x89, 0xC6};
        memcpy(ram + 0xF01F, STUB, sizeof STUB);
        cpu.PC = 0xF01F; cpu.halted = false;
        if (run == 0xC858) { typeQueue = "RUN\r"; typeWait = 20; }
    } else if (run && run != 0xFFFF) { cpu.PC = run; cpu.halted = false; }
    program.clear();
}

// ------------------------------------------------------------------ options and state

void Sorcerer::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) fastLoad = value != 0;
    if (id == OPT_MODEL && value >= BASIC && value <= NO_PAC && (value != model || !ownPac.empty())) {
        model = value;
        ownPac.clear();
        std::fill(ram, ram + sizeof ram, 0);
        reset();
    }
}

int Sorcerer::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_FAST_LOAD: return fastLoad;
        case OPT_DISK_LOADED: return driveLoaded(0);
        case OPT_DISK_MODIFIED: return modified[0];
        case OPT_DRIVE_BUSY: return drive >= 0 && motorT > 7 * CLOCK;
        case OPT_TAPE_MODIFIED: return tapeDirty;
        default: return 0;
    }
}

void Sorcerer::io(StateIO& s) {
    s.v(model); s.bytes(ownPac, 0x2000);
    s.v(cpu.A); s.v(cpu.F); s.v(cpu.BC); s.v(cpu.DE); s.v(cpu.HL); s.v(cpu.A_); s.v(cpu.F_); s.v(cpu.BC_); s.v(cpu.DE_); s.v(cpu.HL_);
    s.v(cpu.IX); s.v(cpu.IY); s.v(cpu.SP); s.v(cpu.PC); s.v(cpu.WZ); s.v(cpu.I); s.v(cpu.R);
    s.v(cpu.iff1); s.v(cpu.iff2); s.v(cpu.halted); s.v(cpu.im); s.v(cpu.eiDelay);
    s.sparse(ram, sizeof ram);
    s.v(shadow); s.v(pacHidden); s.v(fe); s.v(dac); s.v(par); s.v(lock); s.v(lineT);
    uint32_t pos = uint32_t(tapePos); s.v(pos); tapePos = std::min(size_t(pos), tape.size());
    s.v(tapeWait); s.v(tapeOn); s.v(dav); s.v(rx);
    s.v(discs); s.v(drive); s.arr(track); s.v(sector); s.v(sectorT); s.v(at); s.v(motorT); s.v(newSector); s.v(ready); s.v(writing);
}

std::vector<uint8_t> Sorcerer::saveState() {
    std::vector<uint8_t> out = {'S', 'O', 'R', 'C', 1};
    StateIO s(out);
    io(s);
    return out;
}

bool Sorcerer::loadState(const uint8_t* data, size_t len) {
    if (len < 5 || memcmp(data, "SORC\x01", 5) != 0) return false;
    StateIO s(data + 5, len - 5);
    io(s);
    bool good = s.ok && model >= BASIC && model <= NO_PAC && drive >= -1 && drive < 4 && sector >= 0 && sector < SECTORS && at >= 0 && at <= SECTOR && lineT >= 0 && lineT < FRAME;
    for (int t : track) good = good && t >= 0 && t < TRACKS;
    if (!ownPac.empty()) ownPac.resize(0x2000, 0xFF);
    if (!good) { model = BASIC; ownPac.clear(); lineT = 0; memset(track, 0, sizeof track); reset(); return false; }
    if (drive >= 0 && disc[drive].empty()) drive = -1;
    memset(keys, 0, sizeof keys);
    typeQueue.clear(); typeKey = -1;
    programWait = 0;
    return true;
}
