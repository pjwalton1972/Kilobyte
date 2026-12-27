// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "s100.h"
#include "s100font.h"
#include <algorithm>
#include <cstring>

// The disc boot loader at FF00h (our own: see s100.h). Selects drive 0, loads
// the head, steps out to track 0, then reads the even sectors and the odd
// ones of each track in turn, copying each one's 128 data bytes (after its
// 3-byte header) upwards from 0000h until 5C00h, and starts it.
static const uint8_t BOOT[] = {
    0xF3, 0x31, 0x00, 0xFE, 0xAF, 0xD3, 0x08, 0x3E, 0x04, 0xD3, 0x09, 0xDB, 0x08, 0xE6, 0x40, 0xCA,
    0x20, 0xFF, 0xDB, 0x08, 0xE6, 0x02, 0xC2, 0x12, 0xFF, 0x3E, 0x02, 0xD3, 0x09, 0xC3, 0x0B, 0xFF,
    0x11, 0x00, 0x00, 0x06, 0x00, 0x21, 0x00, 0xFE, 0x0E, 0x86, 0xDB, 0x09, 0x1F, 0xDA, 0x2A, 0xFF,
    0xE6, 0x1F, 0xB8, 0xC2, 0x2A, 0xFF, 0xDB, 0x08, 0xB7, 0xFA, 0x36, 0xFF, 0xDB, 0x0A, 0x77, 0x23,
    0x0D, 0xC2, 0x36, 0xFF, 0x21, 0x03, 0xFE, 0x0E, 0x80, 0x7E, 0x12, 0x23, 0x13, 0x0D, 0xC2, 0x49,
    0xFF, 0x7A, 0xFE, 0x5C, 0xD2, 0x74, 0xFF, 0x04, 0x04, 0x78, 0xFE, 0x20, 0xDA, 0x25, 0xFF, 0x06,
    0x01, 0xCA, 0x25, 0xFF, 0xDB, 0x08, 0xE6, 0x02, 0xC2, 0x64, 0xFF, 0x3E, 0x01, 0xD3, 0x09, 0x06,
    0x00, 0xC3, 0x25, 0xFF, 0x3E, 0x80, 0xD3, 0x08, 0xC3, 0x00, 0x00,
};
static constexpr uint16_t BOOT_AT = 0xFF00;

static constexpr int SECTOR = 137, SECTORS = 32, TRACKS = 77, MINI_SECTORS = 16, MINI_TRACKS = 35;
static constexpr size_t DISC_8 = size_t(SECTOR) * SECTORS * TRACKS;            // 337,568
static constexpr size_t DISC_MINI = size_t(SECTOR) * MINI_SECTORS * MINI_TRACKS; // 76,720

S100::S100(int m) : model(m == IMSAI ? IMSAI : ALTAIR), cpu(this) {
    // where the loader compares the sector with the count per track (CPI 32): a minidisk has 16
    for (size_t i = 0; i + 2 < sizeof BOOT; i++)
        if (BOOT[i] == 0x78 && BOOT[i + 1] == 0xFE && BOOT[i + 2] == SECTORS) bootSectorsAt = i + 2;
    reset();
}

// (images a little longer or shorter than a whole disc are common: SIMH's own rule allows 4K either way)
static bool near(size_t len, size_t size) { return len + 4096 >= size && len <= size + 4096; }
bool S100::isDiscImage(size_t len) { return near(len, DISC_8) || near(len, DISC_MINI); }

int S100::Drive::sectors() const { return near(img.size(), DISC_MINI) ? MINI_SECTORS : SECTORS; }
int S100::Drive::tracks() const { return int(img.size() / (size_t(SECTOR) * sectors())); }

void S100::reset() {
    cpu.reset();
    running = false;
    progOut = 0;
    memset(screen, ' ', sizeof screen);
    curX = curY = 0;
    escState = 0;
    keyQueue.clear();
    horizon = false;
    rxReady = false; rxGap = 0;
    modemRx = false;
    for (auto& d : drv) { d.track = 0; d.sector = 0xFF; d.byte = 0xFF; d.flags = 0; }
    cur = DRIVES;
    dirty = false;
    dazAddr = 0; dazFmt = 0; vdmCtl = 0;
}

// ------------------------------------------------------------------ the bus

uint8_t S100::read(uint16_t a) {
    if (ns.mapped(a)) return ns.read(a);
    if (a >= BOOT_AT) { size_t i = a - BOOT_AT; return i < sizeof BOOT ? (i == bootSectorsAt ? bootSectors : BOOT[i]) : 0xFF; }
    return ram[a];
}

void S100::write(uint16_t a, uint8_t v) {
    if (a >= BOOT_AT || ns.mapped(a)) return;          // (the boot PROMs)
    ram[a] = v;
}

long S100::secOffset(const Drive& d) const { return (long(d.track) * d.sectors() + d.sector) * SECTOR; }

void S100::writeBack() {
    if (!dirty || cur >= DRIVES) { dirty = false; return; }
    Drive& d = drv[cur];
    long o = secOffset(d);
    if (d.sector >= 0 && d.sector < d.sectors() && o >= 0 && size_t(o) + SECTOR <= d.img.size()) {
        memcpy(d.img.data() + o, secBuf, SECTOR);
        d.modified = true;
    }
    dirty = false;
}

