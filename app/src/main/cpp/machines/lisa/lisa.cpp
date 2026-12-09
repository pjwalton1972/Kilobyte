// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "lisa.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <chrono>
#include <cstdlib>

namespace {

uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
void put32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }

// DiskCopy 4.2 checksum: add big-endian words, rotate right.
uint32_t dcSum(const uint8_t* p, size_t n) {
    uint32_t s = 0;
    for (size_t i = 0; i + 1 < n; i += 2) { s += uint32_t(p[i]) << 8 | p[i + 1]; s = (s >> 1) | (s << 31); }
    return s;
}

// ProFile images (as made by LisaEm and the tools around it) keep the blocks
// in the drive's interleaved order: logical block -> position in the image.
long deinterleave5(long b) {
    static const int off[32] = {0, 13, 10, 7, 4, 1, 14, 11, 8, 5, 2, 15, 12, 9, 6, 3,
                                16, 29, 26, 23, 20, 17, 30, 27, 24, 21, 18, 31, 28, 25, 22, 19};
    return off[b & 31] + b - (b & 31);
}

// The ProFile's spare table, returned for block $FFFFFF.
void spareTable(uint8_t* t, uint32_t blocks) {
    memset(t, 0, 532);
    memcpy(t, "PROFILE      ", 13);
    if (blocks > 9728) { memcpy(t + 8, "10M ", 4); t[15] = 0x10; }
    t[16] = 0x03; t[17] = 0x98;                // firmware 3.98
    t[18] = uint8_t(blocks >> 16); t[19] = uint8_t(blocks >> 8); t[20] = uint8_t(blocks);
    t[21] = 0x02; t[22] = 0x14;                // 532 bytes per block
    t[23] = 32;                                // spares
    t[26] = 0xFF; t[27] = 0xFF; t[28] = 0xFF;
}

constexpr int VIA_DIV = 10;                    // VIA clock = CPU / 10

// Interrupt state from the floppy controller's shared RAM.
constexpr int F_GO = 0, F_FUNC = 1, F_DRIVE = 2, F_SIDE = 3, F_SECTOR = 4, F_TRACK = 5, F_SPEED = 6, F_CONFIRM = 7,
              F_STATUS = 8, F_TYPE = 0xA, F_ROMVER = 0x18, F_DISKIN = 0x20, F_MASK = 0x2D, F_INTRES = 0x2E, F_INTSTAT = 0x2F;

} // namespace

Lisa::Lisa(const uint8_t* roms, size_t romLen) : cpu(this) {
    cpu.prefetchFaults = true;
    rom.assign(0x4000, 0xFF);
    if (romLen >= 0x4000) memcpy(rom.data(), roms, 0x4000);
    if (romLen >= 0x4100) memcpy(vprom, roms + 0x4000, 256);
    ram.assign(RAM_SIZE, 0);
    analyzeVideo();
    powerOn();
}

// ------------------------------------------------------------------ video

void Lisa::analyzeVideo() {
    // Run the state PROM through a whole frame. Based on MAME's lisavideo.cpp
    // (BSD-3-Clause, Olivier Galibert): see licenses/NOTICES.txt.
    vstates.clear();
    int counter = 0, address = 0, y = 0;
    for (int guard = 0; guard < 40000; guard++) {
        uint8_t v = vprom[counter | (address & 0x100 ? 0x40 : 0) | (address & 0x4000 ? 0x80 : 0)];
        vstates.push_back({uint16_t(address), v});
        if (v & 0x04) address++;
        if (v & 0x08) break;
        if (v & 0x01) { counter = 0; y++; }
        else counter = (counter + 1) & 0x3F;
    }
    if (vstates.size() < 1000) {                // no PROM: a plain 60 Hz frame
        vstates.assign(20776, VState{0, 0x36});
        for (size_t i = 20388; i < vstates.size(); i++) vstates[i].bits &= ~0x20;
    }
    frameCycles = int(vstates.size()) * 4;
    vintStart = 0;
    for (size_t i = 0; i < vstates.size(); i++) if (!(vstates[i].bits & 0x20)) { vintStart = int(i); break; }
    // lines are 56 states; the boot ROM samples a blanking line then a display line, from position 8
    const int line = 56;
    int blankLine = vintStart / line;
    for (int k = 0; k < line; k++) {
        size_t a = size_t(blankLine * line + (8 + k) % line), b = size_t((8 + k) % line);
        snSeq[k] = a < vstates.size() ? (vstates[a].bits >> 7) : 0;
        snSeq[line + k] = vstates[b].bits >> 7;
    }
}

void Lisa::videoTick() {
    int idx = stateIndex();
    bool wrapped = idx < lastStateIdx;
    if (wrapped) vintRaw = false;
    if ((wrapped || lastStateIdx < vintStart) && idx >= vintStart && !vintRaw) {
        vintRaw = true;
        snCount = 0;
        if (!vtmsk) vintMasked = true;
    }
    lastStateIdx = idx;
}

void Lisa::renderFrame() {
    uint32_t base = uint32_t(videoBase & 0x3F) << 15;
    const int words = W / 16;
    for (int y = 0; y < H; y++) {
        uint32_t* d = fb + y * W;
        uint32_t a = (base + uint32_t(y * words * 2)) & (RAM_SIZE - 1);
        for (int x = 0; x < words; x++, a += 2) {
            uint16_t v = uint16_t(ram[a & (RAM_SIZE - 1)] << 8 | ram[(a + 1) & (RAM_SIZE - 1)]);
            for (int b = 15; b >= 0; b--) *d++ = (v >> b) & 1 ? 0xFF000000u : 0xFFFFFFFFu;
        }
    }
}

// ------------------------------------------------------------------ power, reset, run

void Lisa::powerOn() {
    std::fill(ram.begin(), ram.end(), 0);
    memset(sor, 0, sizeof sor); memset(slr, 0, sizeof slr);
    for (int i = 0; i < 512; i++) setupEntry(i);
    seg = 0; setup = true;
    hardError = false; hardErrorMask = true; hardForce = false; hardAddr = 0xFFFFFFFF;
    videoBase = 0x3F;
    vintRaw = vintMasked = vtmsk = false;
    copsVia.reset(); parVia.reset();
    scc.link = &serial; scc.linkCh = 0; scc.cpuHz = CLOCK;
    scc.reset();
    copsQueue.clear(); copsPresenting = false; copsDelay = 0; copsArmed = false; crdyEdge = 0;
    copsMouseOn = false; mouseDx = mouseDy = 0; mouseButton = false;
    lastCopsPB = 0xFF;
    pro.state = 0; pro.bsy = true; pro.bsyDelay = 0; pro.cmdLow = false; pro.idx = 0;
    fdcInit();
    // Real-time clock: today's date and time, in a year 1987-1995 with the same
    // calendar (the COPS keeps 1980-1995, and the Office System wants a date after
    // its disks were last used).
    time_t now = time(nullptr);
    struct tm t;
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    int hy = t.tm_year + 1900;
    auto leap = [](int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; };
    auto jan1 = [](int y) { int a = y - 1; return (1 + 5 * (a % 4) + 4 * (a % 100) + 6 * (a % 400)) % 7; };
    clockYear = 10;
    for (int y = 1987; y <= 1995; y++) if (leap(y) == leap(hy) && jan1(y) == jan1(hy)) { clockYear = y - 1980; break; }
    clockSecs = uint32_t(t.tm_yday) * 86400 + uint32_t(t.tm_hour) * 3600 + uint32_t(t.tm_min) * 60 + uint32_t(t.tm_sec);
    clockTenths = 0; clockCycles = 0;
    clock = 0; viaFrac = 0; lastStateIdx = 0;
    poweredOff = false; clockSetIdx = 0;
    cpu.reset();
    updateIrq();
}

