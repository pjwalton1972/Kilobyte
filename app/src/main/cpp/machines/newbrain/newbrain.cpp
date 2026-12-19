#include <cstdio>
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include <cstdlib>
#include "newbrain.h"
#include "../rainbow/sectoredsk.h"
#include "../../core/state.h"
#include "../../core/zip.h"
#include <sstream>
#include <algorithm>
#include <cstring>

namespace {
constexpr uint32_t GREEN = 0xFF33FF66u, BLACK = 0xFF000000u, VFD_ON = 0xFF40FFE0u, VFD_OFF = 0xFF0C2A28u;
// The reset and power-up circuits hold for 2.2 s and 5.6 s on the real
// machine; here they are shortened (the ROM waits for the power-up line).
constexpr int64_t RESET_T = NewBrain::CLOCK / 10;
constexpr int64_t PWRUP_T = NewBrain::CLOCK / 4;
}

NewBrain::NewBrain(const uint8_t* roms, size_t len) : cpu(this), fcpu(&fdcBus) {
    if (len >= 0x6000) memcpy(rom, roms, 0x6000);
    if (len >= 0x7000) memcpy(chr, roms + 0x6000, 0x1000);
    if (len >= ROM_LEN) memcpy(cop.rom, roms + 0x7000, 0x400);
    if (len >= EIM_ROM + EIM_ROM_LEN) { memcpy(eimRom, roms + EIM_ROM, EIM_ROM_LEN); hasEimRom = true; }
    if (len >= FDC_ROM + FDC_ROM_LEN) { memcpy(fdcRom, roms + FDC_ROM, FDC_ROM_LEN); hasFdcRom = true; }
    if (len >= PIBOX_ROM + PIBOX_ROM_LEN) {
        memcpy(piboxRom, roms + PIBOX_ROM, PIBOX_ROM_LEN);
        hasPiboxRom = true;
        piboxIs8k = true;
        for (int i = 0x2000; i < 0x4000 && piboxIs8k; i++) piboxIs8k = piboxRom[i] == 0xFF;
    }
    if (len >= PACK_ROM + PACK_ROM_LEN) {
        memcpy(packRom, roms + PACK_ROM, PACK_ROM_LEN);
        hasPackRom = true;
        // a chip whose second half is empty is an 8K one, the same in both halves
        for (auto& p : packRom) for (int s = 0; s < 3; s++) {
            bool empty = true;
            for (int i = 0x2000; i < 0x4000 && empty; i++) empty = p[s][i] == 0xFF;
            packIs8k[&p - packRom][s] = empty;
        }
    }
    fdcBus.nb = this;

    eimRam.assign(0x10000, 0);
    // the EIM's tones: CTC channel 2 counts the EIM's clock and drives channels 0 and 1
    ctc.zc = [this](int c) {
        if (c == 2) { ctc.trigger(0); ctc.trigger(1); }
        else if (c == 0 && !(enrg2 & 0x20)) rck = !rck;
        else if (c == 1 && !(enrg2 & 0x20)) tck = !tck;
    };
    // The only dump of the COP's ROM (MAME's, marked bad) has one bit wrong:
    // its command table sends command A ("show this line") to 2C2h, the
    // middle of an instruction, where the receiving routine is at 2C6h.
    if (cop.rom[0x20A] == 0xC2 && cop.rom[0x2C6] == 0x82 && cop.rom[0x2C7] == 0x3E) {
        cop.rom[0x20A] = 0xC6;
        if (cop.rom[0x231] == 0xA2) cop.rom[0x231] = 0xA6;       // the same dropped bit: JSRP 0A6, the display's flash counter
    }
    cop.io = this;
    reset();
}

void NewBrain::reset() {
    memset(ram, 0, sizeof ram);
    sinceReset = 0; running = false; pwrup = false;
    prnLine.reset();
    enrg = 0; clk = false; clkint = true; copint = true; clkT = 0;
    tvp = rv = fs = w32 = ucr = l80 = false; tvl = 0;
    memset(keys, 0, sizeof keys);
    c405 = 0; d403 = 0; q403 = 0x0F; sr402 = 0; so = 0; tdo = 0; k6 = false; g1 = g3 = true;
    memset(digits, 0, sizeof digits);
    copFrac = 0;
    typeWait = 0; typeKey = -1;
    std::fill(eimRam.begin(), eimRam.end(), 0);
    memset(pr, 0xFF, sizeof pr); psr = 0; anout = 0; rck = tck = anint = false;
    ctc.reset();
    eimEnrg2(0);
    fdc.reset();
    fdcIoDec(0);
    fdcFrac = 0;
    packReg = 0x80;                                   // socket 0 at 8000h, for the start-up check there
    piboxReg = 0;                                     // the PI box powers up with its EPROM in 8K mode
    audioT = 0;
    motor = false; motorHold = 0;
    cpu.reset();
    cop.reset();
}

// ------------------------------------------------------------------ memory

// The EIM's page for an address: with paging off (PSR bit 0), the computer's
// own memory (RAM in the bottom 32K, the EIM's e417 ROM at 8000h, then the
// main ROMs); with it on, from the page registers (two sets, PSR bit 2).
int NewBrain::eimPage(uint16_t a) const {
    int slot = a >> 13;
    if (!(psr & 1)) return slot < 4 ? (0x14 | slot) : slot;
    return pr[((psr >> 2) & 1) << 3 | slot];
}

const uint8_t* NewBrain::eimDecode(uint16_t a, int& block, bool& writable) {
    int p = eimPage(a) & 0x7F;
    uint16_t off = a & 0x1FFF;
    writable = false;
    if ((p & 0xEC) == 0x04) {
        // the computer's memory: RAM blocks 0-3 (bit 4 set), ROM blocks 5-7, or the e417 ROM
        block = ((p & 0x10) ? 0 : 4) | (p & 3);
        if (block == 4) { block = -1; return hasEimRom ? eimRom + 0x4000 + off : nullptr; }
        return nullptr;
    }
    block = -1;
    if ((p & 0xF8) == 0x18) { writable = true; return &eimRam[size_t(p & 7) << 13 | off]; }   // the EIM's 64K
    if ((p & 0xFE) == 0x02) return hasEimRom ? eimRom + ((p & 1) << 13) + off : nullptr;    // e415, e416
    if (p == 0x08 && hasFdc()) return fdcRom + off;                                         // the disc controller's d413
    return nullptr;                                                                         // an expansion card's
}