uint8_t S100::in(uint8_t port) {
    switch (port) {
        // the 88-SIO's port, on the terminal: bit 0 low = a character waiting, bit 7 low = may send
        case 0x00: return rxReady ? 0x00 : 0x01;
        case 0x01: if (rxReady) { rxReady = false; rxGap = CLOCK / 960; } return rxByte;
        // the 88-2SIO: 6850s, bit 0 = received, bit 1 = may send
        case 0x10: return uint8_t((rxReady ? 0x01 : 0) | 0x02);
        // a North Star Horizon's first serial port (an 8251: bit 0 may send, bit 1 received,
        // bit 2 sent, bit 7 DSR), on the terminal too, for CP/M discs set up for the Horizon
        case 0x02: if (rxReady) { rxReady = false; rxGap = CLOCK / 960; } return rxByte;
        case 0x03: return uint8_t(0x85 | (rxReady ? 0x02 : 0));
        case 0x05: return 0x85;                                 // (its second port: nothing comes)
        case 0x11: if (rxReady) { rxReady = false; rxGap = CLOCK / 960; } return rxByte;
        case 0x12: return uint8_t((modemRx ? 0x01 : 0) | 0x02);
        // the 88-ACR, an 88-SIO: bit 0 low = a byte from the tape, bit 7 low = may record
        case 0x06: return tapeRx ? 0x00 : 0x01;
        case 0x07: tapeRx = false; return tapeByte;
        case 0x13: modemRx = false; return modemByte;
        // the 88-DCDD: the flags, active low
        case 0x08: return cur >= DRIVES ? 0xFF : uint8_t(~drv[cur].flags);
        case 0x09: {
            if (cur >= DRIVES) return 0xFF;
            Drive& d = drv[cur];
            if (dirty) writeBack();
            if (!(d.flags & 0x04)) return 0xFF;                 // head not loaded
            busy = 30;
            // the sector comes round: "sector true" every other look, then the next sector
            sectorTrue = !sectorTrue;
            if (!sectorTrue) {
                d.sector = d.sector + 1 >= d.sectors() ? 0 : d.sector + 1;
                d.byte = 0xFF;
            }
            return uint8_t(((d.sector << 1) & 0x3E) | 0xC0 | (sectorTrue ? 1 : 0));
        }
        case 0x0A: {
            if (cur >= DRIVES) return 0;
            Drive& d = drv[cur];
            busy = 30;
            if (d.byte >= SECTOR) {
                memset(secBuf, 0, sizeof secBuf);
                long o = secOffset(d);
                if (d.sector >= 0 && d.sector < d.sectors() && o >= 0 && size_t(o) + SECTOR <= d.img.size())
                    memcpy(secBuf, d.img.data() + o, SECTOR);
                d.byte = 0;
            }
            return secBuf[d.byte++];
        }
        case 0x0E: {                                            // the Dazzler: bit 6 low between frames, bit 7 the line's parity
            const uint32_t perFrame = CLOCK / FPS, perLine = perFrame / 262;
            uint32_t c = (frameCycle + uint32_t(cpu.t)) % perFrame;
            uint8_t v = 0xFF;
            if (c < 8000) v &= ~0xC0;
            if ((c / perLine) & 1) v &= ~0x80;
            return v;
        }
        // the D+7A: buttons (active low; joystick 1 in bits 0-3), then X and Y, -128 to 127, up and right positive
        case 0x18: return uint8_t(joy & JOY_FIRE ? 0xF0 : 0xFF);
        case 0x19: return uint8_t(joy & JOY_RIGHT ? 0x7F : joy & JOY_LEFT ? 0x80 : 0);
        case 0x1A: return uint8_t(joy & JOY_UP ? 0x7F : joy & JOY_DOWN ? 0x80 : 0);
        case 0x1B: case 0x1C: return 0;
        case 0xFF: return uint8_t(switches >> 8);               // the sense switches
    }
    return 0xFF;
}

void S100::out(uint8_t port, uint8_t v) {
    switch (port) {
        case 0x01: case 0x11: termPut(v & 0x7F); break;
        // the Horizon-style port: its software also writes to 00h, which on a Horizon
        // isn't the 88-SIO, so that no longer turns on the SIO's interrupts
        case 0x02: termPut(v & 0x7F); horizon = true; sioInt = false; break;
        case 0x03: horizon = true; sioInt = false; break;
        case 0x13: if (serial.enabled) serial.send(v); else printer.put(v); break;     // the modem, or else a printer
        case 0x10: rxIntA = (v & 0x80) && (v & 3) != 3; break;     // 6850 control: bit 7 receive interrupts; 3 resets
        case 0x12: rxIntB = (v & 0x80) && (v & 3) != 3; break;
        case 0x00: sioInt = !horizon && (v & 0x01); break;                        // 88-SIO: bit 0 input interrupts
        case 0x07: if (tapeOut.size() < (1u << 22)) tapeOut.push_back(v); break;   // recording
        case 0x08: {
            if (dirty) writeBack();
            int n = v & 0x0F;
            if (n >= DRIVES || drv[n].img.empty()) { cur = DRIVES; break; }
            cur = n;
            Drive& d = drv[n];
            d.sector = 0xFF; d.byte = 0xFF;
            if (v & 0x80) d.flags = 0;                          // deselected
            else {
                d.flags = 0x1A;                                 // the head may move
                if (d.track == 0) d.flags |= 0x40;
                if (d.sectors() == MINI_SECTORS) d.flags |= 0x84;   // (a minidisk loads its head when enabled)
            }
            break;
        }
        case 0x09: {
            if (cur >= DRIVES) break;
            Drive& d = drv[cur];
            busy = 30;
            if (v & 0x01) {                                     // step in
                if (dirty) writeBack();
                d.track = std::min(d.track + 1, std::max(d.tracks() - 1, 0));
                d.flags &= ~0x40;
                d.sector = 0xFF; d.byte = 0xFF;
            }
            if (v & 0x02) {                                     // step out
                if (dirty) writeBack();
                if (d.track > 0) d.track--;
                if (d.track == 0) d.flags |= 0x40;
                d.sector = 0xFF; d.byte = 0xFF;
            }
            if (dirty) writeBack();
            if (v & 0x04) d.flags |= 0x84;                      // head loaded, data ready
            if ((v & 0x08) && d.sectors() != MINI_SECTORS) { d.flags &= ~0x84; d.sector = 0xFF; d.byte = 0xFF; }
            if (v & 0x80) { d.byte = 0; d.flags |= 0x01; }      // write: start of the sector
            break;
        }
        case 0x0A: {
            if (cur >= DRIVES) break;
            Drive& d = drv[cur];
            busy = 30;
            if (d.byte >= SECTOR) writeBack();
            else { secBuf[d.byte++] = v; dirty = true; }
            break;
        }
        case 0xFF: progOut = v; break;                          // the IMSAI's lights
        case 0x0E: dazAddr = v; break;
        case 0x0F: dazFmt = v; break;
        case 0xFE: vdmCtl = v; break;
    }
}