void Lisa::reset() { powerOn(); }

void Lisa::resetDevices() {
    // The RESET instruction resets the I/O board.
    copsVia.reset(); parVia.reset();
    updateIrq();
}

void Lisa::updateIrq() {
    int lvl = 0;
    if (hardError) lvl = 7;
    else if (scc.irq()) lvl = 6;
    else if (copsVia.irq()) lvl = 2;
    else if (fdir || vintMasked || parVia.irq()) lvl = 1;
    cpu.setIpl(lvl);
}

void Lisa::step(int c) {
    clock += uint64_t(c);
    viaFrac += c;
    int vc = viaFrac / VIA_DIV;
    viaFrac -= vc * VIA_DIV;
    if (vc) {
        copsVia.tick(vc);
        parVia.tick(vc);
        soundTick(vc);
    }
    videoTick();
    copsPoll(c);
    proPoll(c);
    scc.tick(c);
    if (fdcPending) {
        fdcDelay -= c;
        if (fdcDelay <= 0) fdcFinish();
    }
    // the COPS clock
    clockCycles += c;
    while (clockCycles >= CLOCK / 10) {
        clockCycles -= CLOCK / 10;
        if (++clockTenths == 10) { clockTenths = 0; clockSecs++; }
    }
    updateIrq();
}

void Lisa::runCycles(int n) {
    uint64_t end = clock + uint64_t(n);
    while (clock < end) step(cpu.step());
}

bool Lisa::turbo() const {
    if (!fastBoot || poweredOff || mouseButton) return false;
    if ((copsVia.acr & 0x1C) == 0x10) return false;     // the speaker is sounding
    uint32_t pc = cpu.pc & 0xFFFFFF;
    // the boot ROM, but not when it's waiting for a key at its menus
    if (pc >= 0xFE0000 && !(pc >= 0xFE2DC6 && pc < 0xFE2DD0)) return true;
    return clock - lastDiskAccess < uint64_t(frameCycles) * 3;
}

void Lisa::runOneFrame() {
    uint64_t end = (clock / uint64_t(frameCycles) + 1) * uint64_t(frameCycles);
    while (clock < end && !poweredOff) step(cpu.step());
}

int Lisa::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    if (turbo()) {
        // up to ~10 ms of extra frames, silently
        audioOut = nullptr;
        auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 30 && turbo(); k++) {
            runOneFrame();
            if (std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(10)) break;
        }
    }
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    if (poweredOff) {                                   // off: a dark screen until a key or click
        for (auto& p : fb) p = 0xFF000000u;
        memcpy(pixels, fb, sizeof fb);
        audioOut = nullptr;
        return 0;
    }
    runOneFrame();
    renderFrame();
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ MMU

void Lisa::setupEntry(int slot) {
    static const uint8_t modes[16] = {M_INVALID, M_INVALID, M_INVALID, M_INVALID, M_RO_STACK, M_RO, M_RW_STACK, M_RW,
                                      M_INVALID, M_IO, M_INVALID, M_INVALID, M_INVALID, M_INVALID, M_INVALID, M_SPECIAL};
    segBase[slot] = uint32_t(sor[slot] & 0xFFF) << 9;
    segMode[slot] = modes[(slr[slot] >> 8) & 15];
    // The limit is checked against the offset in the segment; the physical address
    // wraps around the 2 MB space (loaders rely on that).
    if (segMode[slot] == M_RO_STACK || segMode[slot] == M_RW_STACK)
        segLimit[slot] = uint32_t(0xFF - (slr[slot] & 0xFF)) << 9;
    else
        segLimit[slot] = uint32_t(0x100 - (slr[slot] & 0xFF)) << 9;
}

int Lisa::translate(uint32_t a, bool write, uint32_t& phys) {
    a &= 0xFFFFFF;
    int slot;
    if (setup) {
        if (!(a & 0x4000)) { phys = a; return M_SPECIAL; }
        slot = int(a >> 17);                    // context 0
    } else {
        slot = (fc & 4) ? int(a >> 17) : (seg << 7) | int(a >> 17);
    }
    uint32_t off = a & 0x1FFFF;
    phys = (segBase[slot] + off) & 0x1FFFFF;
    switch (segMode[slot]) {
        case M_RO: if (write) return -1; /* fall through */
        case M_RW: case M_IO: case M_SPECIAL:
            if (off >= segLimit[slot]) return -1;
            if (segMode[slot] != M_RW && segMode[slot] != M_RO) phys = segBase[slot] + off;
            return segMode[slot];
        case M_RO_STACK: if (write) return -1; /* fall through */
        case M_RW_STACK:
            if (off < segLimit[slot]) return -1;
            return segMode[slot];
        default: return -1;
    }
}

uint16_t Lisa::specialRead(uint32_t la, bool word) {
    (void)word;
    if ((la & 0xC000) == 0) {
        uint32_t o = la & 0x3FFE;
        return uint16_t(rom[o] << 8 | rom[o + 1]);
    }
    if ((la & 0xC000) == 0x8000) {
        int slot = (seg << 7) | int((la >> 17) & 0x7F);
        uint16_t v = (la & 8) ? sor[slot] : slr[slot];
        return uint16_t((v & 0xFFF) | (serialBit() ? 0x8000 : 0));
    }
    return 0;
}

void Lisa::specialWrite(uint32_t la, uint16_t v, bool word) {
    if ((la & 0xC000) != 0x8000) return;
    int slot = (seg << 7) | int((la >> 17) & 0x7F);
    uint16_t& r = (la & 8) ? sor[slot] : slr[slot];
    if (word) r = v;
    else if (la & 1) r = uint16_t((r & 0xFF00) | (v & 0xFF));
    else r = uint16_t((r & 0x00FF) | (v << 8));
    setupEntry(slot);
}

void Lisa::latch(int n) {
    switch (n) {
        case 0: case 1: break;                            // force soft errors
        case 2: hardForce = false; break;                 // DIAG2 off
        case 3: hardForce = true; hardAddr = 0xFFFFFFFF; break;   // DIAG2 on: write bad parity
        case 4: seg &= ~1; break;
        case 5: seg |= 1; break;
        case 6: seg &= ~2; break;
        case 7: seg |= 2; break;
        case 8: setup = true; break;
        case 9: setup = false; break;
        case 10: case 11: break;                          // soft error detect
        case 12:                                          // VTMSK on: clear and hold off VINT
            vtmsk = true;
            vintMasked = false;
            break;
        case 13: vtmsk = false; break;
        case 14: hardError = false; hardErrorMask = true; break;   // HERR on: clears, masks
        case 15: hardError = false; hardErrorMask = false; break;
    }
}