uint8_t* NewBrain::packAt(uint16_t a, bool& writable) {
    int blk = a >> 13;
    writable = false;
    if (model == 7) {
        if (blk != 4 && !(blk == 3 && (piboxReg & 0x80))) return nullptr;
        int half = blk == 3 ? 1 : 0;
        if ((piboxReg & 3) == 3) { writable = true; return &packRam[a & 0x1FFF]; }   // the 8K RAM, wrapping
        if ((piboxReg & 3) != 0) return nullptr;
        if (piboxIs8k) half = 0;
        return &piboxRom[(half << 13) | (a & 0x1FFF)];
    }
    if (blk != 4 && !(blk == 3 && !(packReg & 0x80))) return nullptr;
    int half = blk == 3 ? 1 : 0;
    if (packReg & 8) { writable = true; return &packRam[a & 0x1FFF]; }
    int s = (packReg >> 1) & 3;
    if (s == 3) return nullptr;
    int k = model == 6 ? 1 : 0;
    if (packIs8k[k][s]) half = 0;
    return &packRom[k][s][(half << 13) | (a & 0x1FFF)];
}

uint8_t NewBrain::read(uint16_t a) {
    if (!pwrup) return rom[0x4000 | (a & 0x1FFF)];          // before power-up, everything is the third ROM
    int blk = a >> 13;
    if (pack()) { bool w; if (uint8_t* p = packAt(a, w)) return *p; }
    if (eim()) {
        bool w;
        const uint8_t* p = eimDecode(a, blk, w);
        if (p) return *p;
        if (blk < 0) return 0xFF;
    }
    if (blk < 4) return ram[(blk << 13) | (a & 0x1FFF)];
    if (blk >= 5) return rom[((blk - 5) << 13) | (a & 0x1FFF)];
    return 0xFF;
}

void NewBrain::write(uint16_t a, uint8_t v) {
    if (!pwrup) return;
    int blk = a >> 13;
    if (pack()) { bool w; if (uint8_t* p = packAt(a, w)) { if (w) *p = v; return; } }
    if (eim()) {
        bool w;
        const uint8_t* p = eimDecode(a, blk, w);
        if (p) { if (w) *const_cast<uint8_t*>(p) = v; return; }
        if (blk < 0) return;
    }
    if (blk < 4) ram[(blk << 13) | (a & 0x1FFF)] = v;
}

// ENRG2: bit 0 the printer interrupt off, 1 the ADC's interrupt on, 2 the DAC
// gated by the receive tone, 3 the CTC's clock (800 or 308 kHz), 4 and 6 the
// two tones on, 5 the serial clocks to the ACIA rather than the tones.
void NewBrain::eimEnrg2(uint8_t v) {
    enrg2 = v;
    if (v & 0x20) { rck = false; tck = false; }
    ctc.extRate[2] = (v & 8) ? 1.0 / 5 : 1.0 / 13;
}

int16_t NewBrain::eimSample() const {
    int s = 0;
    if ((enrg2 & 0x10) && rck) s += 2500;
    if ((enrg2 & 0x40) && tck) s += 2500;
    if (!(enrg2 & 4) || rck) s += (int(anout) - 128) * 20;
    return int16_t(s);
}

// ------------------------------------------------------------------ ports

uint8_t NewBrain::in(uint16_t port) {
    if (model == 7 && (port & 0xFF) >= 0xC0 && (port & 0xFF) <= 0xCF) {
        uint8_t p = port & 0xFF;
        if (p == 0xC8) return 0x02;                    // ACIA: ready to send, nothing come
        return 0x00;                                   // PIO, CTC, status: idle (the printer not busy)
    }
    if (eim()) {
        uint8_t p = port & 0xFF;
        if (p >= 0x20) return 0xFF;
        switch (p) {
            case 0x00: case 0x02: case 0x17: case 0x1A: case 0x1B: return 0xFF;
            case 0x01: eimEnrg2(0xFF); return 0xFF;
            case 0x03: return 0xFF;
            case 0x05: anout = 0xFF; return 0xFF;
            case 0x10: case 0x11: case 0x12: case 0x13: return 0;          // the ADC: nothing on its inputs
            case 0x15: return 0xFF;                                         // the EIM's switches: mains, 40 columns, video
            case 0x18: return 0x02;                                         // the ACIA: ready to send, nothing come
            case 0x19: return 0;
            case 0x1C: case 0x1D: case 0x1E: case 0x1F: return ctc.read(p & 3);
            case 0x14: {
                // the computer's status, with the EIM's interrupts in bits 2, 3 and 6
                uint8_t v = uint8_t(in0x14() & ~0x48);
                v |= uint8_t((anint && (enrg2 & 2)) << 2) | 0x08 | 0x40;
                return v;
            }
        }
    }
    return mainIn(port);
}

uint8_t NewBrain::in0x14() { return mainIn(0x14); }

uint8_t NewBrain::mainIn(uint16_t port) {
    switch ((port >> 2) & 7) {
        case 1:
            if ((port & 3) == 0) clkint = true;                     // CLCLK: clear the clock interrupt
            else if ((port & 3) == 2) return cop.busRead();          // the COP's microbus
            return 0xFF;
        case 5:
            if (port & 2) {
                // RDDK, _CTSD, TPIN, _CTSP: nothing on the V24 port; the printer
                // on its port always ready (_CTSP low)
                return uint8_t(0x5C | 0x01 | 0x02 | (tapeLevel() ? 0x20 : 0));
            } else {
                uint8_t v = 0x5C;
                v |= ((enrg >> 6) & 3) == 2 ? (tapeLevel() ? 1 : 0) : 1;   // TPIN, or 1
                switch ((enrg >> 4) & 3) {
                    case 0: v |= pwrup ? 0 : 2; break;               // POWTEST
                    case 1: break;                                   // _TVCNSL: a TV is connected
                    default: v |= 2; break;
                }
                v |= clkint ? 0x20 : 0;
                v |= copint ? 0x80 : 0;
                return v;
            }
    }
    return 0xFF;
}