// ------------------------------------------------------------------ the front panel

void S100::examine(uint16_t a) { cpu.PC = a; cpu.busAddr = a; cpu.busData = read(a); }

void S100::setKey(int key, bool down) {
    if (key == KEY_SHIFT) { shift = down; return; }
    if (key == KEY_CTRL) { ctrl = down; return; }
    if (!down) return;
    if (key >= SW_ADDR && key < SW_ADDR + 16) { switches ^= uint16_t(1 << (key - SW_ADDR)); return; }
    switch (key) {
        case SW_CLEAR_ALL: switches = 0; return;
        case SW_RUN: running = true; return;
        case SW_STOP: running = false; examine(cpu.PC); return;
        case SW_STEP: if (!running) { cpu.halted = false; cpu.step(); cpu.t = 0; cpu.busAddr = cpu.PC; cpu.busData = read(cpu.PC); } return;
        case SW_EXAMINE: if (!running) examine(switches); return;
        case SW_EXAMINE_NEXT: if (!running) examine(uint16_t(cpu.PC + 1)); return;
        case SW_DEPOSIT: if (!running) { write(cpu.PC, uint8_t(switches)); examine(cpu.PC); } return;
        case SW_DEPOSIT_NEXT: if (!running) { examine(uint16_t(cpu.PC + 1)); write(cpu.PC, uint8_t(switches)); examine(cpu.PC); } return;
        case SW_RESET: cpu.reset(); cpu.busAddr = 0; cpu.busData = read(0); return;
        case KEY_CAPS: caps = !caps; return;
    }
    typeKey(key);
}

void S100::typeKey(int key) {
    int c;
    switch (key) {
        case KEY_UP: c = 0x0B; break;           // the ADM-3A's cursor keys
        case KEY_DOWN: c = 0x0A; break;
        case KEY_RIGHT: c = 0x0C; break;
        case KEY_LEFT: c = 0x08; break;
        default:
            if (key < 0 || key > 0x7F) return;
            c = key;
            if (c >= 'a' && c <= 'z') c -= 32;
            if (c >= 'A' && c <= 'Z') {
                if (ctrl) c &= 0x1F;
                else if (!caps && !shift) c += 32;
            } else if (ctrl && (c == '[' || c == '\\' || c == ']' || c == '@' || c == '^' || c == '_')) c &= 0x1F;
            else if (shift) {
                static const char FROM[] = "1234567890-=;',./`[]\\";
                static const char TO[]   = "!@#$%^&*()_+:\"<>?~{}|";
                const char* p = strchr(FROM, c);
                if (p && c) c = uint8_t(TO[p - FROM]);
            }
    }
    if (keyQueue.size() < 4096) keyQueue.push_back(uint8_t(c));
}

void S100::pumpSerial(int cycles) {
    if (rxGap > 0) rxGap -= cycles;
    if (!rxReady && rxGap <= 0 && !keyQueue.empty()) { rxByte = keyQueue.front(); keyQueue.pop_front(); rxReady = true; }
    if (!modemRx && serial.pending()) { modemByte = serial.take(); modemRx = true; }
}

// ------------------------------------------------------------------ the terminal

void S100::scrollUp() {
    memmove(screen[0], screen[1], sizeof screen - COLS);
    memset(screen[ROWS - 1], ' ', COLS);
}