// One byte of I/O space (physical addresses through an I/O segment).
uint16_t Lisa::ioRead(uint32_t pa, bool word) {
    pa &= 0x1FFFF;
    if (word) return uint16_t(ioRead(pa, false) << 8 | ioRead(pa + 1, false));
    if (pa >= 0x10000) return 0xFF;
    if (pa < 0xC000) return 0xFF;                         // expansion slots: no cards
    if (pa < 0xD000) return (pa & 1) ? fdcRam[(pa >> 1) & 0x3FF] : 0;
    if ((pa & 0xFC00) == 0xD000) return (pa & 1) ? sccRead(pa) : 0;
    if ((pa & 0xFC00) == 0xD800) return (pa & 1) ? parRead(int((pa >> 3) & 15)) : 0;
    if ((pa & 0xFC00) == 0xDC00) return (pa & 1) ? copsRead(int((pa >> 1) & 15)) : 0;
    if ((pa & 0xF800) == 0xE000) { latch(int((pa >> 1) & 15)); return 0; }
    if ((pa & 0xF800) == 0xE800) return (pa & 1) ? 0 : videoBase;
    if ((pa & 0xF800) == 0xF000) { uint16_t e = hardAddr == 0xFFFFFFFF ? 0 : uint16_t(hardAddr >> 5); return (pa & 1) ? (e & 0xFF) : (e >> 8); }
    // $F800 status
    if (!(pa & 1)) return 0;
    const VState& s = vstates[size_t(stateIndex())];
    uint32_t a = ((uint32_t(videoBase & 0x3F) << 15) + uint32_t(s.addr) * 2) & (RAM_SIZE - 1);
    uint8_t pixHi = ram[a];
    return uint16_t(0x80 | (s.bits & 0x10 ? 0x20 : 0) | (pixHi & 0x01 ? 0x10 : 0) | (vintMasked ? 0 : 0x04) |
                    (hardError ? 0 : 0x02) | 0x01);
}

void Lisa::ioWrite(uint32_t pa, uint16_t v, bool word) {
    pa &= 0x1FFFF;
    if (word) { ioWrite(pa, uint16_t(v >> 8), false); ioWrite(pa + 1, uint16_t(v & 0xFF), false); return; }
    uint8_t b = uint8_t(v);
    if (pa >= 0x10000 || pa < 0xC000) return;
    if (pa < 0xD000) { if (pa & 1) fdcWrite(int((pa >> 1) & 0x3FF), b); return; }
    if ((pa & 0xFC00) == 0xD000) { if (pa & 1) sccWrite(pa, b); return; }
    if ((pa & 0xFC00) == 0xD800) { if (pa & 1) parWrite(int((pa >> 3) & 15), b); return; }
    if ((pa & 0xFC00) == 0xDC00) { if (pa & 1) copsWrite(int((pa >> 1) & 15), b); return; }
    if ((pa & 0xF800) == 0xE000) { latch(int((pa >> 1) & 15)); return; }
    if ((pa & 0xF800) == 0xE800) { if (!(pa & 1)) videoBase = b; return; }
}

uint8_t Lisa::read8(uint32_t a) {
    uint32_t p;
    int m = translate(a, false, p);
    switch (m) {
        case M_RW: case M_RO: case M_RW_STACK: case M_RO_STACK:
            if (hardAddr != 0xFFFFFFFF) parityRead(p);
            return p < uint32_t(RAM_SIZE) ? ram[p] : 0;
        case M_IO: return uint8_t(ioRead(p, false));
        case M_SPECIAL: { uint16_t w = specialRead(p & ~1u, false); return (p & 1) ? uint8_t(w) : uint8_t(w >> 8); }
        default: busError = true; return 0xFF;
    }
}

uint16_t Lisa::read16(uint32_t a) {
    uint32_t p;
    int m = translate(a, false, p);
    switch (m) {
        case M_RW: case M_RO: case M_RW_STACK: case M_RO_STACK:
            if (hardAddr != 0xFFFFFFFF) parityRead(p);
            return p < uint32_t(RAM_SIZE) ? uint16_t(ram[p] << 8 | ram[p + 1]) : 0;
        case M_IO: return ioRead(p, true);
        case M_SPECIAL: return specialRead(p, true);
        default: busError = true; return 0xFFFF;
    }
}

void Lisa::write8(uint32_t a, uint8_t v) {
    uint32_t p;
    int m = translate(a, true, p);
    switch (m) {
        case M_RW: case M_RW_STACK:
            if (hardForce || hardAddr != 0xFFFFFFFF) parityWrite(p);
            if (p < uint32_t(RAM_SIZE)) ram[p] = v;
            return;
        case M_IO: ioWrite(p, v, false); return;
        case M_SPECIAL: specialWrite(p, v, false); return;
        default: busError = true; return;
    }
}

void Lisa::write16(uint32_t a, uint16_t v) {
    uint32_t p;
    int m = translate(a, true, p);
    switch (m) {
        case M_RW: case M_RW_STACK:
            if (hardForce || hardAddr != 0xFFFFFFFF) parityWrite(p);
            if (p < uint32_t(RAM_SIZE)) { ram[p] = uint8_t(v >> 8); ram[p + 1] = uint8_t(v); }
            return;
        case M_IO: ioWrite(p, v, true); return;
        case M_SPECIAL: specialWrite(p, v, true); return;
        default: busError = true; return;
    }
}

uint8_t Lisa::logPeek(uint32_t a) {
    uint8_t oldFc = fc;
    fc = 5;
    uint32_t p;
    int m = translate(a, false, p);
    fc = oldFc;
    if (m == M_RW || m == M_RO || m == M_RW_STACK || m == M_RO_STACK) return p < uint32_t(RAM_SIZE) ? ram[p] : 0;
    if (m == M_SPECIAL && (p & 0xC000) == 0) return rom[p & 0x3FFF];
    return 0xFF;
}

// ------------------------------------------------------------------ SCC

// $D241 B control, $D243 A control, $D245 B data, $D247 A data
uint8_t Lisa::sccRead(uint32_t pa) {
    uint8_t v = scc.read((pa & 2) ? 0 : 1, (pa & 4) != 0);
    updateIrq();
    return v;
}

void Lisa::sccWrite(uint32_t pa, uint8_t v) {
    scc.write((pa & 2) ? 0 : 1, (pa & 4) != 0, v);
    updateIrq();
}

// ------------------------------------------------------------------ COPS

uint8_t Lisa::copsRead(int reg) {
    if (reg == 0) {
        uint8_t in = 0xFF;
        if (!fdir) in &= ~0x10;
        if (clock % CRDY_PERIOD >= uint64_t(CRDY_HIGH)) in &= ~0x40;   // CRDY low between pulses
        copsVia.inB = in;
    }
    uint8_t v = copsVia.read(reg);
    if (reg == 1 && copsPresenting) {                   // byte taken
        copsPresenting = false;
        copsDelay = 400;
    }
    updateIrq();
    return v;
}