void NewBrain::out(uint16_t port, uint8_t v) {
    if (pack() && model != 7 && (port & 0xFF) == 0x80) packReg = v;
    if (model == 7 && (port & 0xFC) == 0xCC) piboxReg = v;                // the PI box's status register                  // the Datapack's or MicroPage's socket (and CLCLK below)
    if (eim()) {
        uint8_t p = port & 0xFF;
        if (p == 0xFF && (port & 0x100)) psr = v;                             // the page select register
        if (p == 0xFF && (port & 0x200) && hasFdc()) fdcIoDec(v);             // the disc controller's
        if (p >= 0x20) return;
        switch (p) {
            case 0x00: case 0x03: case 0x15: case 0x17: case 0x1A: case 0x1B: case 0x18: case 0x19: return;
            case 0x01: eimEnrg2(v); return;
            case 0x02:                                                          // a page register: set by A15-A13 and A12, A11 its top bit
                pr[((port >> 12) & 1) << 3 | (port >> 13)] = uint8_t(~((((port >> 11) & 1) << 7) | (v & 0x7F)));
                return;
            case 0x05: anout = v; return;
            case 0x10: case 0x11: case 0x12: case 0x13: anint = true; return;  // a conversion, done at once
            case 0x1C: case 0x1D: case 0x1E: case 0x1F: ctc.write(p & 3, v); return;
        }
    }
    switch ((port >> 2) & 7) {
        case 1:
            switch (port & 3) {
                case 0: clkint = true; break;                        // CLCLK
                case 2: cop.busWrite(v); break;                      // to the COP: Q, and G0 low
                case 3:                                              // ENRG1
                    enrg = v; clk = v & 1; tvp = (v >> 2) & 1;
                    prnLine.line(v & 0x80, nowT(), [this](uint8_t b) { printer.put(b); });
                    break;
            }
            break;
        case 2:                                                      // TVL: where the screen starts
            tvl = uint16_t((l80 ? 0x04 : 0x02) | (((port >> 6) & 1) << 6) | (v << 7));
            break;
        case 3:                                                      // TVTL: the video modes
            rv = v & 1; fs = (v >> 1) & 1; w32 = (v >> 2) & 1; ucr = (v >> 3) & 1; l80 = (v >> 6) & 1;
            break;
    }
}

// ------------------------------------------------------------------ the COP's wiring

uint8_t NewBrain::inG() {
    // G0 reads back _COPINT; G1-G3 three of the key latch's outputs
    return uint8_t((copint ? 0 : 1) | ((q403 >> 1) & 1) << 1 | (q403 & 1) << 2 | ((q403 >> 3) & 1) << 3);
}

void NewBrain::outG(uint8_t v) {
    copint = !(v & 1);
    g1 = (v >> 1) & 1; g3 = (v >> 3) & 1;
}

uint8_t NewBrain::inIN() { return uint8_t(0x0E | ((q403 >> 2) & 1)); }

void NewBrain::outD(uint8_t v) {
    bool k4 = !(v & 1), nk6 = !(v & 4);
    if (((v >> 1) & 1) != tdo && motor) { tdo = (v >> 1) & 1; recEdge(); }
    tdo = (v >> 1) & 1;
    if (k4) c405 = 0;
    else if (k6 && !nk6) c405 = (c405 + 1) & 0x7F;
    if (!k6 && nk6) d403 = keys[c405 & 0x0F] & 0x0F;
    if (nk6) q403 = d403;
    else {
        q403 = 0x0F;
        // a digit's segments, from the shift register: A B J I x H G2 C x F G1 E K L M D
        auto bit = [&](int n) { return (sr402 >> n) & 1; };
        static const int order[14] = {15, 14, 8, 0, 4, 6, 5, 9, 10, 12, 13, 3, 2, 1};   // a b c d e f g1 g2 h i j k l m
        uint16_t seg = 0;
        for (int s = 0; s < 14; s++) seg |= uint16_t(bit(order[s]) << s);
        digits[c405 & 0x0F] = seg;
    }
    k6 = nk6;
}

// ------------------------------------------------------------------ video

void NewBrain::renderVideo() {
    uint32_t* base = fb + size_t(VFD_H) * W;
    if (!tvp) { std::fill(base, base + size_t(W) * VID_H, BLACK); return; }
    int columns = l80 ? 80 : 40;
    int border = w32 ? columns / 10 : 0;
    uint16_t rowAddr = tvl, addr = tvl;
    int rc = 0;
    uint8_t vsr = 0, grsr = 0;
    // a flag shifts in for each 00 byte: one ends the row, two the frame, three start graphics
    bool qa = true, qb = true, qc = true;
    for (int y = 0; y < VID_H; y++) {
        if (!qc) qc = qb;
        bool grLine = !qa && !qc;
        if (!grLine) addr = rowAddr;
        uint32_t* out = base + size_t(y) * W;
        int x = 0;
        for (int sx = 0; sx < columns; sx++) {
            bool window = sx >= border && sx < columns - border;
            bool count = grLine ? window : (qa || qc || sx < columns - border);
            uint8_t rd = count ? ram[addr & 0x7FFF] : 0;
            if (count) addr++;
            if (qc) { qc = qb; qb = qa; qa = rd != 0; }
            bool gr = !qa && !qc;
            bool en = gr ? window : qc;
            bool rc3 = (rc >> 3) & 1;
            bool txt = !((rd >> 6) & 1) && !((rd >> 5) & 1);
            bool txtq = ucr || txt;
            int r = rc & 7;
            if (rc3 && txt) r = 7;
            uint16_t ca = uint16_t((ucr << 11) | (r << 8) | ((((rd >> 7) & 1) && fs) << 7) | (rd & 0x7F));
            uint8_t crd = chr[ca & 0xFFF];
            bool crd0 = crd & 1;
            bool ldvsr = !(((!rc3 ^ crd0) || gr) || txtq);
            if (!ldvsr && !gr) vsr = uint8_t((crd & 0xFE) | (crd0 && txtq));
            if (gr) grsr = rd;
            for (int i = 0; i < 8; i++) {
                bool on = en && ((gr ? (grsr & 1) : (vsr >> 7)) ^ rv);
                uint32_t c = on ? GREEN : BLACK;
                if (x < W) out[x++] = c;
                if (columns == 40 && x < W) out[x++] = c;
                grsr >>= 1; vsr <<= 1;
            }
        }
        while (x < W) out[x++] = BLACK;
        if (!grLine && ++rc == (ucr ? 8 : 10)) { rc = 0; rowAddr += l80 ? 128 : 64; }
    }
}

