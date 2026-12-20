// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pcw.h"
#include "../../core/state.h"
#include "../rainbow/sectordisk.h"
#include "../rainbow/sectoredsk.h"
#include <initializer_list>
#include <map>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr uint32_t GREEN = 0xFF4AFF00u, WHITE = 0xFFF0F0F0u, BLACK = 0xFF000000u;
constexpr int TICK_T = Pcw::CLOCK / 300;            // the 300 Hz timer
constexpr int PULSE_T = Pcw::CLOCK / 10000;         // its INT pulse, 100 us
constexpr int LINES = 312, VISIBLE = 256;
}

Pcw::Pcw(const uint8_t* rom, size_t romLen) : cpu(this), ram(0x80000) {
    if (rom && romLen >= sizeof prnRom && std::any_of(rom, rom + sizeof prnRom, [](uint8_t b) { return b != 0 && b != 0xFF; })) {
        memcpy(prnRom, rom, sizeof prnRom);
        prn = std::make_unique<Mcs48>(prnRom, int(sizeof prnRom), 64);
        prn->upi = true;
        prn->p1Out = [this](uint8_t v) { prnPins = uint16_t((prnPins & 0x100) | v); };
        prn->p1In = [this] { return uint8_t(prnPins); };
        prn->p2Out = [this](uint8_t v) { prnP2Write(v); };
        prn->p2In = [] { return uint8_t(0xFF); };                                          // the bail bar in (bit 7)
        prn->t0In = [this] { return headPos > 0; };
        prn->t1In = [] { return true; };                                                    // paper in (F0)
    }
    reset();
}

void Pcw::reset() {
    biosBase = 0;
    dwHi = dwReply = 0; dwHasReply = dwIntOn = dwIrq = false; dwX = dwY = 0;
    if (prn) {
        prn->reset();
        prnAcc = 0; prnP2 = prnP2Prev = 0xFF; prnShift = prnShiftOut = 0; prnPins = 0x1FF;
        headPhase = feedPhase = 0;
        // At power on the controller feeds the Z80 its start-up code a byte at a
        // time; that start is done here directly, so take its bytes off it
        // until it goes quiet and waits for the computer.
        int quiet = 0, got = 0;
        for (int c = 0; c < 2000000 && quiet < 50000; ) {
            int n = prn->step(); c += n;
            if (prn->hostRead(true) & 1) { prn->hostRead(false); got++; quiet = 0; }
            else if (got) quiet += n;
        }
    }
    std::fill(ram.begin(), ram.end(), 0);
    bankForce = 0xF0;
    bankReg[0] = 0x80; bankReg[1] = 0x81; bankReg[2] = 0x82; bankReg[3] = 0x83;
    for (int b = 0; b < 4; b++) mapBlock(b);
    rollerReg = scrollReg = videoCtl = 0;
    intCounter = 0; timerT = TICK_T; pulseT = 0;
    fdcRoute = 2; nmiHeld = false; lastFdcIrq = false;
    beep = false;
    fdc.reset();
    fdc.setStepTime(CLOCK / 1000 * 3);          // 3 ms a track
    // 80-track drives: the 8512's drive B, and both of the 9512's
    fdc.setDriveTracks(0, model == 9512 ? 80 : 0);
    fdc.readyNeedsMotor = model == 9512;
    fdc.readyInterrupts = true;
    fdc.setDriveTracks(1, model == 8256 ? 0 : 80);
    memset(keys, 0, sizeof keys); memset(matrix, 0, sizeof matrix);
    ticker = false; kbdT = 0;
    typeWait = 0; typeKey = -1;
    cpu.reset();
    bootLoader();
}