void Lisa::copsWrite(int reg, uint8_t v) {
    if (reg == 8) t2lo = v;
    copsVia.write(reg, v);
    if (reg == 1 || reg == 15 || (reg == 3 && v == 0xFF)) copsArmed = true;
    if (reg == 0 || reg == 2) {
        uint8_t pb = uint8_t((copsVia.orb & copsVia.ddrb) | (~copsVia.ddrb & 0xFF));
        if ((pb & 1) && !(lastCopsPB & 1)) copsDoReset();            // keyboard reset released
        if (!(pb & 0x80) && (lastCopsPB & 0x80)) {                    // ProFile reset
            pro.state = 0; pro.idx = 0; pro.bsyDelay = 0; pro.bsy = true;
            parVia.setCA1(true);
        }
        lastCopsPB = pb;
    }
    updateIrq();
}

void Lisa::copsDoReset() {
    copsQueue.clear();
    copsPresenting = false;
    copsDelay = 2000;
    copsSend(0x80);
    copsSend(0x2F);                                     // US keyboard
}

void Lisa::copsCommand(uint8_t c) {
    if (c & 0x80) return;                               // NOP
    if (c == 0x02) {                                    // read the clock
        uint32_t s = clockSecs;
        int day = int(s / 86400) + 1, hr = int(s / 3600 % 24), mn = int(s / 60 % 60), sc = int(s % 60);
        if (day > 366) day = 366;
        auto bcd = [](int n) { return uint8_t((n / 10) << 4 | n % 10); };
        copsSend(0x80);
        copsSend(uint8_t(0xE0 | (clockYear & 15)));
        copsSend(uint8_t((day / 100) << 4 | (day / 10 % 10)));
        copsSend(uint8_t((day % 10) << 4 | (hr / 10)));
        copsSend(uint8_t((hr % 10) << 4 | (mn / 10)));
        copsSend(uint8_t((mn % 10) << 4 | (sc / 10)));
        copsSend(uint8_t((sc % 10) << 4 | clockTenths));
        (void)bcd;
        return;
    }
    if ((c & 0xF0) == 0x70) {                           // mouse off / on (interval n x 4 ms)
        copsMouseOn = (c & 7) != 0;
        copsMouseInterval = (c & 7) * CLOCK / 250;
        copsMouseTimer = copsMouseInterval;
        return;
    }
    if ((c & 0xF0) == 0x10) { if (clockSetIdx < 16) clockSet[clockSetIdx++] = c & 15; return; }
    if ((c & 0xF0) == 0x20) {
        // 0010 spmm: s = set mode, p/mm = power and timer modes
        clockMode = c & 0xF;
        if (c & 8) { clockSetIdx = 0; return; }
        if (clockSetIdx > 5) {                          // leaving set mode: new date and time
            auto n = [&](int i, int def) { return i < clockSetIdx ? clockSet[i] : def; };
            int day = int(clockSecs / 86400) + 1, hr = int(clockSecs / 3600 % 24), mn = int(clockSecs / 60 % 60), sc = int(clockSecs % 60);
            clockYear = n(5, clockYear);
            day = n(6, day / 100) * 100 + n(7, day / 10 % 10) * 10 + n(8, day % 10);
            hr = n(9, hr / 10) * 10 + n(10, hr % 10);
            mn = n(11, mn / 10) * 10 + n(12, mn % 10);
            sc = n(13, sc / 10) * 10 + n(14, sc % 10);
            clockTenths = std::min(9, n(15, 0));
            day = std::max(1, std::min(day, 366)) - 1; hr = std::min(hr, 23); mn = std::min(mn, 59); sc = std::min(sc, 59);
            clockSecs = uint32_t(day) * 86400 + uint32_t(hr) * 3600 + uint32_t(mn) * 60 + uint32_t(sc);
        }
        clockSetIdx = 0;
        if ((c & 3) == 1 || (c & 3) == 3) poweredOff = true;      // the Office System's "Turn off"
        return;
    }
    // 0x00/0x01 port on/off, 0x1n clock nibbles, 0x3n/0x4n LEDs, 0x5n/0x6n NMI key: accepted, nothing to do
}

void Lisa::copsPoll(int cycles) {
    uint64_t period = clock / CRDY_PERIOD;
    if (period != crdyEdge) {                           // CRDY rising: the COPS reads the port
        crdyEdge = period;
        if (copsArmed && copsVia.ddra == 0xFF) { copsArmed = false; copsCommand(copsVia.ora); }
    }
    if (copsDelay > 0) copsDelay -= cycles;
    if (copsMouseOn) {
        copsMouseTimer -= cycles;
        if (copsMouseTimer <= 0) {
            copsMouseTimer += copsMouseInterval;
            if ((mouseDx || mouseDy) && copsQueue.empty()) {
                int dx = std::max(-127, std::min(127, mouseDx)), dy = std::max(-127, std::min(127, mouseDy));
                mouseDx -= dx; mouseDy -= dy;
                copsSend(0x00); copsSend(uint8_t(int8_t(dx))); copsSend(uint8_t(int8_t(dy)));
            }
        }
    }
    if (!copsPresenting && copsDelay <= 0 && !copsQueue.empty()) {
        copsVia.inA = copsQueue.front();
        copsQueue.erase(copsQueue.begin());
        copsPresenting = true;
        copsVia.flagCA1();
    }
}

void Lisa::setKey(int key, bool down) {
    if (poweredOff) { if (down) powerOn(); return; }
    if (key < 0 || key > 0x7F) return;
    copsSend(uint8_t(key | (down ? 0x80 : 0)));
}

void Lisa::setMouse(int dx, int dy, int buttons) {
    if (poweredOff) { if (buttons & 1) powerOn(); return; }
    mouseDx += dx; mouseDy += dy;
    bool b = buttons & 1;
    if (b != mouseButton) {
        mouseButton = b;
        // flush pending movement first so the click lands where the pointer is
        if (mouseDx || mouseDy) {
            int ddx = std::max(-127, std::min(127, mouseDx)), ddy = std::max(-127, std::min(127, mouseDy));
            mouseDx -= ddx; mouseDy -= ddy;
            copsSend(0x00); copsSend(uint8_t(int8_t(ddx))); copsSend(uint8_t(int8_t(ddy)));
        }
        copsSend(b ? 0x86 : 0x06);
    }
}

// ------------------------------------------------------------------ sound

void Lisa::soundTick(int viaCycles) {
    // The speaker is fed by the COPS VIA's shift register, shifting out freely under T2;
    // the volume is PB1-3.
    bool on = (copsVia.acr & 0x1C) == 0x10;
    int period = t2lo + 2;
    for (int i = 0; i < viaCycles; i++) {
        if (on) {
            if (++spkPhase >= period) {
                spkPhase = 0;
                spkShift = uint8_t((spkShift << 1) | (spkShift >> 7));
                if (spkShift == 0 && copsVia.sr) spkShift = copsVia.sr;
            }
        }
    }
    if (on && spkShift == 0) spkShift = copsVia.sr;
    int vol = (copsVia.orb >> 1) & 7;
    int level = on ? ((spkShift & 0x80) ? 1 : -1) * vol * 1200 : 0;
    if (!audioOut) return;
    audioAcc += level * viaCycles; audioAccN += viaCycles;
    audioFrac += viaCycles * Machine::SAMPLE_RATE;
    const int viaHz = CLOCK / VIA_DIV;
    while (audioFrac >= viaHz) {
        audioFrac -= viaHz;
        if (audioN < audioMax) audioOut[audioN++] = int16_t(audioAccN ? audioAcc / audioAccN : 0);
        audioAcc = 0; audioAccN = 0;
    }
}