// The 16 fourteen-segment digits of the display, in a strip at the top.
// (On the NewBrain A, which has no TV, the display is the whole screen.)
void NewBrain::renderVfd() {
    bool big = model == 4;
    int top = 0, bottom = big ? H : VFD_H;
    std::fill(fb, fb + size_t(W) * bottom, 0xFF101010u);
    const int cw = 40, x0 = 0;
    const int dw = big ? 26 : 20, dh = big ? 96 : 26, th = big ? 4 : 2;
    const int y0 = big ? (H - dh) / 2 : 4;
    auto line = [&](int xa, int ya, int xb, int yb, uint32_t c) {
        int n = std::max(std::abs(xb - xa), std::abs(yb - ya));
        for (int i = 0; i <= n; i++) {
            int x = xa + (n ? (xb - xa) * i / n : 0), y = ya + (n ? (yb - ya) * i / n : 0);
            for (int dy = 0; dy < (big ? th : 1); dy++)
                for (int dx = 0; dx < th; dx++)
                    if (x + dx >= 0 && x + dx < W && y + dy >= top && y + dy < bottom) fb[(y + dy) * W + x + dx] = c;
        }
    };
    (void)x0;
    for (int dgt = 0; dgt < 16; dgt++) {
        uint16_t s = digits[dgt];
        int L = dgt * cw + (big ? 7 : 10), R = L + dw, T = y0, B = y0 + dh, M = (T + B) / 2, C = (L + R) / 2;
        struct Seg { int xa, ya, xb, yb; };
        const Seg segs[14] = {
            {L, T, R, T}, {R, T, R, M}, {R, M, R, B}, {L, B, R, B}, {L, M, L, B}, {L, T, L, M},
            {L, M, C, M}, {C, M, R, M}, {L, T, C, M}, {C, T, C, M}, {R, T, C, M}, {L, B, C, M}, {C, M, C, B}, {R, B, C, M},
        };
        for (int k = 0; k < 14; k++) line(segs[k].xa, segs[k].ya, segs[k].xb, segs[k].yb, (s >> k) & 1 ? VFD_ON : VFD_OFF);
    }
}

std::string NewBrain::vfdText() const {
    // a rough reading of the display, for tests: segment patterns of common characters
    struct P { uint16_t s; char c; };
    static const P pats[] = {
        {0x003F, '0'}, {0x0006, '1'}, {0x00DB, '2'}, {0x008F, '3'}, {0x00E6, '4'}, {0x00ED, '5'}, {0x00FD, '6'}, {0x0007, '7'},
        {0x00FF, '8'}, {0x00EF, '9'}, {0x00F7, 'A'}, {0x0039, 'C'}, {0x00F9, 'E'}, {0x0071, 'F'}, {0x00F6, 'H'}, {0x0038, 'L'},
        {0x00F3, 'P'}, {0x003E, 'U'}, {0x0000, ' '},
    };
    std::string out;
    for (int i = 0; i < 16; i++) {
        char c = '?';
        for (auto& p : pats) if (p.s == (digits[i] & 0x3FFF)) { c = p.c; break; }
        out += c;
    }
    return out;
}

// ------------------------------------------------------------------ running

int NewBrain::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    while (cpu.t < FRAME_T) {
        int32_t t0 = cpu.t;
        if (!running) cpu.t += 4;                                    // held in reset
        else if (intLine() && cpu.iff1 && !cpu.eiDelay) cpu.interrupt(0xFF);
        else cpu.step();
        int dt = cpu.t - t0;
        sinceReset += dt;
        if (!running && sinceReset >= RESET_T) running = true;
        if (!pwrup && sinceReset >= PWRUP_T) pwrup = true;
        // the COP: one instruction cycle every 16 clocks
        if (running) {
            copFrac += dt;
            while (copFrac >= 16) {
                copFrac -= 16;
                cop.cycle();
                copCycles++;
                if (!recBits.empty() && copCycles - recLast > 2000) recEndBlock();   // the signal has stopped: a block ends
                // a tape motor's relay: driven while its G line and K6 are low, dropping out ~40 ms after
                bool drive = !k6 && (!g1 || !g3);
                if (drive) { motor = true; motorHold = 10000; }
                else if (motorHold > 0 && --motorHold == 0) motor = false;
                if (motor && tapeOn && !tapeEdges.empty()) {
                    tapePos++;
                    while (tapeIdx < tapeEdges.size() && tapeEdges[tapeIdx] <= tapePos) tapeIdx++;
                }
            }
        }
        if (hasFdc() && fRun) {
            // the disc controller's Z80, at the same 4 MHz
            fdcFrac += dt;
            while (fdcFrac > 0) {
                int32_t f0 = fcpu.t;
                fcpu.step();
                fdcFrac -= fcpu.t - f0;
                fdc.tick(fcpu.t - f0);
                if (fcpu.t > (1 << 30)) fcpu.t = 0;
            }
        }
        if (eim()) {
            ctc.tick(dt);
            // the sound, one sample at a time
            int64_t want = int64_t(cpu.t) * SAMPLE_RATE / 50 / FRAME_T;
            while (audioT < want && audioT < maxSamples) audio[audioT++] = eimSample();
        }
        // the 50 Hz clock interrupt
        clkT += dt;
        if (clkT >= FRAME_T) { clkT -= FRAME_T; clkint = false; }
    }
    cpu.t -= FRAME_T;
    frameBase += FRAME_T;
    prnLine.poll(nowT(), [this](uint8_t b) { printer.put(b); });
    // once the tape has stopped inside the first file's last block, RUN it
    // (NEW LINE ends a LOAD); after each later file, NEW LINE again for the program that loaded it
    if (runAfterFile >= 0 && size_t(runAfterFile) < tapeEnds.size() && tapePos >= tapeEnds[runAfterFile] && !motor) {
        typeQueue += runAfterFile == 0 ? "\r~RUN\r" : "\r";
        runAfterFile = size_t(runAfterFile) + 1 < tapeEnds.size() ? runAfterFile + 1 : -1;
    }
    int n = std::min(maxSamples, SAMPLE_RATE / 50);
    if (eim()) { while (audioT < n) audio[audioT++] = eimSample(); audioT = 0; }
    else std::fill(audio, audio + n, int16_t(0));
    renderVfd();
    if (model != 4) renderVideo();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ keyboard