// What the printer controller's loader does: read track 0 sector 1 of drive A
// into F000h (bank 3, blocks mapped 0-3) and run it from F010h.
void Pcw::bootLoader() {
    Disk* d = fdc.drive(0);
    Disk::Track* t = d ? d->track(0, 0) : nullptr;
    const Disk::Sector* s = nullptr;
    if (t) for (auto& sec : t->sectors) if (sec.r == 1) { s = &sec; break; }
    if (!s) {
        // no disc: a loop that waits, as the real machine sits beeping until one goes in
        static const uint8_t wait[] = {0xF3, 0x18, 0xFE};   // DI; JR $
        memcpy(&ram[0], wait, sizeof wait);
        cpu.PC = 0;
        return;
    }
    size_t n = std::min<size_t>(s->data.size(), 512);
    memcpy(&ram[3 * 0x4000 + 0x3000], s->data.data(), n);
    // the loader only starts a sector whose bytes add up to FFh (the 9512's,
    // in its 40103 ROM, to 01h: so 8256/8512 discs need that byte changing)
    uint8_t sum = 0;
    for (size_t i = 0; i < 512; i++) sum = uint8_t(sum + ram[3 * 0x4000 + 0x3000 + i]);
    if (sum != (model == 9512 ? 0x01 : 0xFF)) {
        static const uint8_t wait[] = {0xF3, 0x18, 0xFE};
        memcpy(&ram[0], wait, sizeof wait);
        cpu.PC = 0;
        return;
    }
    fdc.setMotor(true);
    videoCtl = 0x80;
    cpu.PC = 0xF010;
    cpu.SP = 0xFFF0;
    cpu.iff1 = cpu.iff2 = false;
    cpu.im = 1;
}

// ------------------------------------------------------------------ memory

void Pcw::mapBlock(int b) {
    uint8_t v = bankReg[b];
    int nb = banksFitted();
    if (v & 0x80) {
        rdBank[b] = wrBank[b] = (v & 0x7F) % nb;
        return;
    }
    // CPC-style: separate read (bits 4-6) and write (bits 0-2) banks, unless
    // F4h forces this block to read its write bank
    static const uint8_t forceBit[4] = {0x40, 0x10, 0x20, 0x80};
    wrBank[b] = (v & 7) % nb;
    rdBank[b] = ((bankForce & forceBit[b]) ? (v & 7) : ((v >> 4) & 7)) % nb;
}

uint8_t Pcw::read(uint16_t a) {
    int blk = a >> 14, bank = rdBank[blk];
    if (bank == 3 && (a & 0x3FF0) == 0x3FF0) return keys[a & 15];
    return ram[(size_t(bank) << 14) | (a & 0x3FFF)];
}

void Pcw::write(uint16_t a, uint8_t v) {
    ram[(size_t(wrBank[a >> 14]) << 14) | (a & 0x3FFF)] = v;
}

// ------------------------------------------------------------------ ports

bool Pcw::inVblank() const {
    int line = int(int64_t(cpu.t) * LINES / FRAME_T);
    return line >= VISIBLE;
}

uint8_t Pcw::in(uint16_t port) {
    uint8_t p = port & 0xFF;
    if (p < 0x80) return (p & 1) ? fdc.readData() : fdc.readStatus();
    switch (p) {
        case 0xF4: case 0xF8: {
            uint8_t v = uint8_t(intCounter | (inVblank() ? 0x40 : 0) | (fdc.irq() ? 0x20 : 0) | 0x10);
            if (p == 0xF4) intCounter = 0;
            return v;
        }
        // the 8256/8512's printer controller (its own program, or: no errors,
        // idle, no printer); the 9512's daisywheel controller
        case 0xFC: case 0xFD:
            if (model == 9512) {
                if (p == 0xFD)       // can take commands, idle, interrupt, reply waiting
                    return uint8_t(0x80 | 0x20 | 0x10 | (dwIrq ? 4 : 0) | (dwHasReply ? 1 : 0));
                if (port & 0x100) return 0x3C;    // ribbon, paper, cover down, bail bar in
                dwHasReply = false;
                return dwReply;
            }
            if (prn) return prn->hostRead(p & 1);
            return p == 0xFC ? 0xF8 : 0x40;
        case 0x9F: {                      // a Kempston joystick
            uint8_t v = 0;
            if (joy & JOY_RIGHT) v |= 1;
            if (joy & JOY_LEFT) v |= 2;
            if (joy & JOY_DOWN) v |= 4;
            if (joy & JOY_UP) v |= 8;
            if (joy & JOY_FIRE) v |= 16;
            return v;
        }
        case 0xE1: case 0xE3: return 0x7F;
        case 0x84: case 0x85: return 0xFE;   // the Centronics add-on (CPS8256 / Amstrad parallel): bit 0 low = not busy
    }
    return 0xFF;
}