// ------------------------------------------------------------------ ProFile (parallel port)

uint8_t Lisa::parRead(int reg) {
    if (reg == 0) {
        uint8_t in = 0xFF;
        if (pro.present()) in &= ~0x01;                 // OCD: cable and drive present
        if (!pro.bsy) in &= ~0x02;
        parVia.inB = in;
    }
    if (reg == 1 || reg == 15) parVia.inA = pro.out;
    uint8_t v = parVia.read(reg);
    if (reg == 1 && pro.state == 4) {                   // reading the block, a byte at a time
        if (pro.idx < pro.len - 1) pro.idx++;
        pro.out = pro.buf[pro.idx];
    }
    updateIrq();
    return v;
}

void Lisa::parWrite(int reg, uint8_t v) {
    parVia.write(reg, v);
    if (reg == 1) {
        if (pro.state == 2 && pro.idx < 6) pro.cmd[pro.idx++] = v;
        else if (pro.state == 5 && pro.idx < 532) pro.buf[pro.idx++] = v;
    }
    if (reg == 0 || reg == 2) {
        uint8_t pb = uint8_t((parVia.orb & parVia.ddrb) | (~parVia.ddrb & 0xFF));
        bool low = !(pb & 0x10);
        if (low != pro.cmdLow) { pro.cmdLow = low; proCmdChanged(low); }
    }
    updateIrq();
}

void Lisa::proBusy(int delay) {
    // BSY low now; high again after `delay` cycles (0 = stays low until told)
    pro.bsy = false;
    parVia.setCA1(false);
    pro.bsyDelay = delay;
}

void Lisa::proPoll(int cycles) {
    if (pro.bsyDelay > 0) {
        pro.bsyDelay -= cycles;
        if (pro.bsyDelay <= 0) {
            pro.bsyDelay = 0;
            pro.bsy = true;
            parVia.setCA1(true);
        }
    }
}

// States: 0 idle, 1 sent $01 (waiting for $55), 2 taking the command,
// 3 sent the command reply (waiting for $55), 4 data/status out,
// 5 taking write data, 6 sent $06 (waiting for $55).
void Lisa::proCmdChanged(bool low) {
    if (!pro.present()) return;
    lastDiskAccess = clock;
    uint8_t answer = parVia.ora;
    if (low) {
        switch (pro.state) {
            case 2: {
                uint8_t c = pro.cmd[0];
                pro.out = c == 0 ? 0x02 : c == 1 ? 0x03 : c == 2 ? 0x04 : uint8_t(c + 2);
                pro.state = 3;
                proBusy(0);
                break;
            }
            case 5:
                pro.out = 0x06;
                pro.state = 6;
                proBusy(0);
                break;
            default:                                    // start of a command
                pro.out = 0x01;
                pro.state = 1;
                proBusy(0);
                break;
        }
        return;
    }
    // CMD released: the host has answered on the bus
    switch (pro.state) {
        case 1:
            if (answer == 0x55) { pro.state = 2; pro.idx = 0; memset(pro.cmd, 0, sizeof pro.cmd); proBusy(40); }
            else { pro.state = 0; pro.bsy = true; parVia.setCA1(true); }
            break;
        case 3:
            if (answer != 0x55) { pro.state = 0; pro.bsy = true; parVia.setCA1(true); break; }
            if (pro.cmd[0] == 0) {
                proExecute();
                pro.state = 4;
                proBusy(fastBoot ? 600 : 20000);
            } else if (pro.cmd[0] == 1 || pro.cmd[0] == 2) {
                pro.state = 5; pro.idx = 0;
                proBusy(40);
            } else {
                pro.state = 0; pro.bsy = true; parVia.setCA1(true);
            }
            break;
        case 6:
            if (answer != 0x55) { pro.state = 0; pro.bsy = true; parVia.setCA1(true); break; }
            {
                uint32_t blk = uint32_t(pro.cmd[1]) << 16 | uint32_t(pro.cmd[2]) << 8 | pro.cmd[3];
                uint8_t st[4] = {0, 0, 0, 0};
                if (!proWriteBlock(blk, pro.buf, pro.buf + 20)) st[3] |= 0x40;
                memset(pro.buf, 0, sizeof pro.buf);
                memcpy(pro.buf, st, 4);
                pro.len = 4; pro.idx = 0; pro.out = pro.buf[0];
                pro.state = 4;
                proBusy(fastBoot ? 600 : 20000);
            }
            break;
        default:
            break;
    }
}

void Lisa::proExecute() {
    uint32_t blk = uint32_t(pro.cmd[1]) << 16 | uint32_t(pro.cmd[2]) << 8 | pro.cmd[3];
    memset(pro.buf, 0, sizeof pro.buf);
    if (blk == 0xFFFFFF) spareTable(pro.buf + 4, pro.blocks);
    else if (!proReadBlock(blk, pro.buf + 4, pro.buf + 24)) pro.buf[3] |= 0x40;   // invalid block
    pro.len = 536; pro.idx = 0; pro.out = pro.buf[0];
}

bool Lisa::proReadBlock(uint32_t blk, uint8_t* tags20, uint8_t* data512) {
    if (blk >= pro.blocks) return false;
    long p = deinterleave5(long(blk));
    if (pro.dc42) {
        memcpy(data512, &pro.file[pro.dataOff + size_t(p) * 512], 512);
        memcpy(tags20, &pro.file[pro.tagOff + size_t(p) * 20], 20);
    } else {
        memcpy(tags20, &pro.file[size_t(p) * 532], 20);
        memcpy(data512, &pro.file[size_t(p) * 532 + 20], 512);
    }
    return true;
}

bool Lisa::proWriteBlock(uint32_t blk, const uint8_t* tags20, const uint8_t* data512) {
    if (blk == 0xFFFFFF || blk == 0xFFFFFE) return true;
    if (blk >= pro.blocks) return false;
    long p = deinterleave5(long(blk));
    auto mark = [&](size_t off, size_t n) {
        for (size_t c = off >> 16; c <= (off + n - 1) >> 16; c++) if (c < pro.chunkDirty.size()) pro.chunkDirty[c] = 1;
    };
    if (pro.dc42) {
        size_t d = pro.dataOff + size_t(p) * 512, t = pro.tagOff + size_t(p) * 20;
        memcpy(&pro.file[d], data512, 512); mark(d, 512);
        memcpy(&pro.file[t], tags20, 20); mark(t, 20);
    } else {
        size_t o = size_t(p) * 532;
        memcpy(&pro.file[o], tags20, 20);
        memcpy(&pro.file[o + 20], data512, 512);
        mark(o, 532);
    }
    pro.dirty = true;
    return true;
}