void NewBrain::setKey(int key, bool down) {
    if (key < 0 || key >= 64) return;
    uint8_t bit = uint8_t(1 << (key & 3));
    if (down) keys[key >> 2] |= bit; else keys[key >> 2] &= uint8_t(~bit);
}

namespace {
struct TypeKey { char c; int key; bool shift; };
const TypeKey TYPE_KEYS[] = {
    {'\r', 13 * 4 + 1, false}, {'\n', 13 * 4 + 1, false}, {' ', 14 * 4 + 2, false},
    {'U', 2 * 4 + 0, false}, {'8', 2 * 4 + 1, false}, {'7', 2 * 4 + 2, false}, {'\'', 2 * 4 + 2, true}, {'J', 2 * 4 + 3, false},
    {'I', 3 * 4 + 0, false}, {'9', 3 * 4 + 1, false}, {'6', 3 * 4 + 2, false}, {'&', 3 * 4 + 2, true}, {'N', 3 * 4 + 3, false},
    {'Y', 4 * 4 + 0, false}, {'0', 4 * 4 + 1, false}, {'5', 4 * 4 + 2, false}, {'%', 4 * 4 + 2, true}, {'M', 4 * 4 + 3, false},
    {'O', 5 * 4 + 0, false}, {'(', 5 * 4 + 1, false}, {'[', 5 * 4 + 1, true}, {'4', 5 * 4 + 2, false}, {'$', 5 * 4 + 2, true},
    {',', 5 * 4 + 3, false}, {'<', 5 * 4 + 3, true},
    {'L', 6 * 4 + 0, false}, {')', 6 * 4 + 1, false}, {']', 6 * 4 + 1, true}, {'3', 6 * 4 + 2, false}, {'#', 6 * 4 + 2, true},
    {'.', 6 * 4 + 3, false}, {'>', 6 * 4 + 3, true},
    {';', 7 * 4 + 0, false}, {':', 7 * 4 + 0, true}, {'*', 7 * 4 + 1, false}, {'2', 7 * 4 + 2, false}, {'"', 7 * 4 + 2, true}, {'B', 7 * 4 + 3, false},
    {'H', 8 * 4 + 0, false}, {'1', 8 * 4 + 2, false}, {'!', 8 * 4 + 2, true}, {'V', 8 * 4 + 3, false},
    {'G', 9 * 4 + 0, false}, {'P', 9 * 4 + 1, false}, {'T', 9 * 4 + 2, false}, {'C', 9 * 4 + 3, false},
    {'F', 10 * 4 + 0, false}, {'=', 10 * 4 + 1, false}, {'@', 10 * 4 + 1, true}, {'R', 10 * 4 + 2, false}, {'X', 10 * 4 + 3, false},
    {'D', 11 * 4 + 0, false}, {'-', 11 * 4 + 1, false}, {'\\', 11 * 4 + 1, true}, {'E', 11 * 4 + 2, false}, {'Z', 11 * 4 + 3, false},
    {'S', 12 * 4 + 0, false}, {'+', 12 * 4 + 1, false}, {'^', 12 * 4 + 1, true}, {'W', 12 * 4 + 2, false},
    {'A', 13 * 4 + 0, false}, {'Q', 13 * 4 + 2, false}, {'K', 13 * 4 + 3, false},
    {'/', 14 * 4 + 0, false}, {'?', 14 * 4 + 0, true},
};
}

void NewBrain::typeStep() {
    if (shiftLead > 0) { if (--shiftLead == 0) { setKey(typeKey, true); typeWait = 4; } return; }
    if (shiftTail > 0) { if (--shiftTail == 0) setKey(KEY_SHIFT, false); return; }
    if (typeWait > 0) { typeWait--; return; }
    if (typeKey >= 0) {
        setKey(typeKey, false);
        typeKey = -1; typeWait = 3;
        if (typeShift) { shiftTail = 3; typeShift = false; }
        return;
    }
    while (!typeQueue.empty()) {
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        if (c == '~') { typeWait = 50; return; }                       // a pause while the machine catches up
        if (c == '\x01') { typeKey = KEY_DOWN; typeShift = false; setKey(typeKey, true); typeWait = 4; return; }   // cursor down
        bool upper = c >= 'A' && c <= 'Z';
        if (c >= 'a' && c <= 'z') c = char(c - 32);
        for (auto& k : TYPE_KEYS) {
            if (k.c != c) continue;
            typeKey = k.key; typeShift = k.shift || upper;
            if (typeShift) { setKey(KEY_SHIFT, true); shiftLead = 5; return; }
            setKey(typeKey, true);
            typeWait = 4;
            return;
        }
    }
}

// A file as the COP writes it to tape: each block (00, its 16-bit length,
// the data, a 12-byte trailer) after a lead-in, each byte as a 1 start bit,
// eight bits from the top and a 0 stop bit; a 1 is two short cycles and a 0
// one long one, the same length.
void NewBrain::tapeAppend(const std::vector<uint8_t>& f) {
    uint32_t t = tapeEdges.empty() ? 20000 : tapeEdges.back() + 20000;     // quiet before the file
    uint32_t lastData = t;
    auto edge = [&](uint32_t dt) { t += dt; tapeEdges.push_back(t); };
    auto bit = [&](int one) { if (one) { edge(54); edge(54); edge(54); edge(54); } else { edge(108); edge(108); } };
    auto byte = [&](uint8_t v) { bit(1); for (int i = 7; i >= 0; i--) bit((v >> i) & 1); bit(0); };
    size_t i = 0;
    while (i + 3 <= f.size()) {
        size_t len = f[i + 1] | (f[i + 2] << 8);
        size_t end = std::min(f.size(), i + 3 + len + 12);
        // the lead-in: 8192 changes, long and short cycles in turn
        for (int k = 0; k < 2048; k++) { edge(138); edge(70); edge(70); edge(138); }
        lastData = t;                                                  // where the last block starts
        for (size_t k = i; k < end; k++) byte(f[k]);
        edge(9700);                                                    // the gap after a block
        i = end;
    }
    if (tapeEdges.size() & 1) edge(100);                               // end low
    tapeEnds.push_back(lastData);
}