void Pcw::out(uint16_t port, uint8_t v) {
    uint8_t p = port & 0xFF;
    if (p < 0x80) { if (p & 1) fdc.writeData(v); return; }
    if (p == 0xFC && model == 9512) {
        if (port & 0x100) dwHi = v; else dwCommand(uint16_t((dwHi << 8) | v));
        return;
    }
    if ((p == 0xFC || p == 0xFD) && prn && model != 9512) { prn->hostWrite(p & 1, v); return; }
    switch (p) {
        case 0x87: cenLatch = v; break;                                   // the Centronics add-on: the byte...
        case 0x85: printer.put(cenLatch); break;                          // ...and its STROBE
        case 0xF0: case 0xF1: case 0xF2: case 0xF3: bankReg[p & 3] = v; mapBlock(p & 3); break;
        case 0xF4: bankForce = v; for (int b = 0; b < 4; b++) mapBlock(b); break;
        case 0xF5: rollerReg = v; break;
        case 0xF6: scrollReg = v; break;
        case 0xF7: videoCtl = v; break;
        case 0xF8:
            switch (v) {
                case 1: cpu.nmi(); break;                               // reboot
                case 2: fdcRoute = 0; break;                            // FDC interrupt to NMI
                case 3: fdcRoute = 1; nmiHeld = false; break;           // to INT
                case 4: fdcRoute = 2; nmiHeld = false; break;           // to neither
                case 5: fdc.terminalCount(); break;
                case 9: fdc.setMotor(true); break;
                case 10: fdc.setMotor(false); break;
                case 11: beep = true; break;
                case 12: beep = false; break;
            }
            break;
    }
}

// ------------------------------------------------------------------ video

void Pcw::render() {
    bool on = (videoCtl & 0x40) != 0;
    uint32_t ink = model == 9512 ? WHITE : GREEN, paper = BLACK;     // the 9512's paper-white monitor
    if (videoCtl & 0x80) std::swap(ink, paper);
    if (!on) { std::fill(fb, fb + W * H, BLACK); return; }
    std::fill(fb, fb + W * H, paper);
    // roller RAM: 512 bytes at bank (b7-5), offset (b4-0) x 512
    size_t roller = (size_t((rollerReg >> 5) & 7) << 14) | (size_t(rollerReg & 0x1F) << 9);
    int offs = scrollReg << 1;
    size_t mask = size_t(banksFitted()) * 0x4000 - 1;
    for (int y = 0; y < VISIBLE; y++) {
        size_t ra = (roller + offs) & mask;
        uint16_t ld = uint16_t(ram[ra] | (ram[(ra + 1) & mask] << 8));
        // bbb xxxxxxxxxxx yyy: bank, 16-byte unit, offset within it
        size_t addr = (size_t(ld & 0xE000) << 1) | (size_t(ld & 0x1FF8) << 1) | (ld & 7);
        uint32_t* out = fb + size_t(y + BORDER) * W + BORDER;
        for (int bx = 0; bx < 90; bx++) {
            uint8_t b = ram[(addr + size_t(bx) * 8) & mask];
            for (int i = 0; i < 8; i++) *out++ = (b & (0x80 >> i)) ? ink : paper;
        }
        offs = (offs + 2) & 511;
    }
}

// ------------------------------------------------------------------ running

// The printer, for CP/M: the BIOS's LIST and LISTST entries (found from the
// JP WBOOT at 0000h) are taken over, so what CP/M prints goes to the shared
// printer. The 8256/8512's own printer is driven needle by needle through its
// 8041 controller, whose program isn't here, so LocoScript can't print.
bool Pcw::listTrap() {
    if (read(0) == 0xC3) {
        uint16_t w = uint16_t(read(1) | (read(2) << 8));
        if (w >= 0xC003) biosBase = uint16_t(w - 3);
    }
    if (!biosBase) return false;
    uint16_t list = uint16_t(biosBase + 0x0F), listst = uint16_t(biosBase + 0x2D);
    if (cpu.PC != list && cpu.PC != listst) return false;
    if (read(cpu.PC) != 0xC3) return false;
    if (cpu.PC == list) printer.put(uint8_t(cpu.BC & 0xFF));
    else cpu.A = 0xFF;                                  // always ready
    cpu.PC = uint16_t(read(cpu.SP) | (read(uint16_t(cpu.SP + 1)) << 8));
    cpu.SP = uint16_t(cpu.SP + 2);
    cpu.t += 10;
    return true;
}

// ------------------------------------------------------------------ the printer