void S100::termPut(uint8_t c) {
    switch (escState) {
        case 1:   // after ESC
            escState = 0;
            switch (c) {
                case '=': case 'Y': escState = 2; return;       // ADM-3A / VT52 cursor address
                case '[': escState = 4; escN = 0; memset(escArg, 0, sizeof escArg); return;
                case 'A': if (curY > 0) curY--; return;
                case 'B': if (curY < ROWS - 1) curY++; return;
                case 'C': if (curX < COLS - 1) curX++; return;
                case 'D': if (curX > 0) curX--; return;
                case 'H': curX = curY = 0; return;
                case 'J': memset(&screen[curY][curX], ' ', size_t(COLS - curX)); for (int y = curY + 1; y < ROWS; y++) memset(screen[y], ' ', COLS); return;
                case 'K': memset(&screen[curY][curX], ' ', size_t(COLS - curX)); return;
                case 'E': memset(screen, ' ', sizeof screen); curX = curY = 0; return;
            }
            return;
        case 2: escArg[0] = c; escState = 3; return;
        case 3:
            curY = std::clamp(int(escArg[0]) - 32, 0, ROWS - 1);
            curX = std::clamp(int(c) - 32, 0, COLS - 1);
            escState = 0;
            return;
        case 4:   // VT100: ESC [ numbers ; ... final
            if (c >= '0' && c <= '9') { escArg[escN] = uint8_t(std::min(escArg[escN] * 10 + (c - '0'), 255)); return; }
            if (c == ';') { if (escN < 7) escN++; return; }
            if (c == '?') return;
            escState = 0;
            termCsi(c);
            return;
    }
    switch (c) {
        case 0x07: return;
        case 0x08: if (curX > 0) curX--; return;
        case 0x09: curX = std::min((curX / 8 + 1) * 8, COLS - 1); return;
        case 0x0A: if (curY < ROWS - 1) curY++; else scrollUp(); return;
        case 0x0B: if (curY > 0) curY--; return;
        case 0x0C: if (curX < COLS - 1) curX++; return;
        case 0x0D: curX = 0; return;
        case 0x1A: memset(screen, ' ', sizeof screen); curX = curY = 0; return;
        case 0x1E: curX = curY = 0; return;
        case 0x1B: escState = 1; return;
        case 0x7F: return;
    }
    if (c < 0x20) return;
    screen[curY][curX] = c;
    if (++curX >= COLS) { curX = 0; if (curY < ROWS - 1) curY++; else scrollUp(); }
}

void S100::termCsi(uint8_t f) {
    int a = escArg[0], b = escArg[1];
    switch (f) {
        case 'H': case 'f': curY = std::clamp((a ? a : 1) - 1, 0, ROWS - 1); curX = std::clamp((b ? b : 1) - 1, 0, COLS - 1); break;
        case 'A': curY = std::max(curY - std::max(a, 1), 0); break;
        case 'B': curY = std::min(curY + std::max(a, 1), ROWS - 1); break;
        case 'C': curX = std::min(curX + std::max(a, 1), COLS - 1); break;
        case 'D': curX = std::max(curX - std::max(a, 1), 0); break;
        case 'J':
            if (a == 2) { memset(screen, ' ', sizeof screen); break; }
            if (a == 1) { for (int y = 0; y < curY; y++) memset(screen[y], ' ', COLS); memset(screen[curY], ' ', size_t(curX + 1)); break; }
            memset(&screen[curY][curX], ' ', size_t(COLS - curX));
            for (int y = curY + 1; y < ROWS; y++) memset(screen[y], ' ', COLS);
            break;
        case 'K':
            if (a == 1) memset(screen[curY], ' ', size_t(curX + 1));
            else if (a == 2) memset(screen[curY], ' ', COLS);
            else memset(&screen[curY][curX], ' ', size_t(COLS - curX));
            break;
    }
}

std::string S100::screenText() const {
    std::string s;
    for (int y = 0; y < ROWS; y++) {
        std::string line(reinterpret_cast<const char*>(screen[y]), COLS);
        while (!line.empty() && line.back() == ' ') line.pop_back();
        s += line + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ running

int S100::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    frames++;
    const int budget = CLOCK / FPS;
    if (running) {
        cpu.t = 0;
        while (cpu.t < budget) {
            int c = cpu.step();
            pumpSerial(c);
            // the tape: 300 baud (11 bits a byte), or as fast as it's read
            if (tapeOn && tapePos < tape.size()) {
                tapeWait += c;
                if (fastLoad ? (!tapeRx && tapeWait >= 400) : tapeWait >= CLOCK / 300 * 11) { tapeWait = 0; tapeByte = tape[tapePos++]; tapeRx = true; }
            }
            if (cpu.inte && ((rxIntA && rxReady) || (sioInt && rxReady) || (rxIntB && modemRx))) cpu.interrupt(0xFF);
        }
    } else {
        pumpSerial(budget);
    }
    if (busy > 0) busy--;
    frameCycle += uint32_t(budget);
    render(pixels);
    int n = std::min(maxSamples, SAMPLE_RATE / FPS);
    if (audio && n > 0) memset(audio, 0, size_t(n) * sizeof(int16_t));
    return n > 0 ? n : 0;
}

bool S100::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d >= DRIVES) { err = "No such drive"; return false; }
    if (ext == "nsi" || NorthStar::isImage(len)) {
        // a North Star disc goes in that controller's drive instead
        driveEject(d);
        return ns.load(d, data, len, err);
    }
    if (!isDiscImage(len)) { err = "Not an Altair 8-inch (337,568 bytes) or minidisk (76,720 bytes) disc image"; return false; }
    if (cur == d && dirty) writeBack();
    ns.eject(d);
    drv[d].img.assign(data, data + len);
    drv[d].modified = false;
    drv[d].track = 0; drv[d].sector = 0xFF; drv[d].byte = 0xFF;
    if (d == 0) bootSectors = uint8_t(drv[0].sectors());
    return true;
}

std::vector<uint8_t> S100::driveImage(int d) {
    if (d < 0 || d >= DRIVES) return {};
    if (ns.loaded(d)) return ns.image(d);
    if (cur == d && dirty) writeBack();
    drv[d].modified = false;
    return drv[d].img;
}

void S100::driveEject(int d) {
    if (d < 0 || d >= DRIVES) return;
    ns.eject(d);
    if (cur == d) { dirty = false; cur = DRIVES; }
    drv[d].img.clear();
    drv[d].modified = false;
}