// SAVE: each change of the tape output. Short gaps (about 56 cycles, four
// to a bit) are 1s and long ones (about 108, two to a bit) 0s; the lead-in's
// 70s and 138s and the silence after a block end one.
void NewBrain::recEdge() {
    int64_t dt = copCycles - recLast;
    recLast = copCycles;
    if (dt < 66) { recLongs = 0; if (++recShorts == 4) { recShorts = 0; recBits.push_back(1); } }
    else if (dt >= 90 && dt < 125) { recShorts = 0; if (++recLongs == 2) { recLongs = 0; recBits.push_back(0); } }
    else { recShorts = recLongs = 0; if (!recBits.empty()) recEndBlock(); }
}

void NewBrain::recEndBlock() {
    // bytes: a 1 start bit, eight bits from the top, a 0 stop bit
    std::vector<uint8_t> bytes;
    for (size_t j = 0; j + 10 <= recBits.size();) {
        if (recBits[j] != 1) { j++; continue; }
        uint8_t v = 0;
        for (int k = 1; k <= 8; k++) v = uint8_t((v << 1) | recBits[j + k]);
        bytes.push_back(v);
        j += 10;
    }
    recBits.clear(); recShorts = recLongs = 0;
    if (bytes.size() < 15 || bytes[0] != 0) return;
    size_t len = bytes[1] | (bytes[2] << 8);
    if (bytes.size() < 3 + len + 12) return;
    bytes.resize(3 + len + 12);
    uint8_t kind = bytes[3 + len];
    if (kind & 0x80) {
        // a file's first block, naming it
        recFile = bytes;
        recName.assign(bytes.begin() + 3, bytes.begin() + 3 + std::min<size_t>(len, 40));
        for (auto& c : recName) if (c == '/' || c == '\\' || c < 32) c = '_';
        if (recName.empty()) recName = "file";
    } else if (!recFile.empty()) {
        recFile.insert(recFile.end(), bytes.begin(), bytes.end());
        if (kind & 0x40) {
            // the last block: the file is done
            tapeFiles.push_back({recName, recFile});
            tapeDirty = true;
            recFile.clear();
        }
    }
}

namespace {
uint32_t crc32of(const std::vector<uint8_t>& d) { return uint32_t(crc32(0, d.data(), uInt(d.size()))); }
void put16(std::vector<uint8_t>& o, uint32_t v) { o.push_back(uint8_t(v)); o.push_back(uint8_t(v >> 8)); }
void put32(std::vector<uint8_t>& o, uint32_t v) { put16(o, v & 0xFFFF); put16(o, v >> 16); }
}

std::vector<uint8_t> NewBrain::tapeImage() {
    if (!tapeDirty) return {};
    // a ZIP (stored) of the files, with their order in _dir.txt
    std::vector<std::pair<std::string, std::vector<uint8_t>>> entries;
    std::string dir;
    for (auto& f : tapeFiles) dir += f.first + "\n";
    entries.push_back({"_dir.txt", std::vector<uint8_t>(dir.begin(), dir.end())});
    for (auto& f : tapeFiles) entries.push_back(f);
    std::vector<uint8_t> out, central;
    for (auto& e : entries) {
        uint32_t off = uint32_t(out.size()), crc = crc32of(e.second), n = uint32_t(e.second.size());
        put32(out, 0x04034B50); put16(out, 10); put16(out, 0); put16(out, 0); put16(out, 0); put16(out, 0x21);
        put32(out, crc); put32(out, n); put32(out, n); put16(out, uint32_t(e.first.size())); put16(out, 0);
        out.insert(out.end(), e.first.begin(), e.first.end());
        out.insert(out.end(), e.second.begin(), e.second.end());
        put32(central, 0x02014B50); put16(central, 20); put16(central, 10); put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0x21);
        put32(central, crc); put32(central, n); put32(central, n); put16(central, uint32_t(e.first.size()));
        put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0); put32(central, 0); put32(central, off);
        central.insert(central.end(), e.first.begin(), e.first.end());
    }
    uint32_t cdOff = uint32_t(out.size());
    out.insert(out.end(), central.begin(), central.end());
    put32(out, 0x06054B50); put16(out, 0); put16(out, 0); put16(out, uint32_t(entries.size())); put16(out, uint32_t(entries.size()));
    put32(out, uint32_t(central.size())); put32(out, cdOff); put16(out, 0);
    return out;
}