// the motors' coil patterns in half steps: one coil, two, the next one...
static const uint8_t PHASES[8] = {0x01, 0x03, 0x02, 0x06, 0x04, 0x0C, 0x08, 0x09};
constexpr double PRN_MCU_PER_T = 11000000.0 / 15 / Pcw::CLOCK;      // 8041 cycles a Z80 T-state
// points: a head half step is 1/120 inch (CP/M's draft text is 6 full steps a character, 10 to
// the inch; LocoScript's high quality text puts dots between them), a paper half step 1/864 inch
// (72 full steps to a 1/6 inch line); the needles are 1/72 inch apart
constexpr double HEAD_STEP = 72.0 / 120, FEED_STEP = 72.0 / 864, PIN_PITCH = 72.0 / 72;

void Pcw::prnRun(int zt) {
    prnAcc += zt * PRN_MCU_PER_T;
    while (prnAcc >= 1) prnAcc -= prn->step();
}

// P2: bit 0 the ninth needle (low fires), 1 the shift register's clock, 2 its
// data, 3 its strobe (the outputs to the motors), 4 the head motor on (low),
// 5 the paper motor on (low), 6 high while the needles are set up: they
// strike as it falls.
void Pcw::prnP2Write(uint8_t v) {
    if (!(prnP2Prev & 2) && (v & 2)) prnShift = uint8_t((prnShift << 1) | ((v >> 2) & 1));   // clock a bit in
    if (!(prnP2Prev & 8) && (v & 8)) {                                                     // strobe: new phases
        uint8_t old = prnShiftOut;
        prnShiftOut = prnShift;
        if (!(v & 0x10) && ((old ^ prnShiftOut) & 0xF0)) prnStep(true);
        if (!(v & 0x20) && ((old ^ prnShiftOut) & 0x0F)) prnStep(false);
    }
    prnPins = uint16_t((prnPins & 0xFF) | ((v & 1) << 8));
    if ((prnP2Prev & 0x40) && !(v & 0x40)) prnFire();
    prnP2Prev = prnP2 = v;
}

void Pcw::prnStep(bool head) {
    uint8_t ph = head ? (prnShiftOut >> 4) & 15 : prnShiftOut & 15;
    int& st = head ? headPhase : feedPhase;
    int d = 0;
    for (int k = 0; k < 8; k++) {
        if (ph != PHASES[k]) continue;
        int diff = (k - st) & 7;                  // the rotor turns the nearest way round
        d = diff < 4 ? diff : diff > 4 ? diff - 8 : 0;
        st = k;
        break;
    }
    if (head) headPos = std::clamp(headPos + d, 0, 8000);
    else if (d) { feedPos -= d; printer.paperFeed(); }          // the paper motor turns backwards to feed
}

void Pcw::prnFire() {
    // 9 needles a column, the top pin in bit 0
    for (int n = 0; n < 9; n++)
        if (!(prnPins & (1 << n))) printer.needle(headPos * HEAD_STEP, feedPos * FEED_STEP + n * PIN_PITCH, PIN_PITCH, PIN_PITCH);
}

// ------------------------------------------------------------------ the 9512's daisywheel

// The standard wheel: the character on each of its 100 petals (2-100), as the
// 9512's CP/M (J25) picks them for ASCII; a space where it has none we know of.
static const char DW_WHEEL[] =
    "  <[=9876504321 -]kymfdgnctrlueoiashqpwbv;x}jz\\> . !+('&_#)$/\"*,?@KYMFDGNCTRLUEOIASHQPWBV:X{JZ%  |`^~";

void Pcw::dwCommand(uint16_t c) {
    int top = c >> 12, n = c & 0xFFF;
    auto reply = [this](uint8_t r) { dwReply = r; dwHasReply = true; };
    if (top == 0) {
        int sub = (c >> 8) & 15, prm = c & 0xFF;
        switch (sub) {
            case 0x2: reply(0x11); break;                         // the PAR port: bit 6 low, not busy (LocoScript 4 and CP/M's PAR wait for it)
            case 0x4: printer.put(uint8_t(prm)); break;           // a byte out of the PAR port
            case 0x6: reply(0xD8); break;                         // as JOYCE answers them
            case 0xA: reply(0); break;
            case 0xB: reply(0xE0); break;
            case 0x7: dwIntOn = true; break;
            case 0x8: dwIntOn = false; dwIrq = false; break;
            case 0x9: dwIrq = false; break;
            default: break;
        }
        if (sub == 0x09 || sub == 0x07 || sub == 0x08) return;
    } else if (c >> 8 == 0x12) { reply(0); }                       // initialise: all well
    else switch (top) {
        case 0x4: case 0x5: case 0x6: case 0x7: {                  // turn the wheel to a petal, and strike it
            int petal = c & 0xFF, force = (c >> 8) & 0x1F;     // 0: just turn the wheel
            if (force && petal < int(sizeof DW_WHEEL) - 1 && DW_WHEEL[petal] != ' ')
                printer.strike(dwX * 72.0 / 120, dwY * 72.0 / 192, uint8_t(DW_WHEEL[petal]));
            break;
        }
        case 0x9: dwX = std::max(0, dwX - n); break;
        case 0xB: dwX += n; break;
        case 0xC: dwY += n; printer.paperFeed(); break;
        case 0xE: dwY = std::max(0, dwY - n); break;
        default: break;
    }
    if (dwIntOn) dwIrq = true;
}