bool Lisa::setHardDisk(const uint8_t* data, size_t len, std::string& err) {
    ProFile np;
    if (len >= 0x54 && data[0x52] == 1 && data[0x53] == 0) {
        uint32_t ds = be32(data + 0x40), ts = be32(data + 0x44);
        if (ds % 512 || ds == 0 || 0x54 + size_t(ds) + ts > len) { err = "Bad DiskCopy image"; return false; }
        np.blocks = ds / 512;
        if (ts != np.blocks * 20) { err = "This DiskCopy image has no ProFile tags"; return false; }
        np.dc42 = true;
        np.dataOff = 0x54;
        np.tagOff = 0x54 + ds;
    } else if (len % 532 == 0 && len >= 532 * 1000) {
        np.blocks = uint32_t(len / 532);
    } else {
        err = "Not a ProFile image (DiskCopy 4.2 with tags, or 532-byte blocks)";
        return false;
    }
    np.file.assign(data, data + len);
    np.chunkDirty.assign((len + 0xFFFF) >> 16, 0);
    pro = std::move(np);
    pro.bsy = true;
    return true;
}

int Lisa::attachHardDiskFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> d;
    if (n > 0) { d.resize(size_t(n)); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
    fclose(f);
    std::string err;
    if (d.empty() || !setHardDisk(d.data(), d.size(), err)) return 1;
    powerOn();
    return 0;
}

int Lisa::flushHardDiskFile(const std::string& path) {
    if (!pro.dirty || pro.file.empty()) return 0;
    if (pro.dc42) {
        // keep the DiskCopy checksums true
        put32(&pro.file[0x48], dcSum(&pro.file[pro.dataOff], pro.blocks * 512));
        put32(&pro.file[0x4C], pro.blocks > 1 ? dcSum(&pro.file[pro.tagOff + 12], pro.blocks * 20 - 12) : 0);
        pro.chunkDirty[0] = 1;
    }
    FILE* f = fopen(path.c_str(), "r+b");
    bool whole = false;
    if (f) { fseek(f, 0, SEEK_END); whole = size_t(ftell(f)) != pro.file.size(); }
    else { f = fopen(path.c_str(), "wb"); whole = true; if (!f) return 1; }
    bool ok = true;
    for (size_t c = 0; c < pro.chunkDirty.size(); c++) {
        if (!whole && !pro.chunkDirty[c]) continue;
        size_t at = c << 16;
        size_t n = std::min<size_t>(0x10000, pro.file.size() - at);
        if (fseek(f, long(at), SEEK_SET) != 0 || fwrite(&pro.file[at], 1, n, f) != n) { ok = false; break; }
        pro.chunkDirty[c] = 0;
    }
    if (fclose(f) != 0) ok = false;
    if (ok) pro.dirty = false;
    return ok ? 0 : 1;
}

std::vector<uint8_t> Lisa::takeHardDisk() {
    if (pro.dc42 && pro.dirty) {
        put32(&pro.file[0x48], dcSum(&pro.file[pro.dataOff], pro.blocks * 512));
        put32(&pro.file[0x4C], pro.blocks > 1 ? dcSum(&pro.file[pro.tagOff + 12], pro.blocks * 20 - 12) : 0);
    }
    pro.dirty = false;
    std::fill(pro.chunkDirty.begin(), pro.chunkDirty.end(), 0);
    return pro.file;
}

void Lisa::removeHardDisk() { pro = ProFile(); }

std::vector<uint8_t> Lisa::makeHardDisk(int blocks) {
    if (blocks <= 0) blocks = 19456;
    size_t ds = size_t(blocks) * 512, ts = size_t(blocks) * 20;
    std::vector<uint8_t> f(0x54 + ds + ts, 0);
    const char* name = blocks > 9728 ? "ProFile 10M" : "ProFile";
    f[0] = uint8_t(strlen(name));
    memcpy(&f[1], name, strlen(name));
    put32(&f[0x40], uint32_t(ds));
    put32(&f[0x44], uint32_t(ts));
    f[0x50] = 0x03; f[0x51] = 0x02;            // "other" format
    f[0x52] = 1; f[0x53] = 0;
    return f;
}

// ------------------------------------------------------------------ floppy controller (6504, high level)

void Lisa::fdcInit() {
    memset(fdcRam, 0, sizeof fdcRam);
    static const uint8_t init[][2] = {
        {0x09, 0x01}, {0x0A, 0x01}, {0x10, 0xD5}, {0x11, 0xC0}, {0x12, 0xA7}, {0x13, 0x89}, {0x14, 0x64}, {0x15, 0x1E},
        {0x16, 0x04}, {0x17, 0x09}, {0x19, 0x64}, {0x1A, 0x02}, {0x1B, 0x82}, {0x1C, 0x4F}, {0x1D, 0x0C}, {0x21, 0xFF},
        {0x24, 0xFF}, {0x25, 0x02}, {0x38, 0xD5}, {0x39, 0xAA}, {0x3A, 0x96}, {0x3B, 0xDE}, {0x3C, 0xAA}, {0x46, 0xFF},
        {0x70, 0xD5}, {0x71, 0xAA}, {0x72, 0xAD}, {0x73, 0xDE}, {0x74, 0xAA},
    };
    for (auto& p : init) fdcRam[p[0]] = p[1];
    fdcRam[F_ROMVER] = 0xA8;                   // Lisa 2/5 I/O board, Sony drive
    fdcRam[F_TYPE] = 1;                        // single-sided Sony
    fdcRam[F_FUNC] = 0x88; fdcRam[F_DRIVE] = 0x80; fdcRam[F_TRACK] = 1;
    fdcRam[0x23] = 0xFF;                       // drive exists
    fdcRam[F_DISKIN] = floppy.inserted ? 0xFF : 0;
    fdcPending = 0; fdcDelay = 0; fdir = false;
    // Parameter memory ($C0-$FF, battery-backed on a real Lisa). With a bootable
    // floppy in, it says start from the floppy; otherwise it's left invalid, so the
    // boot ROM starts from the ProFile if there is one, else the floppy.
    bool bootable = floppy.inserted && floppy.tags.size() >= 12 && floppy.tags[4] == 0xAA && floppy.tags[5] == 0xAA;
    if (bootable) {
        fdcRam[0xC4] = 0x10;                   // boot device 1: the floppy drive
        fdcRam[0xC6] = 0x40;
        uint16_t sum = 0;
        for (int i = 0; i < 31; i++) {
            sum = uint16_t(sum + (fdcRam[0xC0 + 2 * i] << 8 | fdcRam[0xC1 + 2 * i]));
            sum = uint16_t(sum << 1 | sum >> 15);
        }
        uint16_t fix = uint16_t(-sum);
        fdcRam[0xFE] = uint8_t(fix >> 8); fdcRam[0xFF] = uint8_t(fix);
    } else {
        fdcRam[0xFF] = 0x5A;                   // bad checksum
    }
}

void Lisa::fdcWrite(int i, uint8_t v) {
    fdcRam[i] = v;
    if (i == F_GO && v == 0x81) lastDiskAccess = clock;
    if (i == F_GO && v) fdcCommand();
}