static int hexDigit(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static constexpr int MAX_RECORDS = 4096;

int S100::loadMitsRecords(const uint8_t* d, size_t len, bool commit) {
    // (a 3Ch whose checksum doesn't add up is the loader's own code, or leader: passed over)
    int records = 0;
    for (size_t p = 0; p < len; ) {
        if (d[p] == 0x3C && p + 4 < len) {
            int n = d[p + 1] ? d[p + 1] : 256;
            if (p + 4 + size_t(n) < len) {
                uint8_t sum = uint8_t(d[p + 2] + d[p + 3]);
                for (int k = 0; k < n; k++) sum = uint8_t(sum + d[p + 4 + k]);
                if (sum == d[p + 4 + n]) {
                    if (commit) { uint16_t a = uint16_t(d[p + 2] | d[p + 3] << 8); for (int k = 0; k < n; k++) write(uint16_t(a + k), d[p + 4 + k]); }
                    p += 5 + size_t(n);
                    if (++records > MAX_RECORDS) return -1;
                    continue;
                }
            }
        } else if (d[p] == 0x78 && records > 0 && p + 2 < len) {
            return d[p + 1] | d[p + 2] << 8;
        }
        p++;
    }
    return -1;
}

// Checksum records (3C, count, address, data, sum) that follow one another, nothing but nulls between, to the
// 78 that starts the program. One record alone proves nothing: a 3C with the right sum after it turns up by
// chance in any long file.
bool S100::isMitsTape(const uint8_t* d, size_t len) {
    auto record = [&](size_t p) -> size_t {             // its length, or 0
        if (p + 4 >= len || d[p] != 0x3C) return 0;
        size_t n = d[p + 1] ? d[p + 1] : 256;
        if (p + 4 + n >= len) return 0;
        uint8_t sum = uint8_t(d[p + 2] + d[p + 3]);
        for (size_t k = 0; k < n; k++) sum = uint8_t(sum + d[p + 4 + k]);
        return sum == d[p + 4 + n] ? 5 + n : 0;
    };
    for (size_t at = 0; at < len; at++) {
        int records = 0;
        for (size_t p = at, n; (n = record(p)); records++) {
            p += n;
            while (p < len && !d[p]) p++;
            if (records >= 2 && p + 2 < len && d[p] == 0x78) return true;
        }
    }
    return false;
}

bool S100::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "tap" || ext == "tape" || ext == "ptp") {
        // a MITS tape (BASIC and its kind) loads straight in and starts; any tape goes in the 88-ACR
        tape.assign(data, data + len);
        tapeOut.clear();
        tapePos = 0; tapeWait = 0; tapeRx = false;
        int start = loadMitsRecords(data, len, false);
        if (autoStart && start >= 0) {
            running = false; cpu.reset();
            loadMitsRecords(data, len, true);
            tapePos = len;
            examine(uint16_t(start)); running = true;
        } else if (autoStart) tapeOn = true;
        return true;
    }
    if (ext == "dsk" || ext == "nsi") {
        if (!driveLoad(0, data, len, ext, err)) return false;
        if (autoStart) { reset(); examine(ns.loaded(0) ? NorthStar::BASE : BOOT_AT); running = true; }
        return true;
    }
    if (ext == "hex" || ext == "ihx") {
        // Intel HEX: data records, and an end record that may give the start
        int start = -1, lowest = 0x10000;
        size_t i = 0;
        bool any = false;
        while (i < len) {
            while (i < len && data[i] != ':') i++;
            if (i >= len) break;
            i++;
            auto byteAt = [&](size_t p) { return p + 1 < len && hexDigit(data[p]) >= 0 && hexDigit(data[p + 1]) >= 0 ? hexDigit(data[p]) * 16 + hexDigit(data[p + 1]) : -1; };
            int n = byteAt(i), ah = byteAt(i + 2), al = byteAt(i + 4), type = byteAt(i + 6);
            if (n < 0 || ah < 0 || al < 0 || type < 0) { err = "Not an Intel HEX file"; return false; }
            uint16_t a = uint16_t(ah << 8 | al);
            if (type == 0) {
                for (int k = 0; k < n; k++) {
                    int b = byteAt(i + 8 + size_t(k) * 2);
                    if (b < 0) { err = "A broken line in the HEX file"; return false; }
                    write(uint16_t(a + k), uint8_t(b));
                }
                lowest = std::min(lowest, int(a));
                any = true;
            } else if (type == 1) { if (a) start = a; break; }
            i += 8 + size_t(n) * 2;
        }
        if (!any) { err = "The HEX file holds nothing to load"; return false; }
        if (autoStart) { running = false; cpu.reset(); examine(uint16_t(start >= 0 ? start : lowest)); running = true; }
        return true;
    }
    if (ext == "bin") {
        if (len > BOOT_AT) { err = "Too big for the Altair's memory"; return false; }
        memcpy(ram, data, len);
        if (autoStart) { running = false; cpu.reset(); examine(0); running = true; }
        return true;
    }
    err = "The Altair takes disc images (.DSK), tapes (.TAP), Intel HEX files and binaries (.BIN, loaded at 0000h)";
    return false;
}

void S100::setOption(int id, int value) {
    if (id == OPT_VDM1) vdm = value != 0;
    if (id == OPT_FAST_LOAD) fastLoad = value != 0;
    if (id == OPT_MODEL) { int m = value == IMSAI ? IMSAI : ALTAIR; if (m != model) { model = m; reset(); } }
}

int S100::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return !drv[0].img.empty();
        case OPT_DISK_MODIFIED: return drv[0].modified || drv[1].modified;
        case OPT_DRIVE_BUSY: return busy > 0;
        case OPT_FAST_LOAD: return fastLoad;
        case OPT_VDM1: return vdm;
    }
    return 0;
}

// ------------------------------------------------------------------ saving