int Pcw::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    while (cpu.t < FRAME_T) {
        int32_t t0 = cpu.t;
        bool fi = fdc.irq();
        if (fi && !lastFdcIrq && fdcRoute == 0) nmiHeld = true;
        lastFdcIrq = fi;
        bool intLine = pulseT > 0 || (fdcRoute == 1 && fi) || dwIrq;
        if (nmiHeld && fdcRoute == 0) { nmiHeld = false; cpu.nmi(); }
        else if (intLine && cpu.iff1 && !cpu.eiDelay) { pulseT = 0; cpu.interrupt(0xFF); }
        else if (!(!prn && model != 9512 && cpu.PC >= 0xC000 && listTrap())) cpu.step();
        int dt = cpu.t - t0;
        fdc.tick(dt);
        if (prn && model != 9512) prnRun(dt);
        if (pulseT > 0) pulseT = std::max(0, pulseT - dt);
        timerT -= dt;
        kbdT -= dt;
        if (kbdT <= 0) { kbdT += CLOCK / 100; keyboardSend(); }
        while (timerT <= 0) {
            timerT += TICK_T;
            if (intCounter < 15) intCounter++;
            pulseT = PULSE_T;
        }
    }
    cpu.t -= FRAME_T;
    int n = std::min(maxSamples, SAMPLE_RATE / 50);
    for (int i = 0; i < n; i++) {
        int16_t v = 0;
        if (beep) {
            beepPhase += 3750.0 / SAMPLE_RATE;
            v = (beepPhase - std::floor(beepPhase)) < 0.5 ? 4000 : -4000;
        }
        audio[i] = v;
    }
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ keyboard

void Pcw::setKey(int key, bool down) {
    if (key < 0 || key >= 11 * 8) return;
    uint8_t bit = uint8_t(1 << (key & 7));
    if (down) matrix[key >> 3] |= bit; else matrix[key >> 3] &= uint8_t(~bit);
}

// The keyboard's whole state: the key bytes, then four bytes of summaries
// (some keys copied, and groups of keys ORed together, for games).
void Pcw::keyboardSend() {
    memcpy(keys, matrix, sizeof matrix);
    auto k = [&](int byte, int bit) { return (matrix[byte] >> bit) & 1; };
    auto any = [&](std::initializer_list<std::pair<int, int>> l) { int v = 0; for (auto& p : l) v |= k(p.first, p.second); return v; };
    const int shift = k(2, 5), space = k(5, 7);
    keys[0x0B] = 0;
    keys[0x0C] = uint8_t(k(10, 5) << 5 | space << 4 | k(0, 1) << 3 | k(1, 0) << 2 | k(0, 2) << 1 | k(0, 0));
    keys[0x0D] = uint8_t(0x80 | space << 5 | k(0, 7) << 4 | k(0, 6) << 3 | k(1, 7) << 2 | k(10, 6) << 1 | k(1, 6));
    keys[0x0E] = uint8_t(shift << 5 | space << 4
        | any({{7, 3}, {6, 2}, {3, 3}, {2, 1}, {3, 5}, {2, 3}, {3, 7}, {2, 6}}) << 3      // W R P ] ; > . 1/2
        | any({{8, 3}, {7, 2}, {4, 2}, {3, 2}, {4, 4}, {3, 4}, {4, 7}, {3, 6}}) << 2      // Q E O [ L < , /
        | any({{8, 7}, {7, 7}, {7, 6}, {6, 7}, {6, 6}, {5, 6}, {4, 6}}) << 1              // Z X C V B N M
        | any({{8, 5}, {7, 4}, {7, 5}, {6, 5}, {6, 4}, {5, 4}, {5, 5}}));                 // A S D F G H J
    ticker = !ticker;
    keys[0x0F] = uint8_t((ticker ? 0x40 : 0) | shift << 5 | space << 4
        | any({{7, 3}, {6, 2}, {3, 3}, {2, 1}, {7, 4}, {6, 5}, {7, 7}, {6, 7}}) << 3      // W R P ] S F X V
        | any({{8, 3}, {7, 2}, {4, 2}, {3, 2}, {8, 5}, {7, 5}, {8, 7}, {7, 6}}) << 2      // Q E O [ A D Z C
        | any({{6, 6}, {5, 6}, {4, 6}, {4, 7}, {3, 7}, {3, 6}, {2, 6}}) << 1              // B N M , . / 1/2
        | any({{5, 4}, {5, 5}, {4, 5}, {4, 4}, {3, 5}, {3, 4}, {2, 3}}));                 // H J K L ; < >
}