long Lisa::floppySector(int side, int track, int sector) const {
    // Sony 400K/800K: 80 tracks, 12..8 sectors per track by speed zone
    if (track < 0 || track >= 80) return -1;
    int spt = 12 - track / 16;
    if (sector < 0 || sector >= spt) return -1;
    int sides = floppy.data.size() > 409600 ? 2 : 1;
    if (side >= sides) return -1;
    long n = 0;
    for (int t = 0; t < track; t++) n += (12 - t / 16) * sides;
    n += side * spt + sector;
    return n;
}

void Lisa::fdcIntStat(uint8_t bits, uint8_t status) {
    uint8_t s = uint8_t(fdcRam[F_INTSTAT] | bits);
    s &= 0x77;
    if (s & 0x70) s |= 0x80;
    if (s & 0x07) s |= 0x08;
    fdcRam[F_INTSTAT] = s;
    fdcRam[F_INTRES] = uint8_t(fdcRam[F_MASK] & s);
    fdcRam[F_STATUS] = status;
    fdir = (fdcRam[F_INTRES] & 0x88) != 0;
}

void Lisa::fdcCommand() {
    uint8_t go = fdcRam[F_GO], fn = fdcRam[F_FUNC];
    switch (go) {
        case 0x81: {                                       // RWTS
            if (fdcRam[F_DRIVE] != 0x80) { fdcRam[F_GO] = 0; fdcIntStat(0x40, 0x02); return; }
            if ((fn == 3 || fn == 5) && fdcRam[F_CONFIRM] != 0xFF) return;   // format needs confirmation
            fdcRam[F_GO] = 0;
            fdcRam[F_STATUS] = 0;
            fdcPending = uint8_t(fn + 1);
            fdcDelay = fastBoot ? 2000 : 20000;
            if (fn == 2) fdcDelay = CLOCK / 4;             // eject takes a moment
            return;
        }
        case 0x83:                                         // seek
            fdcRam[F_GO] = 0; fdcRam[F_STATUS] = 0;
            return;
        case 0x84:                                         // run 6504 code: pretend it ran
            fdcRam[F_GO] = 0; fdcRam[F_STATUS] = 0;
            return;
        case 0x85:                                         // clear interrupt status
            fdcRam[F_INTSTAT] &= uint8_t(~fn);
            if ((fdcRam[F_INTSTAT] & 0x0F) == 0x08) fdcRam[F_INTSTAT] &= 0xF0;
            if ((fdcRam[F_INTSTAT] & 0xF0) == 0x80) fdcRam[F_INTSTAT] &= 0x0F;
            fdcRam[F_INTRES] = uint8_t(fdcRam[F_MASK] & fdcRam[F_INTSTAT]);
            fdir = (fdcRam[F_INTRES] & 0x88) != 0;
            fdcRam[F_GO] = 0; fdcRam[F_STATUS] = 0;
            return;
        case 0x86:                                         // set interrupt mask
            fdcRam[F_MASK] |= fn;
            fdcRam[F_INTRES] = uint8_t(fdcRam[F_MASK] & fdcRam[F_INTSTAT]);
            fdir = (fdcRam[F_INTRES] & 0x88) != 0;
            fdcRam[F_GO] = 0; fdcRam[F_STATUS] = 0;
            return;
        case 0x87:                                         // clear interrupt mask
            fdcRam[F_MASK] &= uint8_t(~fn);
            fdcRam[F_INTSTAT] &= uint8_t(~fn);
            fdcRam[F_INTRES] = uint8_t(fdcRam[F_MASK] & fdcRam[F_INTSTAT]);
            fdir = (fdcRam[F_INTRES] & 0x88) != 0;
            fdcRam[F_GO] = 0; fdcRam[F_STATUS] = 0;
            return;
        case 0x88: case 0x89: case 0x80:                   // wait / loop / handshake
            fdcRam[F_GO] = 0; fdcRam[F_STATUS] = 0;
            return;
        default:
            fdcRam[F_GO] = 0;
            return;
    }
}

void Lisa::fdcFinish() {
    int fn = fdcPending - 1;
    fdcPending = 0;
    uint8_t status = 0;
    switch (fn) {
        case 0: case 7: {                                  // read
            if (!floppy.inserted) { status = 0x07; break; }
            long s = floppySector(fdcRam[F_SIDE], fdcRam[F_TRACK], fdcRam[F_SECTOR]);
            if (s < 0 || size_t(s + 1) * 512 > floppy.data.size()) { status = 0x17; break; }
            memset(&fdcRam[0x1F4], 0, 12);
            memcpy(&fdcRam[0x1F4], &floppy.tags[size_t(s) * 12], 12);
            memcpy(&fdcRam[0x200], &floppy.data[size_t(s) * 512], 512);
            break;
        }
        case 1: case 8: {                                  // write
            if (!floppy.inserted) { status = 0x07; break; }
            long s = floppySector(fdcRam[F_SIDE], fdcRam[F_TRACK], fdcRam[F_SECTOR]);
            if (s < 0 || size_t(s + 1) * 512 > floppy.data.size()) { status = 0x18; break; }
            memcpy(&floppy.tags[size_t(s) * 12], &fdcRam[0x1F4], 12);
            memcpy(&floppy.data[size_t(s) * 512], &fdcRam[0x200], 512);
            floppy.dirty = true;
            break;
        }
        case 2:                                            // eject
            floppy.inserted = false;
            fdcRam[F_DISKIN] = 0;
            fdcIntStat(0x40 | 0x20, 0);
            return;
        case 3: case 5:                                    // format (disk or track): clear sectors
            if (!floppy.inserted) { status = 0x07; break; }
            if (fn == 3) {
                std::fill(floppy.data.begin(), floppy.data.end(), 0);
                std::fill(floppy.tags.begin(), floppy.tags.end(), 0);
                floppy.dirty = true;
            }
            fdcRam[F_CONFIRM] = 0;
            break;
        case 4: case 6: case 9:                            // verify, clamp
            if (!floppy.inserted) status = 0x07;
            break;
        default:
            status = 0x01;
            break;
    }
    fdcIntStat(0x40, status);
}

bool Lisa::insertDisk(const uint8_t* data, size_t len, std::string& err) {
    Floppy f;
    if (len == 409600 || len == 819200) {
        f.data.assign(data, data + len);
    } else if (len >= 0x54 && data[0x52] == 1 && data[0x53] == 0) {
        uint32_t ds = be32(data + 0x40), ts = be32(data + 0x44);
        if ((ds != 409600 && ds != 819200) || 0x54 + size_t(ds) + ts > len) { err = "This DiskCopy image isn't a 400K or 800K disk"; return false; }
        f.data.assign(data + 0x54, data + 0x54 + ds);
        if (ts == ds / 512 * 12) f.tags.assign(data + 0x54 + ds, data + 0x54 + ds + ts);
        f.dc42 = true;
        f.name.assign(reinterpret_cast<const char*>(data + 1), std::min<size_t>(data[0], 63));
    } else {
        err = "Not a Lisa 400K or 800K disk image";
        return false;
    }
    if (f.tags.size() != f.data.size() / 512 * 12) f.tags.assign(f.data.size() / 512 * 12, 0);
    f.inserted = true;
    floppy = std::move(f);
    fdcRam[F_DISKIN] = 0xFF;
    fdcRam[F_TYPE] = floppy.data.size() > 409600 ? 2 : 1;
    fdcIntStat(0x10, fdcRam[F_STATUS]);                    // disk in place, drive 2
    return true;
}