bool NewBrain::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "td0" || ext == "imd" || ext == "dsk") {
        // a disc: it needs the disc controller (and so the EIM)
        if (!hasFdcRom) { err = "Discs need the disc controller's ROMs in newbrain.rom"; return false; }
        if (model != 3) { model = 3; reset(); }
        if (!driveLoad(0, data, len, ext, err)) return false;
        if (autoStart) {
            reset();
            typeQueue = "\x01~\x01~\r";                                // CP/M 2.2 from the paged system's menu
            typeWait = 200;
        }
        return true;
    }
    std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
    if (ext == "zip" || ext == "nbt") {
        // a tape's files, in the order its _dir.txt gives (the BASIC file first otherwise)
        std::vector<zip::Entry> all;
        if (!zip::read(data, len, all) || all.empty()) { err = "Can't read this archive"; return false; }
        auto base = [](const std::string& n) { size_t s = n.find_last_of('/'); return s == std::string::npos ? n : n.substr(s + 1); };
        std::vector<std::string> order;
        for (auto& e : all) if (base(e.name) == "_dir.txt") {
            std::istringstream in(std::string(e.data.begin(), e.data.end()));
            std::string line;
            while (std::getline(in, line)) { while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back(); if (!line.empty()) order.push_back(line); }
        }
        if (order.empty()) {
            for (auto& e : all) { std::string b = base(e.name); if (!b.empty() && b != "_dir.txt" && b.find('.') != std::string::npos && b.substr(b.size() - 4) == ".bas") order.push_back(b); }
            for (auto& e : all) { std::string b = base(e.name); if (!b.empty() && b != "_dir.txt" && (b.size() < 4 || b.substr(b.size() - 4) != ".bas")) order.push_back(b); }
        }
        for (auto& n : order) for (auto& e : all) if (base(e.name) == n && !e.data.empty()) { files.push_back({n, e.data}); break; }
    } else if (ext == "bas" || ext == "dat") {
        files.push_back({"", std::vector<uint8_t>(data, data + len)});
    } else { err = "The NewBrain takes its tape files (.bas, .dat) or a ZIP of a tape"; return false; }
    if (files.empty()) { err = "No NewBrain tape files found"; return false; }
    for (auto& f : files) if (f.second.size() < 3 || f.second[0] != 0) { err = "Not a NewBrain tape file"; return false; }
    tapeEject();
    for (auto& f : files) {
        tapeAppend(f.second);
        std::string name = f.first;
        if (name.empty()) { size_t n = f.second[1] | (f.second[2] << 8); name.assign(f.second.begin() + 3, f.second.begin() + 3 + std::min(n, f.second.size() - 3)); }
        tapeFiles.push_back({name, f.second});
    }
    tapeOn = true;
    if (autoStart) {
        reset();
        tapeOn = true;
        // after the sign-on, LOAD the first file, then RUN it
        // (with the EIM, choose BASIC from the paged system's menu first)
        typeQueue = eim() ? "\r~~~LOAD\r" : "LOAD\r";
        typeWait = 200;                                                // BASIC (or the menu) is ready after about 3 s
        runAfterFile = 0;
    }
    return true;
}

// ------------------------------------------------------------------ options and state

void NewBrain::setOption(int id, int value) {
    if (id == OPT_MODEL && value >= 1 && value <= 7 && value != model) { model = value; reset(); }
}

int NewBrain::getOption(int id) const { return id == OPT_MODEL ? model : id == OPT_TAPE_MODIFIED ? tapeDirty : 0; }

std::vector<uint8_t> NewBrain::saveState() {
    StateWriter w;
    w.u8('N'); w.u8('B'); w.u8('R'); w.u8(3);
    w.u8(MACHINE_NEWBRAIN);
    w.cpu(cpu);
    w.bytes(reinterpret_cast<const uint8_t*>(&cop), sizeof cop);
    w.u8(running); w.u8(pwrup); w.u8(enrg); w.u8(clk); w.u8(clkint); w.u8(copint); w.u32(uint32_t(clkT));
    w.u8(tvp); w.u8(rv); w.u8(fs); w.u8(w32); w.u8(ucr); w.u8(l80); w.u16(tvl);
    w.u8(c405); w.u8(d403); w.u8(q403); w.u16(sr402); w.u8(uint8_t(so)); w.u8(uint8_t(tdo)); w.u8(k6); w.u8(g1); w.u8(g3);
    for (auto d : digits) w.u16(d);
    w.u32(uint32_t(copFrac));
    w.bytes(ram, sizeof ram);
    // the EIM
    w.u8(uint8_t(model));
    if (eim()) {
        w.bytes(eimRam.data(), eimRam.size());
        w.bytes(pr, sizeof pr); w.u8(psr); w.u8(enrg2); w.u8(anout); w.u8(rck); w.u8(tck); w.u8(anint);
        for (auto& c : ctc.ch) {
            w.u8(c.ctrl); w.u8(c.tc); w.u16(uint16_t(c.count)); w.u8(c.waitTc); w.u8(c.running);
            w.u32(uint32_t(c.pre)); w.u8(c.irq.pend); w.u8(c.irq.service);
        }
        w.u8(ctc.vector);
    }
    if (model == 5 || model == 6) { w.u8(packReg); w.bytes(packRam, sizeof packRam); }
    if (model == 7) { w.u8(piboxReg); w.bytes(packRam, sizeof packRam); }
    if (model == 3) {
        w.cpu(fcpu);
        w.u8(fPaging); w.u8(fMa16); w.u8(fAtt); w.u8(fPa15); w.u8(fRun); w.u8(fTc);
        w.u32(uint32_t(fdcFrac));
        w.u8(fdc.motorOn()); w.u8(uint8_t(fdc.cylinder(0))); w.u8(uint8_t(fdc.cylinder(1)));
    }
    return w.v;
}

bool NewBrain::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'N' || r.u8() != 'B' || r.u8() != 'R') return false;
    int ver = r.u8();
    if (ver < 1 || ver > 3) return false;
    if (r.u8() != MACHINE_NEWBRAIN) return false;
    r.cpu(cpu);
    Cop420::Io* keep = cop.io;
    uint8_t romCopy[0x400]; memcpy(romCopy, cop.rom, sizeof romCopy);
    r.bytes(reinterpret_cast<uint8_t*>(&cop), sizeof cop);
    cop.io = keep; memcpy(cop.rom, romCopy, sizeof romCopy);
    running = r.u8(); pwrup = r.u8(); enrg = r.u8(); clk = r.u8(); clkint = r.u8(); copint = r.u8(); clkT = int(r.u32());
    tvp = r.u8(); rv = r.u8(); fs = r.u8(); w32 = r.u8(); ucr = r.u8(); l80 = r.u8(); tvl = r.u16();
    c405 = r.u8(); d403 = r.u8(); q403 = r.u8(); sr402 = r.u16(); so = r.u8(); tdo = r.u8(); k6 = r.u8(); g1 = r.u8(); g3 = r.u8();
    for (auto& d : digits) d = r.u16();
    copFrac = int(r.u32());
    r.bytes(ram, sizeof ram);
    model = ver >= 2 ? r.u8() : 1;
    if (model < 1 || model > 7) model = 1;
    if (eim()) {
        r.bytes(eimRam.data(), eimRam.size());
        r.bytes(pr, sizeof pr); psr = r.u8(); uint8_t e2 = r.u8(); anout = r.u8();
        eimEnrg2(e2); rck = r.u8(); tck = r.u8(); anint = r.u8();
        for (auto& c : ctc.ch) {
            c.ctrl = r.u8(); c.tc = r.u8(); c.count = r.u16(); c.waitTc = r.u8(); c.running = r.u8();
            c.pre = double(r.u32()); c.irq.pend = r.u8(); c.irq.service = r.u8(); c.ext = 0;
        }
        ctc.vector = r.u8();
    }
    if ((model == 5 || model == 6) && ver >= 3) { packReg = r.u8(); r.bytes(packRam, sizeof packRam); }
    if (model == 7 && ver >= 3) { piboxReg = r.u8(); r.bytes(packRam, sizeof packRam); }
    if (model == 3 && ver >= 3) {
        r.cpu(fcpu);
        fPaging = r.u8(); fMa16 = r.u8(); fAtt = r.u8(); fPa15 = r.u8(); fRun = r.u8(); fTc = r.u8();
        fdcFrac = int32_t(r.u32());
        fdc.setMotor(r.u8());
        fdc.setCylinder(0, r.u8()); fdc.setCylinder(1, r.u8());
    }
    sinceReset = PWRUP_T;
    return r.ok;
}