namespace {
// ASCII to the key (line x 8 + bit) and whether SHIFT goes with it
struct TypeKey { char c; int key; bool shift; };
const TypeKey TYPE_KEYS[] = {
    {'\r', 2 * 8 + 2, false}, {'\n', 2 * 8 + 2, false}, {' ', 5 * 8 + 7, false}, {'\t', 8 * 8 + 4, false},
    {'0', 4 * 8 + 0, false}, {'1', 8 * 8 + 0, false}, {'2', 8 * 8 + 1, false}, {'3', 7 * 8 + 1, false},
    {'4', 7 * 8 + 0, false}, {'5', 6 * 8 + 1, false}, {'6', 6 * 8 + 0, false}, {'7', 5 * 8 + 1, false},
    {'8', 5 * 8 + 0, false}, {'9', 4 * 8 + 1, false},
    {')', 4 * 8 + 0, true}, {'!', 8 * 8 + 0, true}, {'"', 8 * 8 + 1, true}, {'$', 7 * 8 + 0, true},
    {'%', 6 * 8 + 1, true}, {'\'', 6 * 8 + 0, true}, {'&', 5 * 8 + 1, true}, {'*', 5 * 8 + 0, true}, {'(', 4 * 8 + 1, true},
    {'=', 3 * 8 + 0, false}, {'+', 3 * 8 + 0, true}, {'-', 3 * 8 + 1, false}, {'_', 3 * 8 + 1, true},
    {'[', 3 * 8 + 2, false}, {'{', 3 * 8 + 2, true}, {']', 2 * 8 + 1, false}, {'}', 2 * 8 + 1, true},
    {';', 3 * 8 + 5, false}, {':', 3 * 8 + 5, true}, {'/', 3 * 8 + 6, false}, {'?', 3 * 8 + 6, true},
    {'.', 3 * 8 + 7, false}, {',', 4 * 8 + 7, false}, {'#', 2 * 8 + 3, false}, {'>', 2 * 8 + 3, true},
    {'<', 3 * 8 + 4, true}, {'@', 2 * 8 + 6, true},
    {'A', 8 * 8 + 5, false}, {'B', 6 * 8 + 6, false}, {'C', 7 * 8 + 6, false}, {'D', 7 * 8 + 5, false},
    {'E', 7 * 8 + 2, false}, {'F', 6 * 8 + 5, false}, {'G', 6 * 8 + 4, false}, {'H', 5 * 8 + 4, false},
    {'I', 4 * 8 + 3, false}, {'J', 5 * 8 + 5, false}, {'K', 4 * 8 + 5, false}, {'L', 4 * 8 + 4, false},
    {'M', 4 * 8 + 6, false}, {'N', 5 * 8 + 6, false}, {'O', 4 * 8 + 2, false}, {'P', 3 * 8 + 3, false},
    {'Q', 8 * 8 + 3, false}, {'R', 6 * 8 + 2, false}, {'S', 7 * 8 + 4, false}, {'T', 6 * 8 + 3, false},
    {'U', 5 * 8 + 2, false}, {'V', 6 * 8 + 7, false}, {'W', 7 * 8 + 3, false}, {'X', 7 * 8 + 7, false},
    {'Y', 5 * 8 + 3, false}, {'Z', 8 * 8 + 7, false},
};
}