void S100::io(StateIO& s) {
    s.v(model);
    s.v(cpu.A); s.v(cpu.F); s.v(cpu.B); s.v(cpu.C); s.v(cpu.D); s.v(cpu.E); s.v(cpu.H); s.v(cpu.L);
    s.v(cpu.SP); s.v(cpu.PC); s.v(cpu.inte); s.v(cpu.halted); s.v(cpu.eiDelay);
    s.sparse(ram, sizeof ram);
    s.v(running); s.v(switches); s.v(progOut);
    s.arr(screen); s.v(curX); s.v(curY); s.v(escState); s.arr(escArg); s.v(escN); s.v(caps);
    s.deque(keyQueue); s.v(rxGap); s.v(rxReady); s.v(rxByte); s.v(modemRx); s.v(modemByte);
    for (auto& d : drv) { s.bytes(d.img, 1 << 24); s.v(d.modified); s.v(d.track); s.v(d.sector); s.v(d.byte); s.v(d.flags); }
    s.v(cur); s.v(sectorTrue); s.arr(secBuf); s.v(dirty); s.v(bootSectors);
    s.v(rxIntA); s.v(rxIntB); s.v(sioInt); s.v(horizon);
    s.bytes(tape, 1 << 22); s.bytes(tapeOut, 1 << 22);
    uint64_t tp = tapePos; s.v(tp); tapePos = size_t(tp);
    s.v(tapeWait); s.v(tapeOn); s.v(tapeRx); s.v(tapeByte);
    s.v(vdmCtl); s.v(dazAddr); s.v(dazFmt); s.v(frameCycle);
    ns.io(s);
}

std::vector<uint8_t> S100::saveState() {
    std::vector<uint8_t> out = {'S', '1', '0', '0', 3};
    StateIO s(out);
    io(s);
    return out;
}

bool S100::loadState(const uint8_t* data, size_t len) {
    if (len < 5 || memcmp(data, "S100", 4) != 0 || data[4] != 3) return false;
    StateIO s(data + 5, len - 5);
    io(s);
    if (!s.ok) { reset(); return false; }
    curX = std::clamp(curX, 0, COLS - 1); curY = std::clamp(curY, 0, ROWS - 1);
    if (cur < 0 || cur > DRIVES) cur = DRIVES;
    if (tapePos > tape.size()) tapePos = tape.size();
    for (auto& d : drv) if (d.byte < 0 || d.byte > 0xFF) d.byte = 0xFF;
    return true;
}

// ------------------------------------------------------------------ drawing

static uint32_t mix(uint32_t a, uint32_t b, int t) {   // t of 256 towards b
    auto ch = [&](int s) { int x = (a >> s) & 255, y = (b >> s) & 255; return uint32_t((x + (y - x) * t / 256) & 255) << s; };
    return 0xFF000000u | ch(16) | ch(8) | ch(0);
}

void S100::text(int x, int y, const char* s, uint32_t col, bool big) {
    for (; *s; s++) {
        int c = uint8_t(*s);
        if (c < 32 || c > 126) c = '?';
        if (big) {
            for (int r = 0; r < CH; r++) {
                uint16_t bits = S100_FONT_BIG[c - 32][r];
                if (!bits) continue;
                for (int b = 0; b < CW; b++)
                    if (bits & (1 << (CW - 1 - b))) { int px = x + b, py = y + r; if (px >= 0 && px < W && py >= 0 && py < H) fb[py * W + px] = col; }
            }
            x += CW;
        } else {
            for (int r = 0; r < 10; r++) {
                uint8_t bits = S100_FONT_SMALL[c - 32][r];
                if (!bits) continue;
                for (int b = 0; b < 6; b++)
                    if (bits & (1 << (5 - b))) { int px = x + b, py = y + r; if (px >= 0 && px < W && py >= 0 && py < H) fb[py * W + px] = col; }
            }
            x += 6;
        }
    }
}

// a red light, 12 across, with a glow when lit
void S100::led(int x, int y, bool on) {
    uint32_t base = fb[y * W + x];
    for (int dy = -9; dy <= 9; dy++)
        for (int dx = -9; dx <= 9; dx++) {
            int px = x + dx, py = y + dy;
            if (px < 0 || px >= W || py < 0 || py >= H) continue;
            int d2 = dx * dx + dy * dy;
            uint32_t& p = fb[py * W + px];
            if (d2 <= 25) p = on ? (d2 <= 6 ? 0xFFFFB0A0u : 0xFFFF3020u) : (d2 <= 4 ? 0xFF6A2420u : 0xFF3A1412u);
            else if (d2 <= 36) p = 0xFF101010u;
            else if (on && d2 <= 81) p = mix(p, 0xFFFF2010u, (81 - d2) * 2);
        }
    (void)base;
}

// a toggle: its plate, and the bat up (state 1), down (0) or held up/down for a moment (2 / 3)
void S100::toggle(int x, int y, int state, uint32_t paddle) {
    for (int dy = -6; dy <= 6; dy++)
        for (int dx = -6; dx <= 6; dx++)
            if (dx * dx + dy * dy <= 36) fb[(y + dy) * W + x + dx] = dx * dx + dy * dy <= 12 ? 0xFF9A9A9Au : 0xFF5A5A5Au;
    bool up = state == 1 || state == 2;
    int len = 22, w = 5;
    for (int i = 2; i <= len; i++) {
        int yy = up ? y - i : y + i;
        int ww = w - (i < 8 ? 1 : 0);
        for (int dx = -ww; dx <= ww; dx++) {
            int px = x + dx;
            if (yy < 0 || yy >= H) continue;
            uint32_t c = mix(paddle, 0xFFFFFFFFu, dx < 0 ? 90 : 0);
            if (dx == ww || dx == -ww) c = mix(paddle, 0xFF000000u, 110);
            fb[yy * W + px] = c;
        }
    }
}