// ------------------------------------------------------------------ the disc controller

// The EIM's view for another bus master: A16 picks the set of page registers.
uint8_t NewBrain::pagedRead(uint32_t a) {
    int p = pr[((a >> 16) & 1) << 3 | ((a >> 13) & 7)] & 0x7F;
    uint16_t off = a & 0x1FFF;
    if ((p & 0xEC) == 0x04) {
        int blk = ((p & 0x10) ? 0 : 4) | (p & 3);
        if (blk == 4) return hasEimRom ? eimRom[0x4000 + off] : 0xFF;
        if (blk < 4) return ram[blk << 13 | off];
        return rom[((blk - 5) << 13) | off];
    }
    if ((p & 0xF8) == 0x18) return eimRam[size_t(p & 7) << 13 | off];
    if ((p & 0xFE) == 0x02) return hasEimRom ? eimRom[((p & 1) << 13) + off] : 0xFF;
    if (p == 0x08 && hasFdc()) return fdcRom[off];
    return 0xFF;
}

void NewBrain::pagedWrite(uint32_t a, uint8_t v) {
    int p = pr[((a >> 16) & 1) << 3 | ((a >> 13) & 7)] & 0x7F;
    uint16_t off = a & 0x1FFF;
    if ((p & 0xEC) == 0x04) {
        int blk = ((p & 0x10) ? 0 : 4) | (p & 3);
        if (blk < 4) ram[blk << 13 | off] = v;
        return;
    }
    if ((p & 0xF8) == 0x18) eimRam[size_t(p & 7) << 13 | off] = v;
}

// The controller's own address space: its ROM (d417) at 0000h, then a window:
// A14-A0, with PA15 for A15, onto the computer's bus, or through the EIM's
// page registers (MA16 picking the set) when paging.
uint8_t NewBrain::FdcBus::read(uint16_t a) {
    if (a < 0x2000) return nb->fdcRom[0x2000 + a];
    uint16_t ca = uint16_t((nb->fPa15 ? 0x8000 : 0) | (a & 0x7FFF));
    return nb->fPaging ? nb->pagedRead((uint32_t(nb->fMa16) << 16) | ca) : nb->read(ca);
}

void NewBrain::FdcBus::write(uint16_t a, uint8_t v) {
    if (a < 0x2000) return;
    uint16_t ca = uint16_t((nb->fPa15 ? 0x8000 : 0) | (a & 0x7FFF));
    if (nb->fPaging) nb->pagedWrite((uint32_t(nb->fMa16) << 16) | ca, v);
    else nb->write(ca, v);
}

// I/O (A0, A4-A6): 00/01 the 765, 20 the auxiliary latch, 40 the control port
uint8_t NewBrain::FdcBus::in(uint16_t port) {
    switch (port & 0x61) {
        case 0x00: return nb->fdc.readStatus();
        case 0x01: return nb->fdc.readData();
        case 0x40: case 0x41:
            return uint8_t((nb->fAtt << 7) | (nb->fPaging << 6) | (nb->fdc.irq() << 5));
    }
    return 0xFF;
}

void NewBrain::FdcBus::out(uint16_t port, uint8_t v) {
    switch (port & 0x61) {
        case 0x01: nb->fdc.writeData(v); break;
        case 0x20: case 0x21: nb->fdcAux(v); break;
    }
}

// the auxiliary latch: bit 0 the motors, 1 the 765's reset, 2 terminal count, 5 PA15
void NewBrain::fdcAux(uint8_t v) {
    fdc.setMotor(v & 1);
    if (v & 2) fdc.reset();
    bool tc = v & 4;
    if (tc && !fTc) fdc.terminalCount();
    fTc = tc;
    fPa15 = v & 0x20;
}

// written by the computer (port FFh with A9): bit 0 paging, 2 MA16, 5 the
// controller running (low holds it in reset), 7 attention
void NewBrain::fdcIoDec(uint8_t v) {
    fPaging = v & 1;
    fMa16 = v & 4;
    fAtt = v & 0x80;
    bool run = v & 0x20;
    if (!run) { fdcAux(0); fcpu.reset(); fdcFrac = 0; }
    fRun = run;
}

bool NewBrain::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d > 1) { err = "The disc controller has two drives here"; return false; }
    std::vector<uint8_t> conv;
    if (ext == "td0" || ext == "imd") {
        SectorDisk sd;
        sd.keepSectors = true;
        if (!sd.load(data, len, ext, err)) return false;
        if (sd.sectors.empty()) { err = "The disc image has no readable sectors"; return false; }
        conv = sectorsToEdsk(sd.sectors);
        data = conv.data(); len = conv.size();
    }
    auto disk = std::make_unique<Disk>();
    if (!disk->load(data, len, err)) return false;
    fdc.insert(d, std::move(disk));
    driveExt[d] = ext;
    return true;
}
std::vector<uint8_t> NewBrain::driveImage(int d) { Disk* k = fdc.drive(d); return k ? k->save() : std::vector<uint8_t>{}; }
bool NewBrain::driveLoaded(int d) const { return const_cast<Fdc765&>(fdc).drive(d) != nullptr; }
bool NewBrain::driveModified(int d) const { Disk* k = const_cast<Fdc765&>(fdc).drive(d); return k && k->modified; }
void NewBrain::driveEject(int d) { fdc.eject(d); }