void Pcw::typeStep() {
    if (typeWait > 0) { typeWait--; return; }
    if (typeKey >= 0) {
        setKey(typeKey, false);
        if (typeShift) setKey(KEY_SHIFT, false);
        typeKey = -1; typeWait = 2;
        return;
    }
    while (!typeQueue.empty()) {
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        bool shift = false;
        if (c >= 'a' && c <= 'z') c = char(c - 32);
        else if (c >= 'A' && c <= 'Z') shift = true;
        for (auto& k : TYPE_KEYS) {
            if (k.c != c) continue;
            typeKey = k.key; typeShift = shift || k.shift;
            if (typeShift) setKey(KEY_SHIFT, true);
            setKey(typeKey, true);
            typeWait = 3;
            return;
        }
    }
}

// ------------------------------------------------------------------ discs

bool Pcw::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) reset();
    return true;
}

bool Pcw::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d > 1) { err = "The PCW has two drives"; return false; }
    std::vector<uint8_t> conv;
    if (ext == "td0" || ext == "imd") {
        SectorDisk sd;
        sd.keepSectors = true;
        if (!sd.load(data, len, ext, err)) return false;
        if (sd.sectors.empty()) { err = "The disc image has no readable sectors"; return false; }
        conv = sectorsToEdsk(sd.sectors);
        data = conv.data(); len = conv.size();
    } else if (ext != "dsk") { err = "The PCW takes .DSK, .TD0 and .IMD disc images"; return false; }
    auto disk = std::make_unique<Disk>();
    if (!disk->load(data, len, err)) return false;
    fdc.insert(d, std::move(disk));
    return true;
}

std::vector<uint8_t> Pcw::driveImage(int d) {
    Disk* disk = fdc.drive(d);
    return disk ? disk->save() : std::vector<uint8_t>{};
}

bool Pcw::driveLoaded(int d) const { return d >= 0 && d < 2 && const_cast<Fdc765&>(fdc).drive(d) != nullptr; }

bool Pcw::driveModified(int d) const {
    if (d < 0 || d > 1) return false;
    Disk* disk = const_cast<Fdc765&>(fdc).drive(d);
    return disk && disk->modified;
}

void Pcw::driveEject(int d) { if (d >= 0 && d < 2) fdc.eject(d); }

// ------------------------------------------------------------------ options

void Pcw::setOption(int id, int value) {
    if (id == OPT_MODEL && (value == 8256 || value == 8512 || value == 9512) && value != model) {
        model = value;
        reset();
    }
}

int Pcw::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return driveLoaded(0);
        case OPT_DISK_MODIFIED: return driveModified(0);
    }
    return 0;
}

// ------------------------------------------------------------------ save states

std::vector<uint8_t> Pcw::saveState() {
    StateWriter w;
    w.u8('P'); w.u8('C'); w.u8('W'); w.u8(1);
    w.u8(MACHINE_PCW);
    w.u16(uint16_t(model));
    w.cpu(cpu);
    w.bytes(bankReg, 4); w.u8(bankForce);
    w.u8(rollerReg); w.u8(scrollReg); w.u8(videoCtl);
    w.u8(uint8_t(intCounter)); w.u32(uint32_t(timerT)); w.u32(uint32_t(pulseT));
    w.u8(uint8_t(fdcRoute)); w.u8(nmiHeld); w.u8(beep);
    w.u8(fdc.motorOn()); w.u8(uint8_t(fdc.cylinder(0))); w.u8(uint8_t(fdc.cylinder(1)));
    w.bytes(ram.data(), size_t(banksFitted()) * 0x4000);
    return w.v;
}

bool Pcw::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'P' || r.u8() != 'C' || r.u8() != 'W' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_PCW) return false;
    int m = r.u16();
    if (m != 8256 && m != 8512 && m != 9512) return false;
    model = m;
    r.cpu(cpu);
    r.bytes(bankReg, 4); bankForce = r.u8();
    rollerReg = r.u8(); scrollReg = r.u8(); videoCtl = r.u8();
    intCounter = r.u8(); timerT = int(r.u32()); pulseT = int(r.u32());
    fdcRoute = r.u8(); nmiHeld = r.u8(); beep = r.u8();
    fdc.setMotor(r.u8());
    fdc.setCylinder(0, r.u8()); fdc.setCylinder(1, r.u8());
    r.bytes(ram.data(), size_t(banksFitted()) * 0x4000);
    for (int b = 0; b < 4; b++) mapBlock(b);
    return r.ok;
}