bool Lisa::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (len > 1000000) {                                   // a ProFile
        if (!setHardDisk(data, len, err)) return false;
        powerOn();
        return true;
    }
    (void)ext;
    if (!insertDisk(data, len, err)) return false;
    if (autoStart) powerOn();
    return true;
}

std::vector<uint8_t> Lisa::diskImage() {
    if (floppy.data.empty()) return {};
    if (!floppy.dc42) return floppy.data;
    std::vector<uint8_t> out(0x54, 0);
    size_t nl = std::min<size_t>(floppy.name.size(), 63);
    out[0] = uint8_t(nl);
    memcpy(&out[1], floppy.name.data(), nl);
    put32(&out[0x40], uint32_t(floppy.data.size()));
    put32(&out[0x44], uint32_t(floppy.tags.size()));
    put32(&out[0x48], dcSum(floppy.data.data(), floppy.data.size()));
    put32(&out[0x4C], floppy.tags.size() > 12 ? dcSum(floppy.tags.data() + 12, floppy.tags.size() - 12) : 0);
    out[0x50] = floppy.data.size() > 409600 ? 1 : 0;
    out[0x51] = floppy.data.size() > 409600 ? 0x22 : 0x02;
    out[0x52] = 1; out[0x53] = 0;
    out.insert(out.end(), floppy.data.begin(), floppy.data.end());
    out.insert(out.end(), floppy.tags.begin(), floppy.tags.end());
    return out;
}

void Lisa::diskEject() {
    if (!floppy.inserted) return;
    floppy.inserted = false;
    fdcRam[F_DISKIN] = 0;
    fdcIntStat(0x20, fdcRam[F_STATUS]);                    // button pressed: let the OS eject
}

// ------------------------------------------------------------------ options, state, debug

void Lisa::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) fastBoot = value != 0;
}

int Lisa::getOption(int id) const {
    switch (id) {
        case OPT_FAST_LOAD: return fastBoot;
        case OPT_DISK_LOADED: return floppy.inserted;
        case OPT_DISK_MODIFIED: return floppy.dirty;
        case OPT_HD_MODIFIED: return pro.dirty;
        case OPT_DRIVE_BUSY: return fdcPending != 0 || pro.state != 0;
        default: return 0;
    }
}

std::vector<uint8_t> Lisa::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_LISA);
    for (auto x : cpu.d) w.u32(x);
    for (auto x : cpu.a) w.u32(x);
    w.u32(cpu.usp); w.u32(cpu.ssp); w.u32(cpu.pc); w.u16(cpu.sr);
    w.u8(cpu.stopped);
    w.bytes(ram.data(), ram.size());
    for (int i = 0; i < 512; i++) { w.u16(sor[i]); w.u16(slr[i]); }
    w.u8(uint8_t(seg)); w.u8(setup); w.u8(videoBase); w.u8(vintRaw); w.u8(vintMasked); w.u8(vtmsk);
    w.u32(uint32_t(clock)); w.u32(uint32_t(clock >> 32));
    copsVia.save(w); parVia.save(w);
    w.u8(t2lo); w.u8(lastCopsPB);
    w.u8(copsMouseOn); w.u32(uint32_t(copsMouseInterval));
    w.u8(uint8_t(clockYear)); w.u32(clockSecs);
    w.u8(copsPresenting);
    w.u16(uint16_t(copsQueue.size())); for (auto b : copsQueue) w.u8(b);
    w.bytes(fdcRam, sizeof fdcRam);
    w.u8(fdir); w.u8(fdcPending); w.u32(uint32_t(fdcDelay));
    w.u8(uint8_t(pro.state)); w.u8(pro.out); w.u8(pro.bsy); w.u32(uint32_t(pro.bsyDelay));
    w.bytes(pro.buf, sizeof pro.buf); w.u16(uint16_t(pro.idx)); w.u16(uint16_t(pro.len));
    w.bytes(pro.cmd, 6); w.u8(pro.cmdLow);
    return w.v;
}

bool Lisa::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_LISA) return false;
    for (auto& x : cpu.d) x = r.u32();
    for (auto& x : cpu.a) x = r.u32();
    cpu.usp = r.u32(); cpu.ssp = r.u32(); cpu.pc = r.u32(); cpu.sr = r.u16();
    cpu.stopped = r.u8();
    r.bytes(ram.data(), ram.size());
    for (int i = 0; i < 512; i++) { sor[i] = r.u16(); slr[i] = r.u16(); setupEntry(i); }
    seg = r.u8(); setup = r.u8(); videoBase = r.u8(); vintRaw = r.u8(); vintMasked = r.u8(); vtmsk = r.u8();
    clock = r.u32(); clock |= uint64_t(r.u32()) << 32;
    copsVia.load(r); parVia.load(r);
    t2lo = r.u8(); lastCopsPB = r.u8();
    copsMouseOn = r.u8(); copsMouseInterval = int(r.u32());
    clockYear = r.u8(); clockSecs = r.u32();
    copsPresenting = r.u8();
    copsQueue.resize(r.u16()); for (auto& b : copsQueue) b = r.u8();
    r.bytes(fdcRam, sizeof fdcRam);
    fdir = r.u8(); fdcPending = r.u8(); fdcDelay = int(r.u32());
    pro.state = r.u8(); pro.out = r.u8(); pro.bsy = r.u8(); pro.bsyDelay = int(r.u32());
    r.bytes(pro.buf, sizeof pro.buf); pro.idx = r.u16(); pro.len = r.u16();
    r.bytes(pro.cmd, 6); pro.cmdLow = r.u8();
    lastStateIdx = stateIndex();
    mouseDx = mouseDy = 0;
    updateIrq();
    return r.ok;
}

std::string Lisa::debugInfo() {
    char b[400];
    snprintf(b, sizeof b, "pc=%06X sr=%04X setup=%d seg=%d vbase=%02X cops:ifr=%02X ier=%02X q=%d pro:st=%d bsy=%d fdc:go=%02X is=%02X fdir=%d",
             cpu.pc, cpu.sr, setup, seg, videoBase, copsVia.ifr, copsVia.ier, int(copsQueue.size()), pro.state, pro.bsy,
             fdcRam[0], fdcRam[F_INTSTAT], fdir);
    return b;
}

std::string Lisa::mmuInfo(int ctx) {
    std::string out;
    char b[64];
    for (int i = 0; i < 128; i++) {
        int sl = ctx * 128 + i;
        if (segMode[sl] == M_INVALID) continue;
        snprintf(b, sizeof b, "%02X:%03X/%03X ", i, sor[sl] & 0xFFF, slr[sl] & 0xFFF);
        out += b;
    }
    return out;
}