void S100::drawPanel() {
    const bool imsai = model == IMSAI;
    const uint32_t face = imsai ? 0xFF1C2E6Au : 0xFF1E2229u;
    const uint32_t strip = imsai ? 0xFF22378Au : 0xFF2C5D96u;
    const uint32_t label = 0xFFE8E8E8u;
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < W; x++) fb[y * W + x] = face;
    // the band behind the lights
    for (int y = 0; y < 98; y++)
        for (int x = 0; x < W; x++) fb[y * W + x] = imsai ? face : (y < 4 || y > 93 ? strip : 0xFF15171Bu);
    if (imsai) for (int x = 0; x < W; x++) { fb[96 * W + x] = 0xFFC03030u; fb[97 * W + x] = 0xFFC03030u; }

    const int X0 = 232, DX = 46;
    auto col = [&](int bit) { return X0 + (15 - bit) * DX; };
    char b[8];

    // what the lights show: stopped, the examined address; running, the bus
    uint16_t a = cpu.busAddr;
    uint8_t d = cpu.busData;
    bool wait = !running;
    if (wait) { a = cpu.PC; d = read(cpu.PC); }
    bool hlta = running && cpu.halted;

    // row 1
    if (imsai) {
        text(col(15) - 4, 6, "PROGRAMMED OUTPUT", label);
        for (int i = 7; i >= 0; i--) led(col(i + 8), 30, !((progOut >> i) & 1));
    } else {
        static const char* ST[] = {"INTE", "PROT", "MEMR", "INP", "M1", "OUT", "HLTA", "STACK", "WO", "INT"};
        bool on[] = {cpu.inte, false, true, false, running && !hlta, false, hlta, false, true, false};
        for (int i = 0; i < 10; i++) {
            int x = i < 4 ? 30 + i * 48 : col(15 - (i - 4));
            if (i < 4 && x > X0 - 40) x = X0 - 40;
            led(x, 30, on[i]);
            text(x - int(strlen(ST[i])) * 3, 8, ST[i], label);
        }
    }
    for (int i = 7; i >= 0; i--) {
        snprintf(b, sizeof b, "D%d", i);
        text(col(i) - 6, 8, b, label);
        led(col(i), 30, (d >> i) & 1);
    }
    // row 2
    if (imsai) {
        static const char* ST[] = {"INTE", "RUN", "WAIT", "HOLD"};
        bool on[] = {cpu.inte, running, wait, false};
        for (int i = 0; i < 4; i++) { led(30 + i * 48, 78, on[i]); text(30 + i * 48 - int(strlen(ST[i])) * 3, 56, ST[i], label); }
    } else {
        led(30, 78, wait); text(30 - 12, 56, "WAIT", label);
        led(78, 78, false); text(78 - 12, 56, "HLDA", label);
    }
    for (int i = 15; i >= 0; i--) {
        snprintf(b, sizeof b, "A%d", i);
        text(col(i) - int(strlen(b)) * 3, 56, b, label);
        led(col(i), 78, (a >> i) & 1);
    }

    // the address switches (the IMSAI's paddles in red and blue threes)
    for (int i = 15; i >= 0; i--) {
        uint32_t paddle = imsai ? ((i / 3) % 2 ? 0xFFC8302Cu : 0xFF2E5FC8u) : 0xFFC8CCD2u;
        toggle(col(i), 128, (switches >> i) & 1, paddle);
        snprintf(b, sizeof b, "%d", i);
        text(col(i) - int(strlen(b)) * 3, 156, b, label);
    }
    text(col(15) - 4, 100, "SENSE SWITCHES", 0xFFB0B8C8u);
    text(col(7) - 4, 100, "DATA", 0xFFB0B8C8u);

    // the control switches: up and down actions
    struct Ctl { const char* up; const char* down; };
    static const Ctl CTL[] = {{"STOP", "RUN"}, {"SINGLE", "STEP"}, {"EXAMINE", "EX NEXT"}, {"DEPOSIT", "DEP NEXT"}, {"RESET", "CLR"}};
    for (int i = 0; i < 5; i++) {
        int x = col(14 - i * 3);
        toggle(x, 196, 0, imsai ? 0xFFC8302Cu : 0xFFC8CCD2u);
        // (a momentary switch rests in the middle: draw over the bat's lower half to show it level)
        for (int y = 200; y < 220; y++) for (int dx = -6; dx <= 6; dx++) fb[y * W + x + dx] = face;
        for (int dx = -5; dx <= 5; dx++) for (int y = 192; y < 200; y++) fb[y * W + x + dx] = imsai ? 0xFFC8302Cu : 0xFFC8CCD2u;
        text(x - int(strlen(CTL[i].up)) * 3, 172, CTL[i].up, label);
        text(x - int(strlen(CTL[i].down)) * 3, 212, CTL[i].down, label);
    }
    // the name
    text(20, 120, imsai ? "IMSAI" : "ALTAIR", 0xFFF2F2F2u, true);
    text(20, 144, imsai ? "8080" : "8800", 0xFFF2F2F2u, true);
    if (busy > 0) { led(30, 196, true); text(14, 210, "DISC", label); }
    else { led(30, 196, false); text(14, 210, "DISC", label); }
}

void S100::drawTerminal() {
    const uint32_t bg = 0xFF0A0D0Bu, ink = 0xFFD6F0D8u;
    for (int y = PANEL_H; y < H; y++)
        for (int x = 0; x < W; x++) fb[y * W + x] = y < PANEL_H + 2 ? 0xFF000000u : bg;
    const int x0 = (W - COLS * CW) / 2;
    char line[COLS + 1];
    bool blank = true;
    for (int y = 0; y < ROWS; y++) {
        memcpy(line, screen[y], COLS);
        line[COLS] = 0;
        for (int x = 0; x < COLS; x++) if (line[x] != ' ') blank = false;
        text(x0, TERM_Y + y * CH, line, ink, true);
    }
    if ((frames / 20) % 2 == 0 && running)
        for (int r = CH - 4; r < CH - 1; r++)
            for (int b = 0; b < CW; b++) fb[(TERM_Y + curY * CH + r) * W + x0 + curX * CW + b] = ink;
    if (blank && !running && drv[0].img.empty()) {
        text(x0 + 8, TERM_Y + 8 * CH, "Load a CP/M disc (.DSK) or a program (.HEX, .BIN), or toggle one", 0xFF5C6A60u, true);
        text(x0 + 8, TERM_Y + 9 * CH, "in on the switches: EXAMINE an address, DEPOSIT each byte, then RUN.", 0xFF5C6A60u, true);
    }
}

// The VDM-1: 64 x 16 in the terminal's place (15 x 30 a character), inverse where bit 7 is set.
void S100::drawVdm() {
    const uint32_t bg = 0xFF0A0D0Bu, ink = 0xFFE4ECE4u;
    for (int y = PANEL_H; y < H; y++)
        for (int x = 0; x < W; x++) fb[y * W + x] = y < PANEL_H + 2 ? 0xFF000000u : bg;
    const int x0 = (W - 64 * 15) / 2, first = vdmCtl & 0x0F;
    for (int row = 0; row < 16; row++)
        for (int col = 0; col < 64; col++) {
            uint8_t c = ram[0xCC00 + ((first + row) & 15) * 64 + col];
            bool inv = c & 0x80;
            c &= 0x7F;
            int px = x0 + col * 15, py = TERM_Y + row * 30;
            if (inv) for (int y = 0; y < 30; y++) for (int x = 0; x < 15; x++) fb[(py + y) * W + px + x] = ink;
            if (c < 32 || c > 126) continue;
            for (int r = 0; r < CH; r++) {
                uint16_t bits = S100_FONT_BIG[c - 32][r];
                for (int b = 0; b < CW; b++)
                    if (bits & (1 << (CW - 1 - b))) fb[(py + 5 + r) * W + px + 1 + b] = inv ? bg : ink;
            }
        }
}

// The Dazzler: 32 x 32 (512 bytes) or 64 x 64 (2K, in four 512-byte quarters), each nibble a
// pixel (bit 0 red, 1 green, 2 blue, 3 bright; grey levels without colour); in X4, each bit a
// pixel of the one colour (each byte a 4 x 2 block), so 64 x 64 or 128 x 128.
void S100::drawDazzler() {
    for (int y = PANEL_H; y < H; y++)
        for (int x = 0; x < W; x++) fb[y * W + x] = y < PANEL_H + 2 ? 0xFF000000u : 0xFF000000u;
    const bool big = dazFmt & 0x20, x4 = dazFmt & 0x40, colour = dazFmt & 0x10;
    const uint16_t base = uint16_t((dazAddr & 0x7F) << 9);
    const int quarter = x4 ? 64 : 32, size = big ? quarter * 2 : quarter;
    auto rgb = [&](int n) -> uint32_t {
        if (!colour) { int g = n * 17; return 0xFF000000u | uint32_t(g << 16 | g << 8 | g); }
        int hi = n & 8 ? 255 : 160;
        return 0xFF000000u | uint32_t((n & 1 ? hi : 0) << 16 | (n & 2 ? hi : 0) << 8 | (n & 4 ? hi : 0));
    };
    std::vector<uint8_t> pix(size_t(size) * size);
    for (int q = 0; q < (big ? 4 : 1); q++) {
        int qx = (q & 1) * quarter, qy = (q >> 1) * quarter;
        for (int i = 0; i < 512; i++) {
            uint8_t b = read(uint16_t(base + q * 512 + i));
            if (!x4) {
                int x = (i % 16) * 2, y = i / 16;
                pix[size_t(qy + y) * size + qx + x] = b & 15;
                pix[size_t(qy + y) * size + qx + x + 1] = b >> 4;
            } else {
                int x = (i % 16) * 4, y = (i / 16) * 2;
                static const int BX[8] = {0, 1, 0, 1, 2, 3, 2, 3}, BY[8] = {0, 0, 1, 1, 0, 0, 1, 1};
                for (int k = 0; k < 8; k++)
                    pix[size_t(qy + y + BY[k]) * size + qx + x + BX[k]] = (b >> k) & 1 ? uint8_t(dazFmt & 15) : 0;
            }
        }
    }
    const int area = H - TERM_Y - 8, scale = area / size, px0 = (W - size * scale) / 2, py0 = TERM_Y + (area - size * scale) / 2;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            uint32_t c = rgb(pix[size_t(y) * size + x]);
            for (int dy = 0; dy < scale; dy++)
                for (int dx = 0; dx < scale; dx++) fb[(py0 + y * scale + dy) * W + px0 + x * scale + dx] = c;
        }
}

void S100::render(uint32_t* pixels) {
    drawPanel();
    if (dazAddr & 0x80) drawDazzler();
    else if (vdm) drawVdm();
    else drawTerminal();
    memcpy(pixels, fb, sizeof fb);
}
