// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "apple2gs.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cstdlib>
#include <zlib.h>

// ------------------------------------------------------------------ 5.25-inch disk encoding

namespace {

const uint8_t DOS_ORDER[16] = {0, 7, 14, 6, 13, 5, 12, 4, 11, 3, 10, 2, 9, 1, 8, 15};
const uint8_t PRODOS_ORDER[16] = {0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15};
const uint8_t GCR62[64] = {
    0x96, 0x97, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F, 0xA6, 0xA7, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
    0xB4, 0xB5, 0xB6, 0xB7, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xCB, 0xCD, 0xCE, 0xCF, 0xD3,
    0xD6, 0xD7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC,
    0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
};
enum { FMT_DOS, FMT_PRODOS, FMT_NIB, FMT_WOZ1, FMT_WOZ2 };

void putByte(std::vector<uint8_t>& bits, uint8_t b, int n = 8) {
    for (int i = 7; i >= 0; i--) bits.push_back((b >> i) & 1);
    for (int i = 8; i < n; i++) bits.push_back(0);
}

void put44(std::vector<uint8_t>& bits, uint8_t v) {
    putByte(bits, (v >> 1) | 0xAA);
    putByte(bits, v | 0xAA);
}

void nibblizeTrack(const uint8_t* data, int track, const uint8_t* order, std::vector<uint8_t>& bits) {
    bits.clear();
    for (int i = 0; i < 48; i++) putByte(bits, 0xFF, 10);
    for (int s = 0; s < 16; s++) {
        const uint8_t* sec = data + order[s] * 256;
        putByte(bits, 0xD5); putByte(bits, 0xAA); putByte(bits, 0x96);
        put44(bits, 254); put44(bits, track); put44(bits, s); put44(bits, 254 ^ track ^ s);
        putByte(bits, 0xDE); putByte(bits, 0xAA); putByte(bits, 0xEB);
        for (int i = 0; i < 6; i++) putByte(bits, 0xFF, 10);
        putByte(bits, 0xD5); putByte(bits, 0xAA); putByte(bits, 0xAD);
        uint8_t aux[86];
        auto swap2 = [](uint8_t x) { return uint8_t(((x & 1) << 1) | ((x & 2) >> 1)); };
        for (int i = 0; i < 86; i++) {
            uint8_t v = swap2(sec[i] & 3) | (swap2(sec[i + 86] & 3) << 2);
            if (i + 172 < 256) v |= swap2(sec[i + 172] & 3) << 4;
            aux[i] = v;
        }
        uint8_t prev = 0;
        for (int i = 0; i < 86; i++) { putByte(bits, GCR62[aux[i] ^ prev]); prev = aux[i]; }
        for (int i = 0; i < 256; i++) { uint8_t v = sec[i] >> 2; putByte(bits, GCR62[v ^ prev]); prev = v; }
        putByte(bits, GCR62[prev]);
        putByte(bits, 0xDE); putByte(bits, 0xAA); putByte(bits, 0xEB);
        for (int i = 0; i < 20; i++) putByte(bits, 0xFF, 10);
    }
}

std::vector<uint8_t> trackNibbles(const std::vector<uint8_t>& bits, int turns = 2) {
    std::vector<uint8_t> out;
    uint8_t reg = 0;
    size_t n = bits.size();
    for (size_t i = 0; i < n * turns; i++) {
        reg = (reg << 1) | bits[i % n];
        if (reg & 0x80) { out.push_back(reg); reg = 0; }
    }
    return out;
}

int un44(uint8_t a, uint8_t b) { return ((a << 1) | 1) & b; }

void denibblizeTrack(const std::vector<uint8_t>& bits, const uint8_t* order, uint8_t* data) {
    static int8_t inv[256];
    static bool init = false;
    if (!init) { memset(inv, -1, sizeof inv); for (int i = 0; i < 64; i++) inv[GCR62[i]] = i; init = true; }
    std::vector<uint8_t> nib = trackNibbles(bits);
    bool done[16] = {false};
    for (size_t i = 0; i + 20 < nib.size(); i++) {
        if (nib[i] != 0xD5 || nib[i + 1] != 0xAA || nib[i + 2] != 0x96) continue;
        int sec = un44(nib[i + 7], nib[i + 8]);
        if (sec < 0 || sec > 15 || done[sec]) continue;
        size_t j = i + 11;
        size_t lim = std::min(nib.size(), j + 60);
        while (j + 3 < lim && !(nib[j] == 0xD5 && nib[j + 1] == 0xAA && nib[j + 2] == 0xAD)) j++;
        if (j + 3 + 343 > nib.size() || j + 3 >= lim) continue;
        j += 3;
        uint8_t buf[343];
        bool ok = true;
        uint8_t prev = 0;
        for (int k = 0; k < 343; k++) {
            int v = inv[nib[j + k]];
            if (v < 0) { ok = false; break; }
            buf[k] = v ^ prev;
            prev = buf[k];
        }
        if (!ok) continue;
        uint8_t* out = data + order[sec] * 256;
        for (int k = 0; k < 256; k++) {
            int a = k % 86;
            int shift = (k / 86) * 2;
            uint8_t lo = (buf[a] >> shift) & 3;
            lo = ((lo & 1) << 1) | ((lo & 2) >> 1);
            out[k] = (buf[86 + k] << 2) | lo;
        }
        done[sec] = true;
    }
}

// The IIGS's 16 colours (lo-res, double hi-res and the text colours), 4 bits per gun.
const uint16_t GS_COLOURS[16] = {
    0x000, 0xD03, 0x009, 0xD2D, 0x072, 0x555, 0x22F, 0x6AF,
    0x850, 0xF60, 0xAAA, 0xF98, 0x1D0, 0xFF0, 0x4F9, 0xFFF,
};

uint32_t rgb12(uint16_t c) {
    uint32_t r = (c >> 8) & 15, g = (c >> 4) & 15, b = c & 15;
    return 0xFF000000u | (r * 17) << 16 | (g * 17) << 8 | (b * 17);
}

const uint32_t WAVE_MASK[8] = {0x1FF00, 0x1FE00, 0x1FC00, 0x1F800, 0x1F000, 0x1E000, 0x1C000, 0x18000};
const uint32_t ACC_MASK[8] = {0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFF, 0x1FFF, 0x3FFF, 0x7FFF};

// ADB key code -> {unshifted, shifted, with control}; -1 none. Values >= 0x100 are modifiers
// (their $C025 bit << 8); 0x1000 marks a keypad key.
const int ADB_ASCII[128][3] = {
    {'a', 'A', 0x01}, {'s', 'S', 0x13}, {'d', 'D', 0x04}, {'f', 'F', 0x06}, {'h', 'H', 0x08}, {'g', 'G', 0x07}, {'z', 'Z', 0x1A}, {'x', 'X', 0x18},
    {'c', 'C', 0x03}, {'v', 'V', 0x16}, {-1, -1, -1}, {'b', 'B', 0x02}, {'q', 'Q', 0x11}, {'w', 'W', 0x17}, {'e', 'E', 0x05}, {'r', 'R', 0x12},
    {'y', 'Y', 0x19}, {'t', 'T', 0x14}, {'1', '!', -1}, {'2', '@', 0x00}, {'3', '#', -1}, {'4', '$', -1}, {'6', '^', 0x1E}, {'5', '%', -1},
    {'=', '+', -1}, {'9', '(', -1}, {'7', '&', -1}, {'-', '_', 0x1F}, {'8', '*', -1}, {'0', ')', -1}, {']', '}', 0x1D}, {'o', 'O', 0x0F},
    {'u', 'U', 0x15}, {'[', '{', 0x1B}, {'i', 'I', 0x09}, {'p', 'P', 0x10}, {0x0D, 0x0D, -1}, {'l', 'L', 0x0C}, {'j', 'J', 0x0A}, {'\'', '"', -1},
    {'k', 'K', 0x0B}, {';', ':', -1}, {'\\', '|', 0x1C}, {',', '<', -1}, {'/', '?', 0x7F}, {'n', 'N', 0x0E}, {'m', 'M', 0x0D}, {'.', '>', -1},
    {0x09, 0x09, -1}, {' ', ' ', -1}, {'`', '~', -1}, {0x7F, 0x7F, -1}, {-1, -1, -1}, {0x1B, 0x1B, -1}, {0x0200, 0x0200, -1}, {0x8000, 0x8000, -1},
    {0x0100, 0x0100, -1}, {0x0400, 0x0400, -1}, {0x4000, 0x4000, -1}, {0x08, 0x08, -1}, {0x15, 0x15, -1}, {0x0A, 0x0A, -1}, {0x0B, 0x0B, -1}, {-1, -1, -1},
    {-1, -1, -1}, {0x102E, 0x102E, -1}, {-1, -1, -1}, {0x102A, 0x102A, -1}, {-1, -1, -1}, {0x102B, 0x102B, -1}, {-1, -1, -1}, {0x1018, 0x1018, -1},
    {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {0x102F, 0x102F, -1}, {0x100D, 0x100D, -1}, {-1, -1, -1}, {0x102D, 0x102D, -1}, {-1, -1, -1},
    {-1, -1, -1}, {0x103D, 0x103D, -1}, {0x1030, 0x1030, -1}, {0x1031, 0x1031, -1}, {0x1032, 0x1032, -1}, {0x1033, 0x1033, -1}, {0x1034, 0x1034, -1}, {0x1035, 0x1035, -1},
    {0x1036, 0x1036, -1}, {0x1037, 0x1037, -1}, {-1, -1, -1}, {0x1038, 0x1038, -1}, {0x1039, 0x1039, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1},
    {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1},
    {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {0x4000, 0x4000, -1}, {-1, -1, -1},
    {-1, -1, -1}, {-1, -1, -1}, {0x1072, 0x1072, -1}, {0x1073, 0x1073, -1}, {0x1074, 0x1074, -1}, {0x1075, 0x1075, -1}, {-1, -1, -1}, {0x1077, 0x1077, -1},
    {-1, -1, -1}, {0x1079, 0x1079, -1}, {-1, -1, -1}, {0x08, 0x08, -1}, {0x15, 0x15, -1}, {0x0A, 0x0A, -1}, {0x0B, 0x0B, -1}, {-1, -1, -1},
};

// ASCII -> ADB key code and shift, for typing.
bool adbForAscii(char c, int& code, bool& shift) {
    if (c == '\n') c = '\r';
    for (int k = 0; k < 128; k++) {
        if (k == 0x5A) continue;
        for (int s = 0; s < 2; s++) {
            int v = ADB_ASCII[k][s];
            if (v == (uint8_t)c && v < 0x100) { code = k; shift = s == 1; return true; }
        }
    }
    return false;
}

}  // namespace

// ------------------------------------------------------------------ setup

AppleIIgs::AppleIIgs(const uint8_t* roms, size_t len) : cpu(this) {
    if (len >= 0x40000) memcpy(rom.data(), roms, 0x40000);
    if (len >= 0x41000) memcpy(chr, roms + 0x40000, 4096);
    for (int i = 0; i < 16; i++) palette16[i] = rgb12(GS_COLOURS[i]);
    // The emulator's SmartPort card: ProDOS and SmartPort entry points that trap
    // into the emulator with WDM, and a boot entry that loads block 0.
    static const uint8_t card[] = {
        0xA2, 0x20, 0xA0, 0x00, 0xA2, 0x03, 0xC9, 0x00,   // C700: the ID bytes 20 00 03 00
        0x80, 0x06,                                       // C708: BRA $C710
        0x42, 0x01, 0x60,                                 // C70A: ProDOS block driver
        0x42, 0x02, 0x60,                                 // C70D: SmartPort
        0x42, 0x00, 0x60,                                 // C710: boot
    };
    memcpy(slot7rom, card, sizeof card);
    slot7rom[0xFB] = 0x80;      // SmartPort ID: extended calls
    slot7rom[0xFE] = 0xBF;      // removable, 4 volumes, format/write/read/status
    slot7rom[0xFF] = 0x0A;      // ProDOS entry at $Cn0A
    for (auto& d : drv) memset(d.tmap, -1, sizeof d.tmap);
    memset(fb, 0, sizeof fb);
    powerOn();
}

void AppleIIgs::powerOn() {
    std::fill(fast.begin(), fast.end(), 0);
    std::fill(slow.begin(), slow.end(), 0);
    memset(docRam, 0, sizeof docRam);
    speed = 0x80;
    clkTime = nowSeconds();
    reset();
}

void AppleIIgs::reset() {
    statereg = ST_WRDEFRAM | ST_RDROM | ST_LCBANK2 | ST_INTCX;
    slotRom = 0;
    shadow = 0;
    newVideo = 0x01;
    c023 = c041 = 0;
    c046 = 0;
    store80 = col80 = altchar = mixed = hires = false;
    textMode = true;
    an3 = true;
    motorOn = false; motorOffAt = -1; q6 = q7 = false; phases = 0;
    c031 = 0;
    scc.link = &serial; scc.linkCh = 1; scc.cpuHz = MASTER; scc.dcdAlways = true;   // the modem port is channel B
    scc.reset();
    oscCount = 1;
    for (auto& o : osc) { o.ctl = 1; o.irqPend = false; }
    docIrq = false; docE0 = 0xFF;
    adbReset();
    typeState = 0;
    cpu.reset();
    updateIrq();
}

void AppleIIgs::adbReset() {
    c027 = 0;
    keyDown = false;
    kbdBuffered = 0;
    kbdDevAddr = kbdCtlAddr = 2;
    mouseDevAddr = mouseCtlAddr = 3;
    adbDataPending = 0;
    adbIntByte = 0;
    adbState = ADB_IDLE;
    mouseCoordY = false;
    kbdReg0Pos = 0;
    kbdReg3 = 0x602;
}

void AppleIIgs::setOption(int id, int value) {
    (void)id; (void)value;
}

int AppleIIgs::getOption(int id) const {
    switch (id) {
        case OPT_DISK_LOADED: return (vols[0].loaded || drv[0].loaded) ? 1 : 0;
        case OPT_DISK_MODIFIED: return (vols[0].dirty || drv[0].dirty) ? 1 : 0;
        case OPT_DRIVE_BUSY: return motorOn ? 1 : 0;
        case OPT_HD_MODIFIED: return vols[1].dirty ? 1 : 0;
        case OPT_LEDS: return (capsLock ? 2 : 0) | (motorOn ? 1 : 0);
        default: return 0;
    }
}

bool AppleIIgs::speedFast() const {
    if (!(speed & 0x80)) return false;
    if (motorOn && (speed & 0x04)) return false;      // slot 6 motor detect: 1 MHz while the drive runs
    return true;
}

// ------------------------------------------------------------------ memory

// Bank 0 below $C000 with the IIe's auxiliary memory switches: returns the physical bank (0 or 1).
uint32_t AppleIIgs::bank0(uint16_t off, bool write) const {
    if (off < 0x200) return st(ST_ALTZP) ? 1 : 0;
    if (store80) {
        if (off >= 0x400 && off < 0x800) return st(ST_PAGE2) ? 1 : 0;
        if (hires && off >= 0x2000 && off < 0x4000) return st(ST_PAGE2) ? 1 : 0;
    }
    return st(write ? ST_RAMWRT : ST_RAMRD) ? 1 : 0;
}

uint8_t AppleIIgs::lcRead(int bank, uint16_t off) {
    // Banks 0 and 1 (and their slow twins): ROM, or language card RAM with bank 1 of
    // $D000-$DFFF kept at $C000-$CFFF.
    bool slowBank = bank >= 0xE0;
    int b = bank & 1;
    if (b == 0 && st(ST_ALTZP)) b = 1;
    if (!slowBank && st(ST_RDROM)) return rom[0x30000 | off];
    uint16_t o = (off < 0xE000 && !st(ST_LCBANK2)) ? uint16_t(off - 0x1000) : off;
    return slowBank ? slow[(b << 16) | o] : fast[(b << 16) | o];
}

void AppleIIgs::lcWrite(int bank, uint16_t off, uint8_t v) {
    bool slowBank = bank >= 0xE0;
    if (!slowBank && !st(ST_WRDEFRAM)) return;
    int b = bank & 1;
    if (b == 0 && st(ST_ALTZP)) b = 1;
    uint16_t o = (off < 0xE000 && !st(ST_LCBANK2)) ? uint16_t(off - 0x1000) : off;
    if (slowBank) slow[(b << 16) | o] = v;
    else fast[(b << 16) | o] = v;
}

// A write to fast RAM that the FPI copies into $E0/$E1 for the video circuits.
void AppleIIgs::shadowWrite(uint32_t phys, uint8_t v) {
    uint32_t bank = phys >> 16;
    if (bank > 1 && !(speed & 0x10)) return;
    uint16_t off = phys & 0xFFFF;
    if (off < 0x400 || off >= 0xA000) return;
    bool b1 = bank & 1;
    bool sh = false;
    if (off < 0x800) sh = !(shadow & 0x01);
    else if (off < 0xC00) sh = !(shadow & 0x20);
    else if (off < 0x2000) sh = false;
    else if (off < 0x4000) sh = b1 ? ((!(shadow & 0x02) && !(shadow & 0x10)) || !(shadow & 0x08)) : !(shadow & 0x02);
    else if (off < 0x6000) sh = b1 ? ((!(shadow & 0x04) && !(shadow & 0x10)) || !(shadow & 0x08)) : !(shadow & 0x04);
    else sh = b1 && !(shadow & 0x08);
    if (!sh) return;
    slow[(uint32_t(b1) << 16) | off] = v;
    slowAccess = true;
}

uint8_t AppleIIgs::cxRead(int bank, uint16_t off) {
    (void)bank;
    int page = (off >> 8) & 0xF;
    uint8_t v;
    if (page < 8) {
        bool internal = st(ST_INTCX) || !(slotRom & (1 << page));
        if (page == 3) {
            internal = st(ST_INTCX) || !(slotRom & 0x08);
            if (internal) statereg |= ST_INTC8ROM;
        }
        if (internal) v = rom[0x30000 | off];
        else if (page == 7 && smartPortCard()) v = slot7rom[off & 0xFF];
        else { slowAccess = true; v = floatingBus(); }
    } else {
        if (st(ST_INTCX) || st(ST_INTC8ROM)) v = rom[0x30000 | off];
        else { slowAccess = true; v = floatingBus(); }
        if (off == 0xCFFF) statereg &= ~ST_INTC8ROM;
    }
    return v;
}

uint8_t AppleIIgs::memRead(uint32_t a) {
    uint32_t bank = a >> 16;
    uint16_t off = a & 0xFFFF;
    if (bank < 2) {
        if (off >= 0xC000 && ioLc()) {
            if (vectorPull && bank == 0 && off >= 0xFFE0) return rom[0x30000 | off];
            if (off < 0xC100) { slowAccess = true; return ioRead(off & 0xFF); }
            if (off < 0xD000) return cxRead(int(bank), off);
            return lcRead(int(bank), off);
        }
        uint32_t b = bank == 0 && off < 0xC000 ? bank0(off, false) : bank;
        if (bank == 0 && off >= 0xC000 && st(ST_ALTZP)) b = 1;
        return fast[(b << 16) | off];
    }
    if (bank < RAM_BANKS) return fast[a];
    if (bank == 0xE0 || bank == 0xE1) {
        slowAccess = true;
        if (off >= 0xC000) {
            if (off < 0xC100) return ioRead(off & 0xFF);
            if (off < 0xD000) return cxRead(int(bank), off);
            return lcRead(int(bank), off);
        }
        return slow[((bank & 1) << 16) | off];
    }
    if (bank >= 0xFC) return rom[a - 0xFC0000];
    return 0;
}

void AppleIIgs::memWrite(uint32_t a, uint8_t v) {
    uint32_t bank = a >> 16;
    uint16_t off = a & 0xFFFF;
    if (bank < 2) {
        if (off >= 0xC000 && ioLc()) {
            if (off < 0xC100) { slowAccess = true; ioWrite(off & 0xFF, v); return; }
            if (off < 0xD000) { if (off == 0xCFFF) statereg &= ~ST_INTC8ROM; return; }
            lcWrite(int(bank), off, v);
            return;
        }
        uint32_t b = bank == 0 && off < 0xC000 ? bank0(off, true) : bank;
        if (bank == 0 && off >= 0xC000 && st(ST_ALTZP)) b = 1;
        uint32_t phys = (b << 16) | off;
        fast[phys] = v;
        shadowWrite(phys, v);
        return;
    }
    if (bank < RAM_BANKS) {
        fast[a] = v;
        if (speed & 0x10) shadowWrite(a, v);
        return;
    }
    if (bank == 0xE0 || bank == 0xE1) {
        slowAccess = true;
        if (off >= 0xC000) {
            if (off < 0xC100) { ioWrite(off & 0xFF, v); return; }
            if (off < 0xD000) { if (off == 0xCFFF) statereg &= ~ST_INTC8ROM; return; }
            lcWrite(int(bank), off, v);
            return;
        }
        slow[((bank & 1) << 16) | off] = v;
    }
}

uint8_t AppleIIgs::read(uint32_t a) {
    slowAccess = false;
    uint8_t v = memRead(a);
    tick(slowAccess || !speedFast() ? SLOW : FAST);
    return v;
}

void AppleIIgs::write(uint32_t a, uint8_t v) {
    slowAccess = false;
    memWrite(a, v);
    tick(slowAccess || !speedFast() ? SLOW : FAST);
}

uint8_t AppleIIgs::floatingBus() {
    int h = (frameTick % LINE_TICKS) / SLOW;
    int col = std::min(39, std::max(0, h - 25));
    int line = std::min(vline, 191);
    if (!textMode && hires && !(mixed && line >= 160)) return slow[hiresAddr(line, col, st(ST_PAGE2) && !store80)];
    return slow[textAddr(line >> 3, col, st(ST_PAGE2) && !store80)];
}

// ------------------------------------------------------------------ I/O

void AppleIIgs::lcSwitch(uint8_t reg, bool isWrite) {
    uint16_t s = statereg & ~(ST_LCBANK2 | ST_RDROM | ST_PREWRITE | ST_WRDEFRAM);
    if (!(reg & 8)) s |= ST_LCBANK2;
    if (((reg >> 1) ^ reg) & 1) s |= ST_RDROM;             // reg bit 0 != bit 1: read ROM
    bool wr = st(ST_WRDEFRAM);
    if (!(reg & 1)) wr = false;
    else if (!isWrite) { if (st(ST_PREWRITE)) wr = true; s |= ST_PREWRITE; }
    if (wr) s |= ST_WRDEFRAM;
    statereg = s;
}

uint8_t AppleIIgs::ioRead(uint8_t reg) {
    auto ior = [](bool b) { return uint8_t(b ? 0x80 : 0); };
    if (reg < 0x10) return readC000();
    switch (reg) {
        case 0x10: return accessC010();
        case 0x11: return ior(st(ST_LCBANK2));
        case 0x12: return ior(!st(ST_RDROM));
        case 0x13: return ior(st(ST_RAMRD));
        case 0x14: return ior(st(ST_RAMWRT));
        case 0x15: return ior(st(ST_INTCX));
        case 0x16: return ior(st(ST_ALTZP));
        case 0x17: return ior(slotRom & 0x08);
        case 0x18: return ior(store80);
        case 0x19: return ior(vline >= 192);
        case 0x1A: return ior(textMode);
        case 0x1B: return ior(mixed);
        case 0x1C: return ior(st(ST_PAGE2));
        case 0x1D: return ior(hires);
        case 0x1E: return ior(altchar);
        case 0x1F: return ior(col80);
        case 0x20: return floatingBus();
        case 0x21: return ior(mono);
        case 0x22: return textColour;
        case 0x23: return c023;
        case 0x24: return readC024();
        case 0x25: return c025;
        case 0x26: return adbReadC026();
        case 0x27: {
            uint8_t r = c027 & 0x54;
            if (mouseValid()) r |= 0x80;
            if (adbIntByte || (adbDataPending > 0 && adbState != ADB_IN_CMD)) r |= 0x20;
            if (mouseCoordY) r |= 0x02;
            return r;
        }
        case 0x29: return newVideo;
        case 0x2B: return 0x08;
        case 0x2D: return slotRom;
        case 0x2E: case 0x2F: {
            int v = vline + 0x100;
            if (v >= 0x200) v = v - 0x200 + 0xFA;
            if (reg == 0x2E) return uint8_t(v >> 1);
            int h = (frameTick % LINE_TICKS) / SLOW;
            h = h ? ((h + 0x3F) & 0x7F) : 0;
            return uint8_t(((v & 1) << 7) | h);
        }
        case 0x30: speaker = !speaker; return floatingBus();
        case 0x31: return c031;
        case 0x32: return 0;
        case 0x33: return clockData;
        case 0x34: return clockCtl;
        case 0x35: return shadow;
        case 0x36: return speed;
        // SCC: $C038 B control, $C039 A control, $C03A B data, $C03B A data
        case 0x38: case 0x39: case 0x3A: case 0x3B: {
            uint8_t v = scc.read((reg & 1) ? 0 : 1, (reg & 2) != 0);
            updateIrq();
            return v;
        }
        case 0x3C: docRun(); return gluCtl;
        case 0x3D: {
            docRun();
            uint8_t ret = gluSaved;
            gluSaved = (gluCtl & 0x40) ? docRam[gluPtr] : docReadReg(uint8_t(gluPtr));
            if (gluCtl & 0x20) gluPtr++;
            return ret;
        }
        case 0x3E: return uint8_t(gluPtr);
        case 0x3F: return uint8_t(gluPtr >> 8);
        case 0x41: return c041;
        case 0x46: {
            uint8_t t = uint8_t(c046 | (mouseButton ? 0x80 : 0));
            return t;
        }
        case 0x47: c046 &= 0xE7; updateIrq(); return 0;
        case 0x50: textMode = false; return floatingBus();
        case 0x51: textMode = true; return floatingBus();
        case 0x52: mixed = false; return floatingBus();
        case 0x53: mixed = true; return floatingBus();
        case 0x54: statereg &= ~ST_PAGE2; return floatingBus();
        case 0x55: statereg |= ST_PAGE2; return floatingBus();
        case 0x56: hires = false; return floatingBus();
        case 0x57: hires = true; return floatingBus();
        case 0x5E: an3 = false; return 0;
        case 0x5F: an3 = true; return 0;
        case 0x60: return 0;
        case 0x61: return ior((c025 & 0x80) || (joy & JOY_FIRE));
        case 0x62: return ior(c025 & 0x40);
        case 0x63: return 0;
        case 0x64: case 0x65: case 0x66: case 0x67: {
            int p = reg & 3;
            int val = 127;
            if (p == 0) val = (joy & JOY_LEFT) ? 0 : (joy & JOY_RIGHT) ? 255 : 127;
            if (p == 1) val = (joy & JOY_UP) ? 0 : (joy & JOY_DOWN) ? 255 : 127;
            return ior(usecs() - paddleStart < uint64_t(val * 11));
        }
        case 0x68: return uint8_t(statereg);
        case 0x70: paddleStart = usecs(); return floatingBus();
        default: break;
    }
    if (reg >= 0x71 && reg < 0x80) return rom[0x3C000 | reg];
    if (reg >= 0x80 && reg < 0x90) { lcSwitch(reg, false); return floatingBus(); }
    if (reg >= 0xE0 && reg < 0xF0) return diskIo(reg & 15, false, 0);
    if (reg >= 0x90) return 0;
    return 0;
}

void AppleIIgs::ioWrite(uint8_t reg, uint8_t v) {
    switch (reg) {
        case 0x00: store80 = false; return;
        case 0x01: store80 = true; return;
        case 0x02: statereg &= ~ST_RAMRD; return;
        case 0x03: statereg |= ST_RAMRD; return;
        case 0x04: statereg &= ~ST_RAMWRT; return;
        case 0x05: statereg |= ST_RAMWRT; return;
        case 0x06: statereg &= ~ST_INTCX; return;
        case 0x07: statereg |= ST_INTCX; return;
        case 0x08: statereg &= ~ST_ALTZP; return;
        case 0x09: statereg |= ST_ALTZP; return;
        case 0x0A: slotRom &= ~0x08; return;
        case 0x0B: slotRom |= 0x08; return;
        case 0x0C: col80 = false; return;
        case 0x0D: col80 = true; return;
        case 0x0E: altchar = false; return;
        case 0x0F: altchar = true; return;
        case 0x21: mono = v & 0x80; return;
        case 0x22: textColour = v; return;
        case 0x23: {
            c023 = uint8_t((c023 & 0x70) | (v & 0x0F));
            updateIrq();
            return;
        }
        case 0x26: adbWriteC026(v); return;
        case 0x27: c027 = v & 0x54; updateIrq(); return;
        case 0x29: newVideo = v; return;
        case 0x2D: slotRom = v; return;
        case 0x30: speaker = !speaker; return;
        case 0x31: c031 = v & 0xC0; return;
        case 0x32:
            if (!(v & 0x40)) c023 &= ~0x40;
            if (!(v & 0x20)) c023 &= ~0x20;
            updateIrq();
            return;
        case 0x33: clockData = v; return;
        case 0x34:
            border = v & 0x0F;
            clockCtl = v & 0x7F;
            if (v & 0x80) clockCommand();
            return;
        case 0x35: shadow = v; return;
        case 0x38: case 0x39: case 0x3A: case 0x3B:
            scc.write((reg & 1) ? 0 : 1, (reg & 2) != 0, v);
            updateIrq();
            return;
        case 0x36: {
            uint8_t s = v & ~0x20;
            if ((s & 0x60) != 0x40) s &= ~0x60;
            speed = s;
            return;
        }
        case 0x3C: docRun(); gluCtl = v; return;
        case 0x3D:
            docRun();
            if (gluCtl & 0x40) docRam[gluPtr] = v; else docWriteReg(uint8_t(gluPtr), v);
            if (gluCtl & 0x20) gluPtr++;
            return;
        case 0x3E: gluPtr = uint16_t((gluPtr & 0xFF00) | v); return;
        case 0x3F: gluPtr = uint16_t((gluPtr & 0x00FF) | v << 8); return;
        case 0x41: c041 = v & 0x1F; if (!(c041 & 0x08)) c046 &= ~0x08; if (!(c041 & 0x10)) c046 &= ~0x10; updateIrq(); return;
        case 0x47: c046 &= 0xE7; updateIrq(); return;
        case 0x50: textMode = false; return;
        case 0x51: textMode = true; return;
        case 0x52: mixed = false; return;
        case 0x53: mixed = true; return;
        case 0x54: statereg &= ~ST_PAGE2; return;
        case 0x55: statereg |= ST_PAGE2; return;
        case 0x56: hires = false; return;
        case 0x57: hires = true; return;
        case 0x5E: an3 = false; return;
        case 0x5F: an3 = true; return;
        case 0x68: statereg = uint16_t((statereg & 0xFF00) | v); return;
        case 0x70: paddleStart = usecs(); return;
        default: break;
    }
    if (reg >= 0x10 && reg < 0x20) { accessC010(); return; }
    if (reg >= 0x80 && reg < 0x90) { lcSwitch(reg, true); return; }
    if (reg >= 0xE0 && reg < 0xF0) { diskIo(reg & 15, true, v); return; }
}

// ------------------------------------------------------------------ interrupts and timing

void AppleIIgs::updateIrq() {
    bool c023irq = ((c023 & 0x20) && (c023 & 0x02)) || ((c023 & 0x40) && (c023 & 0x04));
    c023 = uint8_t((c023 & 0x7F) | (c023irq ? 0x80 : 0));
    bool adbData = (c027 & 0x10) && (adbIntByte || (adbDataPending > 0 && adbState == ADB_SENDING));
    bool adbMouse = (c027 & 0x40) && mouseValid() && !(adbMode & 2);
    bool srq = kbdReg0Pos > 0 && (kbdReg3 & 0x200);
    cpu.irqLine = (c046 & 0x18) || c023irq || adbData || adbMouse || srq || docIrq || scc.irq();
}

void AppleIIgs::tick(int n) {
    ticks += n;
    audioTick(n);
    if (serial.enabled) {
        bool was = scc.irq();
        scc.tick(n);
        if (scc.irq() != was) updateIrq();
    }
    frameTick += n;
    while (frameTick >= (vline + 1) * LINE_TICKS) endOfLine();
}

void AppleIIgs::endOfLine() {
    int line = vline;
    if (line < 200) {
        renderLine(line);
        if ((newVideo & 0x80) && (slow[0x19D00 + line] & 0x40) && !(c023 & 0x20)) {
            c023 |= 0x20;
            updateIrq();
        }
    }
    if (line == 191) {
        // Start of vertical blanking.
        if (c041 & 0x08) c046 |= 0x08;
        if (++qsecCount >= 15) { qsecCount = 0; if (c041 & 0x10) c046 |= 0x10; }
        if (++secCount >= 60) { secCount = 0; c023 |= 0x40; clkTime++; }
        if (++flashCount >= 16) { flashCount = 0; flashOn = !flashOn; }
        frameDone = true;
        updateIrq();
    }
    vline++;
    if (vline >= LINES) {
        vline = 0;
        frameTick -= FRAME_TICKS;
        frames++;
    }
}

int AppleIIgs::stepForTest() {
    int c = cpu.step();
    if (cpu.waiting || cpu.stopped) tick(FAST);
    return c;
}

int AppleIIgs::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    audioOut = audio;
    audioMax = maxSamples;
    audioCount = 0;
    frameDone = false;
    uint64_t start = ticks;
    while (!frameDone && ticks - start < uint64_t(FRAME_TICKS) * 2) {
        cpu.step();
        if (cpu.waiting || cpu.stopped) tick(FAST);
    }
    if (pixels) memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioCount;
}

// ------------------------------------------------------------------ sound

void AppleIIgs::audioTick(int n) {
    spkAcc += speaker ? n : -n;
    spkN += n;
    samplePos += n;
    const double perSample = double(MASTER) / SAMPLE_RATE;
    if (samplePos < perSample) return;
    samplePos -= perSample;
    docRun();
    float x = spkN ? float(spkAcc) / spkN * 0.25f : 0.f;
    spkAcc = 0; spkN = 0;
    float y = x - dcIn + 0.995f * dcOut;           // the speaker's DC blocker
    dcIn = x; dcOut = y;
    int vol = gluCtl & 0x0F;
    int s = int(y * 32000.0f) + docOut * vol / (15 * 4);
    s = std::max(-32768, std::min(32767, s));
    if (audioOut && audioCount < audioMax) audioOut[audioCount++] = int16_t(s);
}

void AppleIIgs::docRun() {
    // One round visits each enabled oscillator once (8 clocks of 7.16 MHz each),
    // plus two refresh slots.
    uint64_t round = uint64_t(oscCount + 2) * 16;
    while (docTick + round <= ticks) {
        docTick += round;
        docRound();
    }
}

void AppleIIgs::docRound() {
    int32_t mix = 0;
    for (int o = 0; o < oscCount; o++) {
        Osc& s = osc[o];
        Osc& partner = osc[o ^ 1];
        bool even = !(o & 1);
        bool halted = s.ctl & 1;
        int mode = (s.ctl >> 1) & 3;
        int res = s.size & 7, tsz = (s.size >> 3) & 7;
        int resShift = 9 + res - tsz;
        uint32_t top = 1u << (17 + res);
        uint32_t base = (uint32_t(s.ptr) << 8) & WAVE_MASK[tsz];
        bool partnerSwapped = (partner.ctl & 1) && ((partner.ctl >> 1) & 3) == 3;
        if (s.prevHalt && (mode & 1)) s.acc = 0;     // one-shot and swap restart from the top
        s.prevHalt = halted;
        uint8_t bus = docRam[(base + ((s.acc >> resShift) & ACC_MASK[tsz])) & 0xFFFF];
        if (bus) s.data = bus;
        bool ended = false;
        if (!halted) {
            if (bus) {
                if (mode == 2 && !even) {
                    if (o < 31 && !(osc[o + 1].ctl & 1)) osc[o + 1].vol = bus;
                } else mix += (int(bus) - 128) * s.vol;
            }
            s.acc = (s.acc & (top - 1)) + s.freq;
            if (!bus) { s.ctl |= 1; ended = true; }
            else if (s.acc >= top) {
                s.acc &= top - 1;
                ended = true;
                if (mode == 1) { if (!even || !partnerSwapped) s.ctl |= 1; }
                else if (mode == 2) { if (even) { s.acc = 0; partner.acc = 0; } }
                else if (mode == 3) s.ctl |= 1;
            }
        } else if (even && partnerSwapped && bus) {
            s.ctl &= ~1;
        }
        if (ended) {
            if (s.ctl & 0x08) s.irqPend = true;
            if (even && mode == 3 && (s.ctl & 1)) partner.ctl &= ~1;
            if (!even && mode == 3 && (s.ctl & 1)) partner.ctl &= ~1;
        }
    }
    docOut = mix;
    if (!docIrq) {
        for (int o = 0; o < oscCount; o++) {
            if (osc[o].irqPend) {
                docE0 = uint8_t(0x41 | (o << 1));
                docIrq = true;
                updateIrq();
                break;
            }
        }
    }
}

uint8_t AppleIIgs::docReadReg(uint8_t r) {
    if (r < 0xE0) {
        Osc& s = osc[r & 0x1F];
        switch (r & 0xE0) {
            case 0x00: return uint8_t(s.freq);
            case 0x20: return uint8_t(s.freq >> 8);
            case 0x40: return s.vol;
            case 0x60: return s.data;
            case 0x80: return s.ptr;
            case 0xA0: return s.ctl;
            default: return s.size;
        }
    }
    if (r == 0xE0) {
        uint8_t v;
        if (docIrq) {
            v = docE0 & 0x7F;
            osc[(docE0 >> 1) & 0x1F].irqPend = false;
            docIrq = false;
            updateIrq();
        } else v = uint8_t(0x80 | 0x41 | (docE0 & 0x3E));
        return v;
    }
    if (r == 0xE1) return uint8_t(((oscCount - 1) << 1) | 0xC1);
    if (r == 0xE2) return 0x80;
    return 0xFF;
}

void AppleIIgs::docWriteReg(uint8_t r, uint8_t v) {
    if (r < 0xE0) {
        Osc& s = osc[r & 0x1F];
        switch (r & 0xE0) {
            case 0x00: s.freq = uint16_t((s.freq & 0xFF00) | v); break;
            case 0x20: s.freq = uint16_t((s.freq & 0x00FF) | v << 8); break;
            case 0x40: s.vol = v; break;
            case 0x60: break;
            case 0x80: s.ptr = v; break;
            case 0xA0: s.irqPend = false; s.ctl = v; break;
            default: s.size = v & 0x3F; break;
        }
        return;
    }
    if (r == 0xE1) oscCount = ((v >> 1) & 0x1F) + 1;
}

// ------------------------------------------------------------------ clock chip and battery RAM

uint32_t AppleIIgs::nowSeconds() const {
    time_t now = time(nullptr);
    struct tm lt;
    localtime_r(&now, &lt);
    // Seconds since 1 January 1904, local time.
    long days = 0;
    int y = lt.tm_year + 1900;
    for (int yy = 1904; yy < y; yy++) days += ((yy % 4 == 0 && yy % 100 != 0) || yy % 400 == 0) ? 366 : 365;
    days += lt.tm_yday;
    return uint32_t(days * 86400L + lt.tm_hour * 3600 + lt.tm_min * 60 + lt.tm_sec);
}

void AppleIIgs::clockCommand() {
    enum { CLK_IDLE, CLK_TIME, CLK_INTERNAL, CLK_BRAM1, CLK_BRAM2 };
    bool rd = clockCtl & 0x40;
    switch (clkMode) {
        case CLK_IDLE: {
            clkRead = (clockData >> 7) & 1;
            clkReg = (clockData >> 2) & 3;
            int op = (clockData >> 4) & 7;
            if (rd) break;
            switch (op) {
                case 0: clkMode = CLK_TIME; break;
                case 3:
                    clkMode = CLK_INTERNAL;
                    if (clkReg & 2) { clkMode = CLK_BRAM2; clkReg = (clockData & 7) << 5; }
                    break;
                case 2: clkMode = CLK_BRAM1; clkReg += 0x10; break;
                case 4: case 5: case 6: case 7: clkMode = CLK_BRAM1; clkReg = (clockData >> 2) & 0xF; break;
                default: break;
            }
            break;
        }
        case CLK_BRAM2:
            if (!rd && (clockData & 0x83) == 0) { clkReg |= (clockData >> 2) & 0x1F; clkMode = CLK_BRAM1; }
            else clkMode = CLK_IDLE;
            break;
        case CLK_BRAM1:
            if (rd) { if (clkRead) clockData = bram[clkReg & 0xFF]; }
            else if (!clkRead) bram[clkReg & 0xFF] = clockData;
            clkMode = CLK_IDLE;
            break;
        case CLK_TIME:
            if (rd) clockData = uint8_t(clkTime >> (clkReg * 8));
            else {
                uint32_t mask = 0xFFu << (8 * clkReg);
                clkTime = (clkTime & ~mask) | (uint32_t(clockData) << (8 * clkReg));
            }
            clkMode = CLK_IDLE;
            break;
        default:
            clkMode = CLK_IDLE;
            break;
    }
}

// ------------------------------------------------------------------ ADB

void AppleIIgs::adbSend(int n, const uint8_t* b) {
    adbState = ADB_SENDING;
    adbDataPending = n;
    for (int i = 0; i < n && i < 16; i++) adbData[i] = b[i];
    updateIrq();
}

void AppleIIgs::adbResponse(int n, uint32_t v) {
    adbState = ADB_IDLE;
    adbDataPending = n;
    for (int i = 0; i < 4; i++) adbData[i] = uint8_t(v >> (8 * i));
    adbIntByte |= n ? uint8_t(0x80 + n - 1) : 0x80;
    updateIrq();
}

void AppleIIgs::adbSetConfig(uint8_t a, uint8_t b, uint8_t c) {
    (void)b;
    mouseCtlAddr = a >> 4;
    kbdCtlAddr = a & 0xF;
    int d = c >> 4;
    repeatDelay = d == 4 ? 0 : d < 4 ? (d + 1) * 15 : 30;
    static const int RATES[10] = {1, 2, 3, 3, 4, 5, 7, 15, 30, 60};
    int r = 9 - (c & 0xF);
    repeatRate = (r >= 0 && r < 10) ? RATES[r] : 4;
}

uint8_t AppleIIgs::adbReadC026() {
    uint8_t ret = 0;
    switch (adbState) {
        case ADB_IDLE:
            ret = adbIntByte;
            adbIntByte = 0;
            if (kbdReg0Pos > 0 && (kbdReg3 & 0x200)) adbIntByte |= 0x08;
            if (adbDataPending) adbState = ADB_SENDING;
            break;
        case ADB_IN_CMD:
            ret = 0;
            break;
        case ADB_SENDING:
            ret = adbData[0];
            for (int i = 1; i < adbDataPending; i++) adbData[i - 1] = adbData[i];
            if (--adbDataPending <= 0) { adbDataPending = 0; adbState = ADB_IDLE; }
            break;
    }
    updateIrq();
    return ret;
}

void AppleIIgs::adbWriteC026(uint8_t v) {
    if (adbState == ADB_IN_CMD) {
        adbCmdData[adbCmdSoFar & 15] = v;
        if (++adbCmdSoFar >= adbCmdLen) adbDoCmd();
        return;
    }
    if (adbState == ADB_SENDING) { adbState = ADB_IDLE; adbDataPending = 0; }
    adbCmd = v;
    adbCmdSoFar = 0;
    adbCmdLen = 0;
    int dev = v & 0xF;
    auto needs = [&](int n) { adbState = ADB_IN_CMD; adbCmdLen = n; };
    switch (v) {
        case 0x01: case 0x03: break;
        case 0x04: case 0x05: needs(1); break;
        case 0x06: needs(3); break;
        case 0x07: needs(8); break;
        case 0x08: case 0x09: needs(2); break;
        case 0x0A: adbSend1(adbMode); break;
        case 0x0B: { uint8_t b[4] = {0x82, uint8_t(mouseCtlAddr << 4 | kbdCtlAddr), 0x00, 0x00}; adbSend(4, b); break; }
        case 0x0D: adbSend1(6); break;
        case 0x0E: { uint8_t b[2] = {0x08, 0}; adbSend(2, b); break; }
        case 0x0F: { uint8_t b[2] = {0x0A, 0}; adbSend(2, b); break; }
        case 0x10: reset(); break;
        case 0x11: needs(1); break;
        case 0x12: case 0x13: needs(2); break;
        default:
            if (v >= 0xB0 && v <= 0xBF) needs(2);
            else if (v >= 0xC0 && v <= 0xCF) {
                if (dev == kbdDevAddr) kbdTalkReg0();
            } else if (v >= 0xF0) {
                if (dev == kbdDevAddr) adbResponse(2, uint32_t(kbdReg3 >> 8) | uint32_t(kbdReg3 & 0xFF) << 8);
            }
            break;
    }
    updateIrq();
}

void AppleIIgs::adbDoCmd() {
    adbState = ADB_IDLE;
    int dev = adbCmd & 0xF;
    switch (adbCmd) {
        case 0x04: adbMode |= adbCmdData[0]; break;
        case 0x05: adbMode &= ~adbCmdData[0]; break;
        case 0x06: adbSetConfig(adbCmdData[0], adbCmdData[1], adbCmdData[2]); break;
        case 0x07: adbMode = adbCmdData[0]; adbSetConfig(adbCmdData[1], adbCmdData[2], adbCmdData[3]); break;
        case 0x08: adbRam[adbCmdData[0]] = adbCmdData[1]; break;
        case 0x09: {
            int addr = adbCmdData[1] << 8 | adbCmdData[0];
            uint8_t v = 0;
            if (addr < 0x100) v = (addr == 0x0C) ? uint8_t(c025 & 0xC7) : adbRam[addr];
            else if (addr == 0x1400) v = 0x72;
            else if (addr == 0x1401) v = 0xF7;
            adbSend1(v);
            break;
        }
        case 0x11: keyEvent(adbCmdData[0] & 0x7F, adbCmdData[0] >> 7); break;
        default:
            if (adbCmd >= 0xB0 && adbCmd <= 0xBF && dev == kbdDevAddr) {
                if (adbCmdData[1] == 0xFE) kbdDevAddr = adbCmdData[0] & 0xF;
                kbdReg3 = uint16_t(((adbCmdData[0] & 0xF) << 12) | (kbdReg3 & 0x0FFF));
            }
            break;
    }
}

void AppleIIgs::kbdTalkReg0() {
    int n = 0;
    uint32_t v0 = kbdReg0[0], v1 = 0xFF;
    if (kbdReg0Pos > 0) {
        n = 1;
        if (kbdReg0Pos > 1 && (kbdReg0[1] & 0x7F) != 0x7F) { v1 = kbdReg0[1]; n = 2; }
        for (int i = n; i < kbdReg0Pos; i++) kbdReg0[i - n] = kbdReg0[i];
        kbdReg0Pos -= n;
        adbResponse(2, v0 | v1 << 8);
    } else adbResponse(0, 0);
    if (kbdReg0Pos == 0) adbIntByte &= ~0x08;
    updateIrq();
}

bool AppleIIgs::mouseValid() const {
    return mouseDx || mouseDy || mouseButton != mouseSentButton || mouseCoordY;
}

uint8_t AppleIIgs::readC024() {
    if ((adbMode & 2) || mouseDevAddr != mouseCtlAddr) return 0;
    uint8_t ret;
    if (!mouseCoordY) {
        int d = std::max(-63, std::min(63, mouseDx));
        mouseDx -= d;
        ret = uint8_t(0x80 | (d & 0x7F));
    } else {
        int d = std::max(-63, std::min(63, mouseDy));
        mouseDy -= d;
        ret = uint8_t((mouseButton ? 0 : 0x80) | (d & 0x7F));
        mouseSentButton = mouseButton;
    }
    mouseCoordY = !mouseCoordY;
    updateIrq();
    return ret;
}

void AppleIIgs::setMouse(int dx, int dy, int buttons) {
    mouseDx = std::max(-2000, std::min(2000, mouseDx + dx));
    mouseDy = std::max(-2000, std::min(2000, mouseDy + dy));
    mouseButton = buttons & 1;
    updateIrq();
}

void AppleIIgs::keyEvent(int code, bool up) {
    if (code < 0 || code > 0x7F) return;
    if (!up && code == 0x35 && (c025 & 0x02) && (c025 & 0x80)) {
        adbIntByte |= 0x20;                       // Control-Command-Escape: the Desk Manager
        updateIrq();
    }
    int v = ADB_ASCII[code][0];
    bool hard = v >= 0 && !(v & 0xEF00);
    int pos = 0;
    int lower = ADB_ASCII[code][0];
    if ((c025 & 0x04) && lower >= 'a' && lower <= 'z') {
        pos = 1;
        if ((c025 & 0x01) && (adbMode & 0x40)) pos = 0;
    } else if (c025 & 0x01) pos = 1;
    int ascii = ADB_ASCII[code][pos];
    if ((c025 & 0x02) && ADB_ASCII[code][2] >= 0) ascii = ADB_ASCII[code][2];
    uint8_t key = uint8_t((ascii & 0x7F) | 0x80);
    uint8_t special = ascii < 0 ? 0 : uint8_t(ascii >> 8);
    if (!up) {
        if (hard) {
            kbdBuf[kbdBuffered] = key;
            if (++kbdBuffered >= 8) kbdBuffered = 7;
            keyDown = true;
            keyCodeDown = code;
            repeatAt = frames + repeatDelay;
            if (repeatDelay == 0) keyDown = false;
            hardKeyDown = true;
        }
        c025 |= special;
    } else {
        if (hard && code == keyCodeDown) { hardKeyDown = false; keyDown = false; }
        c025 &= ~special;
    }
    if (keyDown) c025 &= ~0x20; else c025 |= 0x20;
}

uint8_t AppleIIgs::readC000() {
    if (!(kbdBuf[0] & 0x80) && !keyDown) return kbdBuf[0];
    if (kbdBuf[0] & 0x80) {
        if (kbdReadNoUpdate++ > 5 && kbdBuffered > 1) accessC010();
    } else if (keyDown && frames >= repeatAt) {
        c025 |= 0x08;
        keyEvent(keyCodeDown, false);
        repeatAt = frames + repeatRate;
    }
    return kbdBuf[0];
}

uint8_t AppleIIgs::accessC010() {
    kbdReadNoUpdate = 0;
    uint8_t t = kbdBuf[0] & 0x7F;
    kbdBuf[0] = t;
    t |= hardKeyDown ? 0x80 : 0;
    if (kbdBuffered) {
        for (int i = 1; i < kbdBuffered; i++) kbdBuf[i - 1] = kbdBuf[i];
        kbdBuffered--;
    }
    c025 &= ~0x08;
    return t;
}

void AppleIIgs::setKey(int key, bool down) {
    if (key == 0x7F) {
        if (down) {
            // Control-Command-Reset restarts from cold; Control-Reset resets.
            if ((c025 & 0x02) && (c025 & 0x80)) powerOn();
            else if (c025 & 0x02) reset();
        }
        return;
    }
    if (key < 0 || key > 0x7E) return;
    if (key == 0x39) {                          // Caps Lock locks
        if (down) { capsLock = !capsLock; if (capsLock) c025 |= 0x04; else c025 &= ~0x04; }
        return;
    }
    if (keyIsDown[key] == down) return;
    keyIsDown[key] = down;
    bool autopoll = !(adbMode & 1) && kbdDevAddr == kbdCtlAddr;
    if (!autopoll) {
        // Autopoll is off: the key waits in register 0 and the keyboard asks for service (SRQ).
        if (kbdReg0Pos < 16) kbdReg0[kbdReg0Pos++] = uint8_t(key | (down ? 0 : 0x80));
        if (kbdReg3 & 0x200) adbIntByte |= 0x08;
        updateIrq();
        return;
    }
    keyEvent(key, !down);
}

void AppleIIgs::typeStep() {
    if (typeQueue.empty()) return;
    if (++typeTimer < 2) return;
    typeTimer = 0;
    if (typeState == 0) {
        if (kbdBuf[0] & 0x80) return;               // wait for the last key to be read
        int code; bool sh;
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        if (!adbForAscii(c, code, sh)) return;
        typeCode = code;
        typeShift = sh;
        if (sh) setKey(0x38, true);
        setKey(code, true);
        typeState = 1;
    } else {
        setKey(typeCode, false);
        if (typeShift) setKey(0x38, false);
        typeState = 0;
    }
}

// ------------------------------------------------------------------ video

uint16_t AppleIIgs::textAddr(int row, int col, bool page2) const {
    uint16_t base = page2 ? 0x800 : 0x400;
    return uint16_t(base + (row & 7) * 0x80 + (row >> 3) * 0x28 + col);
}

uint16_t AppleIIgs::hiresAddr(int line, int col, bool page2) const {
    uint16_t base = page2 ? 0x4000 : 0x2000;
    return uint16_t(base + (line & 7) * 0x400 + ((line >> 3) & 7) * 0x80 + (line >> 6) * 0x28 + col);
}

void AppleIIgs::renderLine(int line) {
    uint32_t* row = fb + (BY + line) * 2 * W;
    uint32_t bc = palette16[border];
    uint32_t tmp[640];
    if (newVideo & 0x80) renderShr(line, tmp);
    else {
        int l = line - 4;
        if (l >= 0 && l < 192) {
            for (int x = 0; x < 40; x++) tmp[x] = tmp[600 + x] = bc;
            renderClassic(l, tmp + 40);
        } else for (int x = 0; x < 640; x++) tmp[x] = bc;
    }
    for (int x = 0; x < BX; x++) row[x] = row[BX + 640 + x] = bc;
    memcpy(row + BX, tmp, sizeof tmp);
    memcpy(row + W, row, W * sizeof(uint32_t));
    if (line == 0) {
        for (int y = 0; y < BY * 2; y++) for (int x = 0; x < W; x++) fb[y * W + x] = bc;
    }
    if (line == 199) {
        for (int y = (BY + 200) * 2; y < H; y++) for (int x = 0; x < W; x++) fb[y * W + x] = bc;
    }
}

void AppleIIgs::renderShr(int line, uint32_t* out) {
    uint8_t scb = slow[0x19D00 + line];
    const uint8_t* pal = &slow[0x19E00 + (scb & 15) * 32];
    uint32_t cols[16];
    for (int i = 0; i < 16; i++) cols[i] = rgb12(uint16_t(pal[i * 2] | (pal[i * 2 + 1] & 15) << 8));
    const uint8_t* px = &slow[0x12000 + line * 160];
    if (scb & 0x80) {
        static const int OFF[4] = {8, 12, 0, 4};
        for (int i = 0; i < 160; i++) {
            uint8_t b = px[i];
            for (int k = 0; k < 4; k++) out[i * 4 + k] = cols[OFF[k] + ((b >> (6 - 2 * k)) & 3)];
        }
    } else {
        bool fill = scb & 0x20;
        uint32_t last = cols[0];
        for (int i = 0; i < 160; i++) {
            uint8_t b = px[i];
            for (int k = 0; k < 2; k++) {
                int c = k ? (b & 15) : (b >> 4);
                uint32_t v = (fill && c == 0) ? last : cols[c];
                last = v;
                out[i * 4 + k * 2] = out[i * 4 + k * 2 + 1] = v;
            }
        }
    }
}

void AppleIIgs::renderClassic(int v, uint32_t* out) {
    bool page2 = st(ST_PAGE2) && !store80;
    bool text = textMode || (mixed && v >= 160);
    bool dbl = col80 && !an3 && !textMode;
    uint32_t fg = palette16[textColour >> 4], bg = palette16[textColour & 15];
    uint8_t dots[560];
    if (text) {
        int row = v >> 3, r = v & 7;
        auto glyph = [&](uint8_t code, uint8_t* dst, int width) {
            uint8_t bits;
            bool flip = false;
            if (altchar) bits = chr[(256 + code) * 8 + r];
            else {
                bits = chr[code * 8 + r];
                if (code >= 0x40 && code < 0x80 && flashOn) flip = true;
            }
            for (int i = 0; i < 7; i++) {
                bool lit = (((bits >> i) & 1) == 0) != flip;
                for (int k = 0; k < width; k++) dst[i * width + k] = lit;
            }
        };
        for (int c = 0; c < 40; c++) {
            uint16_t a = textAddr(row, c, page2);
            if (col80) {
                glyph(auxVid(a), dots + c * 14, 1);
                glyph(mainVid(a), dots + c * 14 + 7, 1);
            } else glyph(mainVid(a), dots + c * 14, 2);
        }
        for (int x = 0; x < 560; x++) out[x] = dots[x] ? fg : bg;
        return;
    }
    if (!hires) {
        int row = v >> 3;
        for (int c = 0; c < 40; c++) {
            uint16_t a = textAddr(row, c, page2);
            auto nib = [&](uint8_t b) { return (v & 4) ? (b >> 4) : (b & 15); };
            if (dbl) {
                int an = nib(auxVid(a));
                an = ((an >> 1) | (an << 3)) & 15;
                for (int k = 0; k < 7; k++) out[c * 14 + k] = palette16[an];
                for (int k = 7; k < 14; k++) out[c * 14 + k] = palette16[nib(mainVid(a))];
            } else {
                uint32_t col = palette16[nib(mainVid(a))];
                for (int k = 0; k < 14; k++) out[c * 14 + k] = col;
            }
        }
        return;
    }
    if (dbl) {
        for (int c = 0; c < 40; c++) {
            uint16_t a = hiresAddr(v, c, page2);
            uint8_t ab = auxVid(a), mb = mainVid(a);
            for (int i = 0; i < 7; i++) {
                dots[c * 14 + i] = (ab >> i) & 1;
                dots[c * 14 + 7 + i] = (mb >> i) & 1;
            }
        }
    } else {
        uint8_t last = 0;
        for (int c = 0; c < 40; c++) {
            uint8_t b = mainVid(hiresAddr(v, c, page2));
            uint8_t* d = dots + c * 14;
            for (int i = 0; i < 7; i++) d[2 * i] = d[2 * i + 1] = (b >> i) & 1;
            if (b & 0x80) {
                for (int i = 13; i > 0; i--) d[i] = d[i - 1];
                d[0] = last;
            }
            last = d[13];
        }
    }
    if (mono) {
        for (int x = 0; x < 560; x++) out[x] = dots[x] ? 0xFFFFFFFF : 0xFF000000;
        return;
    }
    // NTSC colour: each dot's colour from the four dots around it.
    static const int LORES_ORDER[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    for (int x = 0; x < 560; x++) {
        int c = 0;
        for (int k = -1; k <= 2; k++) {
            int xx = x + k;
            if (xx >= 0 && xx < 560 && dots[xx]) c |= 1 << (xx & 3);
        }
        out[x] = palette16[LORES_ORDER[c]];
    }
}

// ------------------------------------------------------------------ SmartPort card (slot 7)

bool AppleIIgs::setVolume(int u, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    Volume v;
    v.data.assign(data, data + len);
    if (len >= 64 && memcmp(data, "2IMG", 4) == 0) {
        uint32_t fmt = data[0x0C] | data[0x0D] << 8 | data[0x0E] << 16 | uint32_t(data[0x0F]) << 24;
        uint32_t off = data[0x18] | data[0x19] << 8 | data[0x1A] << 16 | uint32_t(data[0x1B]) << 24;
        uint32_t flags = data[0x10] | data[0x11] << 8 | data[0x12] << 16 | uint32_t(data[0x13]) << 24;
        uint32_t dlen = data[0x1C] | data[0x1D] << 8 | data[0x1E] << 16 | uint32_t(data[0x1F]) << 24;
        if (fmt != 1) { err = "Only ProDOS-order 2MG images can be used as volumes"; return false; }
        if (off > len) { err = "Damaged 2MG image"; return false; }
        if (dlen == 0 || off + dlen > len) dlen = uint32_t(len - off);
        v.data.resize(off + dlen);
        v.offset = off;
        v.writeProtected = flags & 0x80000000u;
    } else if (ext == "dsk" || ext == "do") {
        // DOS-order 140K images: reorder the sectors into ProDOS blocks.
        if (len != 143360) { err = "Not a 140K disk image"; return false; }
        std::vector<uint8_t> po(len);
        static const uint8_t LOG2PHYS_DOS[16] = {0, 13, 11, 9, 7, 5, 3, 1, 14, 12, 10, 8, 6, 4, 2, 15};
        static const uint8_t LOG2PHYS_PRO[16] = {0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15};
        for (int t = 0; t < 35; t++)
            for (int ps = 0; ps < 16; ps++) {
                int dosLogical = -1, proLogical = -1;
                for (int l = 0; l < 16; l++) { if (LOG2PHYS_DOS[l] == ps) dosLogical = l; if (LOG2PHYS_PRO[l] == ps) proLogical = l; }
                memcpy(&po[t * 4096 + proLogical * 256], data + t * 4096 + dosLogical * 256, 256);
            }
        v.data = po;
    }
    if (v.data.size() - v.offset < 512) { err = "The disk image is too small"; return false; }
    v.loaded = true;
    v.chunkDirty.assign((v.data.size() >> 16) + 1, 0);
    vols[u] = std::move(v);
    return true;
}

// SmartPort units in order: the disk image (if any), then the hard disk, so
// whichever is present first is unit 1 (slot 7, drive 1) and boots.
AppleIIgs::Volume* AppleIIgs::unitVolume(int unit) {
    int n = 0;
    for (auto& v : vols) if (v.loaded && n++ == unit) return &v;
    return nullptr;
}

int AppleIIgs::blockRead(int unit, uint32_t block, uint32_t buf) {
    Volume* vp = unitVolume(unit);
    if (!vp) return 0x28;                                             // no device
    Volume& v = *vp;
    if (block >= v.blocks()) return 0x2D;                             // bad block
    const uint8_t* p = v.data.data() + v.offset + size_t(block) * 512;
    for (int i = 0; i < 512; i++) memWrite((buf + i) & 0xFFFFFF, p[i]);
    return 0;
}

int AppleIIgs::blockWrite(int unit, uint32_t block, uint32_t buf) {
    Volume* vp = unitVolume(unit);
    if (!vp) return 0x28;
    Volume& v = *vp;
    if (v.writeProtected) return 0x2B;
    if (block >= v.blocks()) return 0x2D;
    size_t at = v.offset + size_t(block) * 512;
    for (int i = 0; i < 512; i++) v.data[at + i] = memRead((buf + i) & 0xFFFFFF);
    v.dirty = true;
    v.chunkDirty[at >> 16] = 1;
    v.chunkDirty[(at + 511) >> 16] = 1;
    return 0;
}

bool AppleIIgs::wdm(uint8_t sig) {
    switch (sig) {
        case 0: bootCall(); return true;
        case 1: prodosCall(); return true;
        case 2: smartPortCall(); return true;
        default: return false;
    }
}

void AppleIIgs::bootCall() {
    int ret = blockRead(0, 0, 0x800);
    memWrite(0x7F8, 0xC7);
    memWrite(0x42, 0x01); memWrite(0x43, 0x70);
    memWrite(0x44, 0x00); memWrite(0x45, 0x08);
    memWrite(0x46, 0x00); memWrite(0x47, 0x00);
    cpu.X = 0x70;
    if (ret == 0 && memRead(0x800) != 0) cpu.PC = 0x801;
    else cpu.PC = 0xC600;                        // nothing to boot here: try slot 6
}

void AppleIIgs::prodosCall() {
    uint32_t dp = cpu.D;
    auto dpb = [&](int o) { return memRead((dp + o) & 0xFFFF); };
    int cmd = dpb(0x42), unitNum = dpb(0x43);
    uint32_t buf = dpb(0x44) | dpb(0x45) << 8;
    uint32_t blk = dpb(0x46) | dpb(0x47) << 8;
    memWrite(0x7F8, 0xC7);
    int unit = unitNum >> 7;
    int ret = 0x27;
    Volume* vp = unitVolume(unit);
    if (cmd == 0) {
        if (!vp) ret = 0x28;
        else {
            uint32_t n = std::min<uint32_t>(vp->blocks(), 0xFFFF);
            cpu.X = uint16_t((cpu.X & 0xFF00) | (n & 0xFF));
            cpu.Y = uint16_t((cpu.Y & 0xFF00) | (n >> 8));
            ret = 0;
        }
    } else if (cmd == 1) ret = blockRead(unit, blk, buf);
    else if (cmd == 2) ret = blockWrite(unit, blk, buf);
    else if (cmd == 3) ret = vp ? (vp->writeProtected ? 0x2B : 0) : 0x28;
    cpu.A = uint16_t((cpu.A & 0xFF00) | ret);
    if (ret) cpu.P |= W65C816::FC; else cpu.P &= ~W65C816::FC;
    if (ret) cpu.P &= ~W65C816::FZ; else cpu.P |= W65C816::FZ;
}

void AppleIIgs::smartPortCall() {
    memWrite(0x7F8, 0xC7);
    // The return address on the stack points at the command byte and the parameter list.
    uint16_t s = cpu.S;
    auto pull = [&]() -> uint8_t {
        if (cpu.E) s = uint16_t(0x100 | ((s + 1) & 0xFF)); else s++;
        return memRead(s);
    };
    uint16_t lo = pull(), hi = pull();
    cpu.S = s;
    uint32_t rts = uint32_t((lo | hi << 8) + 1) & 0xFFFF;
    uint32_t pb = uint32_t(cpu.PBR) << 16;
    uint8_t cmd = memRead(pb | rts);
    bool ext = cmd & 0x40;
    uint32_t list = memRead(pb | ((rts + 1) & 0xFFFF)) | memRead(pb | ((rts + 2) & 0xFFFF)) << 8;
    if (ext) list |= uint32_t(memRead(pb | ((rts + 3) & 0xFFFF))) << 16 | uint32_t(memRead(pb | ((rts + 4) & 0xFFFF))) << 24;
    list &= 0xFFFFFF;
    auto lb = [&](int o) { return memRead((list + o) & 0xFFFFFF); };
    int pcount = lb(0), unit = lb(1);
    int ret = 0;
    auto bufAt = [&](int o) -> uint32_t {
        uint32_t b = lb(o) | lb(o + 1) << 8;
        if (ext) b |= uint32_t(lb(o + 2)) << 16 | uint32_t(lb(o + 3)) << 24;
        return b & 0xFFFFFF;
    };
    int e = ext ? 2 : 0;
    switch (cmd & 0x3F) {
        case 0x00: {                                 // STATUS
            if (pcount != 3) { ret = 0x04; break; }
            uint32_t sp = bufAt(2);
            int code = lb(4 + e);
            if (unit == 0 && code == 0) {
                int n = (vols[0].loaded ? 1 : 0) + (vols[1].loaded ? 1 : 0);
                n = 2;
                uint8_t st8[8] = {uint8_t(n), 0xFF, 0x4B, 0x00, 0x00, 0x10, 0x00, 0x00};
                for (int i = 0; i < 8; i++) memWrite((sp + i) & 0xFFFFFF, st8[i]);
                cpu.X = uint16_t((cpu.X & 0xFF00) | 8); cpu.Y &= 0xFF00;
            } else if (unit >= 1 && unit <= 2 && (code == 0 || code == 3)) {
                Volume* vp = unitVolume(unit - 1);
                uint8_t stv = vp ? uint8_t(0xF8 | (vp->writeProtected ? 4 : 0)) : 0x80;
                uint32_t n = vp ? vp->blocks() : 0;
                uint32_t p = sp;
                memWrite(p++, stv);
                memWrite(p++, uint8_t(n)); memWrite(p++, uint8_t(n >> 8)); memWrite(p++, uint8_t(n >> 16));
                if (ext) memWrite(p++, uint8_t(n >> 24));
                if (code == 3) {
                    const char* name = vp == &vols[1] ? "KILOBYTE HD" : "KILOBYTE DISK";
                    memWrite(p++, uint8_t(strlen(name)));
                    for (int i = 0; i < 16; i++) memWrite(p++, i < (int)strlen(name) ? uint8_t(name[i]) : ' ');
                    memWrite(p++, 0x02); memWrite(p++, 0xC0);    // hard disk, extended and disk-switch aware
                    memWrite(p++, 0x00); memWrite(p++, 0x00);
                }
                cpu.X = uint16_t((cpu.X & 0xFF00) | (p - sp)); cpu.Y &= 0xFF00;
            } else ret = unit == 0 ? 0x21 : 0x28;
            break;
        }
        case 0x01: case 0x02: {                      // READ BLOCK, WRITE BLOCK
            if (pcount != 3) { ret = 0x04; break; }
            uint32_t b = bufAt(2);
            uint32_t blk = lb(4 + e) | lb(5 + e) << 8 | lb(6 + e) << 16;
            if (ext) blk |= uint32_t(lb(7 + e)) << 24;
            ret = (cmd & 0x3F) == 1 ? blockRead(unit - 1, blk, b) : blockWrite(unit - 1, blk, b);
            cpu.X &= 0xFF00; cpu.Y = uint16_t((cpu.Y & 0xFF00) | 2);
            break;
        }
        case 0x03:                                   // FORMAT
            if (pcount != 1) { ret = 0x04; break; }
            ret = (unit < 1 || unit > 2) ? 0x11 : (unitVolume(unit - 1) ? 0 : 0x28);
            break;
        case 0x04: case 0x05: case 0x06: case 0x07:  // CONTROL, INIT, OPEN, CLOSE
            ret = 0;
            break;
        default:
            ret = 0x01;
            break;
    }
    cpu.A = uint16_t((cpu.A & 0xFF00) | ret);
    if (ret) cpu.P |= W65C816::FC; else cpu.P &= ~W65C816::FC;
    if (ret) cpu.P &= ~W65C816::FZ; else cpu.P |= W65C816::FZ;
    cpu.PC = uint16_t(rts + 3 + (ext ? 2 : 0));
}

// ------------------------------------------------------------------ Disk II on slot 6

const std::vector<uint8_t>* AppleIIgs::currentTrack() {
    Drive525& d = drv[curDrive];
    if (!d.loaded) return nullptr;
    int q = d.halfTrack * 2;
    if (q < 0 || q >= 160) return nullptr;
    int t = d.tmap[q];
    if (t < 0 || t >= (int)d.tracks.size() || d.tracks[t].empty()) return nullptr;
    return &d.tracks[t];
}

void AppleIIgs::diskBit() {
    Drive525& d = drv[curDrive];
    const std::vector<uint8_t>* tr = currentTrack();
    if (q7) {
        if (tr && !d.writeProtected) {
            auto& bits = const_cast<std::vector<uint8_t>&>(*tr);
            d.bitPos %= bits.size();
            bits[d.bitPos] = writeReg >> 7;
            d.dirty = true;
        }
        writeReg <<= 1;
        if (tr) d.bitPos = uint32_t((d.bitPos + 1) % tr->size()); else d.bitPos++;
        return;
    }
    uint8_t b;
    if (tr) {
        d.bitPos %= tr->size();
        b = (*tr)[d.bitPos];
        d.bitPos = uint32_t((d.bitPos + 1) % tr->size());
    } else {
        noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;
        b = (noise & 7) == 0;
        d.bitPos++;
    }
    if (latch & 0x80) {
        pendBits = uint8_t((pendBits << 1) | b);
        if (++holdBits >= 2) { latch = pendBits; pendBits = 0; holdBits = 0; }
    } else latch = uint8_t((latch << 1) | b);
}

void AppleIIgs::diskAdvance() {
    uint64_t now = usecs();
    if (!motorOn) { diskCycle = now; return; }
    uint64_t n = (now - diskCycle) / 4;
    diskCycle += n * 4;
    if (n > 200 && !q7) {
        const std::vector<uint8_t>* tr = currentTrack();
        if (tr) drv[curDrive].bitPos = uint32_t((drv[curDrive].bitPos + (n - 64)) % tr->size());
        n = 64;
    }
    while (n--) diskBit();
}

void AppleIIgs::stepHead() {
    Drive525& d = drv[curDrive];
    int ht = d.halfTrack;
    int dir = 0;
    if (phases & (1 << ((ht + 1) & 3))) dir++;
    if (phases & (1 << ((ht + 3) & 3))) dir--;
    if (!dir) return;
    const std::vector<uint8_t>* before = currentTrack();
    size_t oldLen = before ? before->size() : 51200;
    d.halfTrack = std::max(0, std::min(79, ht + dir));
    const std::vector<uint8_t>* after = currentTrack();
    if (after && oldLen) d.bitPos = uint32_t(uint64_t(d.bitPos) * after->size() / oldLen);
}

uint8_t AppleIIgs::diskIo(int reg, bool isWrite, uint8_t v) {
    if (c031 & 0x40) {
        // 3.5-inch drives: none are connected.
        switch (reg) {
            case 8: motorOn = false; break;
            case 12: q6 = false; break;
            case 13: q6 = true; break;
            case 14: q7 = false; break;
            case 15: q7 = true; break;
        }
        if (reg < 8) { int ph = reg >> 1; if (reg & 1) phases |= 1 << ph; else phases &= ~(1 << ph); }
        if (reg == 9) motorOn = true;
        if (isWrite && q6 && q7 && !motorOn) iwmMode = v & 0x1F;
        if (reg & 1) return 0xFF;
        if (q6 && !q7) return uint8_t(0x80 | (motorOn ? 0x20 : 0) | (iwmMode & 0x1F));
        if (!q6 && q7) return 0x80;
        return 0xFF;
    }
    if (motorOffAt >= 0 && int64_t(usecs()) >= motorOffAt) { diskAdvance(); motorOn = false; motorOffAt = -1; }
    diskAdvance();
    switch (reg) {
        case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: {
            int ph = reg >> 1;
            if (reg & 1) phases |= 1 << ph; else phases &= ~(1 << ph);
            if (motorOn) stepHead();
            break;
        }
        case 8:
            if (motorOn && motorOffAt < 0) motorOffAt = int64_t(usecs()) + 1020484;
            break;
        case 9: motorOn = true; motorOffAt = -1; break;
        case 10: curDrive = 0; break;
        case 11: curDrive = 1; break;
        case 12: q6 = false; break;
        case 13: q6 = true; break;
        case 14: q7 = false; break;
        case 15: q7 = true; break;
    }
    if (isWrite && q7 && q6) {
        if (motorOn) writeReg = v;
        else iwmMode = v & 0x1F;
    }
    if (reg & 1) return 0xFF;
    if ((phases & 0xA) == 0xA) {
        // Phases 1 and 3 together select the SmartPort bus (ENABLE2): nothing answers on it.
        if (q6 && !q7) return uint8_t(0x80 | (motorOn ? 0x20 : 0) | (iwmMode & 0x1F));
        if (!q6 && q7) return (++handshake & 3) ? 0xC0 : 0x80;
        return 0xFF;
    }
    if (q6 && !q7) {
        bool wp = drv[curDrive].loaded ? drv[curDrive].writeProtected : false;
        return uint8_t((wp ? 0x80 : 0) | (motorOn ? 0x20 : 0) | (iwmMode & 0x1F));
    }
    if (!q6 && q7) return 0x80;
    return latch;
}

bool AppleIIgs::insert525(int dn, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    Drive525 d;
    memset(d.tmap, -1, sizeof d.tmap);
    d.original.assign(data, data + len);
    if (len >= 12 && (memcmp(data, "WOZ1", 4) == 0 || memcmp(data, "WOZ2", 4) == 0)) {
        bool v2 = data[3] == '2';
        d.format = v2 ? FMT_WOZ2 : FMT_WOZ1;
        size_t p = 12;
        const uint8_t* tmap = nullptr;
        const uint8_t* trks = nullptr;
        size_t trksLen = 0;
        while (p + 8 <= len) {
            uint32_t sz = data[p + 4] | (data[p + 5] << 8) | (data[p + 6] << 16) | (uint32_t(data[p + 7]) << 24);
            const uint8_t* c = data + p + 8;
            if (p + 8 + sz > len) break;
            if (memcmp(data + p, "INFO", 4) == 0) {
                if (sz > 1 && c[1] != 1) { err = "Only 5.25-inch WOZ disks are supported"; return false; }
                if (sz > 2) d.writeProtected = c[2] != 0;
            } else if (memcmp(data + p, "TMAP", 4) == 0) tmap = c;
            else if (memcmp(data + p, "TRKS", 4) == 0) { trks = c; trksLen = sz; }
            p += 8 + sz;
        }
        if (!tmap || !trks) { err = "The WOZ file is incomplete"; return false; }
        int maxIdx = -1;
        for (int q = 0; q < 160; q++) {
            d.tmap[q] = tmap[q] == 0xFF ? -1 : int8_t(tmap[q]);
            maxIdx = std::max(maxIdx, int(d.tmap[q]));
        }
        d.tracks.resize(maxIdx + 1);
        for (int t = 0; t <= maxIdx; t++) {
            const uint8_t* src;
            uint32_t bitCount;
            if (v2) {
                const uint8_t* e = trks + t * 8;
                uint16_t start = e[0] | (e[1] << 8);
                bitCount = e[4] | (e[5] << 8) | (e[6] << 16) | (uint32_t(e[7]) << 24);
                if (size_t(start) * 512 + (bitCount + 7) / 8 > len) continue;
                src = data + size_t(start) * 512;
            } else {
                if (size_t(t + 1) * 6656 > trksLen) continue;
                src = trks + t * 6656;
                bitCount = src[6648] | (src[6649] << 8);
            }
            auto& bits = d.tracks[t];
            bits.resize(bitCount);
            for (uint32_t i = 0; i < bitCount; i++) bits[i] = (src[i >> 3] >> (7 - (i & 7))) & 1;
        }
    } else if (ext == "nib" || len == 232960) {
        if (len < 232960) { err = "Not a .NIB disk image"; return false; }
        d.format = FMT_NIB;
        d.tracks.resize(35);
        for (int t = 0; t < 35; t++) {
            for (int i = 0; i < 6656; i++) putByte(d.tracks[t], data[t * 6656 + i]);
            for (int q = std::max(0, t * 4 - 1); q <= std::min(159, t * 4 + 1); q++) d.tmap[q] = int8_t(t);
        }
    } else {
        if (len < 143360) { err = "Not a 140K Apple disk image"; return false; }
        bool prodos = ext == "po";
        if (ext == "dsk") {
            bool dosVtoc = data[0x11000 + 1] == 17 && data[0x11000 + 3] == 3;
            bool proVol = data[0x400] == 0 && data[0x401] == 0 && (data[0x404] & 0xF0) == 0xF0;
            prodos = proVol && !dosVtoc;
        }
        d.format = prodos ? FMT_PRODOS : FMT_DOS;
        d.tracks.resize(35);
        for (int t = 0; t < 35; t++) {
            nibblizeTrack(data + t * 4096, t, prodos ? PRODOS_ORDER : DOS_ORDER, d.tracks[t]);
            for (int q = std::max(0, t * 4 - 1); q <= std::min(159, t * 4 + 1); q++) d.tmap[q] = int8_t(t);
        }
    }
    d.loaded = true;
    d.halfTrack = drv[dn].halfTrack;
    drv[dn] = std::move(d);
    return true;
}

std::vector<uint8_t> AppleIIgs::image525(int dn) {
    Drive525& d = drv[dn];
    if (!d.loaded) return {};
    std::vector<uint8_t> out = d.original;
    if (d.format == FMT_DOS || d.format == FMT_PRODOS) {
        for (int t = 0; t < 35 && t < (int)d.tracks.size(); t++)
            denibblizeTrack(d.tracks[t], d.format == FMT_PRODOS ? PRODOS_ORDER : DOS_ORDER, out.data() + t * 4096);
    } else if (d.format == FMT_NIB) {
        for (int t = 0; t < 35; t++) {
            std::vector<uint8_t> n = trackNibbles(d.tracks[t], 1);
            for (int i = 0; i < 6656; i++) out[t * 6656 + i] = i < (int)n.size() ? n[i] : 0xFF;
        }
    } else {
        bool v2 = d.format == FMT_WOZ2;
        size_t p = 12;
        uint8_t* trks = nullptr;
        while (p + 8 <= out.size()) {
            uint32_t sz = out[p + 4] | (out[p + 5] << 8) | (out[p + 6] << 16) | (uint32_t(out[p + 7]) << 24);
            if (memcmp(out.data() + p, "TRKS", 4) == 0) { trks = out.data() + p + 8; break; }
            p += 8 + sz;
        }
        if (!trks) return out;
        for (size_t t = 0; t < d.tracks.size(); t++) {
            const auto& bits = d.tracks[t];
            if (bits.empty()) continue;
            uint8_t* dst;
            if (v2) {
                uint16_t start = trks[t * 8] | (trks[t * 8 + 1] << 8);
                dst = out.data() + size_t(start) * 512;
            } else dst = trks + t * 6656;
            for (size_t i = 0; i < bits.size(); i++) {
                if (bits[i]) dst[i >> 3] |= 0x80 >> (i & 7); else dst[i >> 3] &= ~(0x80 >> (i & 7));
            }
        }
        uint32_t crc = crc32(0L, out.data() + 12, uInt(out.size() - 12));
        out[8] = crc & 0xFF; out[9] = (crc >> 8) & 0xFF; out[10] = (crc >> 16) & 0xFF; out[11] = crc >> 24;
    }
    d.original = out;
    return out;
}

// ------------------------------------------------------------------ files

bool AppleIIgs::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    bool is525 = ext == "nib" || ext == "woz" || ((ext == "dsk" || ext == "do") && len == 143360);
    if (ext == "dsk" && len == 143360) {
        // ProDOS disks in .dsk files work best as SmartPort volumes; DOS 3.3 needs the Disk II.
        bool proVol = data[0x400] == 0 && data[0x401] == 0 && (data[0x404] & 0xF0) == 0xF0;
        bool dosVtoc = data[0x11000 + 1] == 17 && data[0x11000 + 3] == 3;
        if (proVol && !dosVtoc) is525 = false;
    }
    if (is525) {
        if (!insert525(0, data, len, ext, err)) return false;
        vols[0] = Volume();
    } else if (ext == "hdv" || ((ext == "po" || ext == "2mg" || ext == "2img") && len > 1638400)) {
        // Big volumes are the hard disk (unit 2), written back in place by the app.
        if (!setVolume(1, data, len, ext, err)) return false;
    } else if (ext == "po" || ext == "2mg" || ext == "2img" || ext == "dsk" || ext == "img") {
        if (!setVolume(0, data, len, ext, err)) return false;
        drv[0] = Drive525();
        memset(drv[0].tmap, -1, sizeof drv[0].tmap);
    } else {
        err = "Unsupported file type: ." + ext;
        return false;
    }
    if (autoStart) powerOn();
    return true;
}

std::vector<uint8_t> AppleIIgs::diskImage() {
    if (vols[0].loaded) {
        if (!vols[0].dirty) return {};
        vols[0].dirty = false;
        return vols[0].data;
    }
    if (drv[0].loaded && drv[0].dirty) {
        std::vector<uint8_t> out = image525(0);
        drv[0].dirty = false;
        return out;
    }
    return {};
}

void AppleIIgs::diskEject() {
    vols[0] = Volume();
    drv[0] = Drive525();
    memset(drv[0].tmap, -1, sizeof drv[0].tmap);
}

std::vector<uint8_t> AppleIIgs::takeHardDisk() {
    vols[1].dirty = false;
    std::fill(vols[1].chunkDirty.begin(), vols[1].chunkDirty.end(), 0);
    return vols[1].data;
}

void AppleIIgs::removeHardDisk() { vols[1] = Volume(); }

int AppleIIgs::attachHardDiskFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> d;
    if (n >= 1024) { d.resize(size_t(n)); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
    fclose(f);
    if (d.empty()) return 1;
    std::string err;
    std::string ext = path.size() > 4 && path.compare(path.size() - 4, 4, ".2mg") == 0 ? "2mg" : "po";
    if (!setVolume(1, d.data(), d.size(), ext, err)) return 1;
    return 0;
}

int AppleIIgs::flushHardDiskFile(const std::string& path) {
    Volume& v = vols[1];
    if (!v.dirty || !v.loaded) return 0;
    FILE* f = fopen(path.c_str(), "r+b");
    bool whole = false;
    if (f) { fseek(f, 0, SEEK_END); whole = size_t(ftell(f)) != v.data.size(); }
    else { f = fopen(path.c_str(), "wb"); whole = true; if (!f) return 1; }
    bool ok = true;
    for (size_t c = 0; c < v.chunkDirty.size(); c++) {
        if (!whole && !v.chunkDirty[c]) continue;
        size_t at = c << 16;
        if (at >= v.data.size()) break;
        size_t n = std::min<size_t>(0x10000, v.data.size() - at);
        if (fseek(f, long(at), SEEK_SET) != 0 || fwrite(v.data.data() + at, 1, n, f) != n) { ok = false; break; }
        v.chunkDirty[c] = 0;
    }
    if (fclose(f) != 0) ok = false;
    if (ok) v.dirty = false;
    return ok ? 0 : 1;
}

// A blank ProDOS volume: boot blocks, the volume directory (blocks 2-5), the free-block bitmap.
std::vector<uint8_t> AppleIIgs::makeHardDisk(int megabytes, const std::string& name) {
    uint32_t blocks = uint32_t(megabytes) * 2048;
    if (blocks > 65535) blocks = 65535;
    std::vector<uint8_t> d(size_t(blocks) * 512, 0);
    auto blk = [&](uint32_t b) { return d.data() + size_t(b) * 512; };
    // Volume directory key block 2, chained 2-3-4-5.
    for (uint32_t b = 2; b <= 5; b++) {
        uint8_t* p = blk(b);
        uint16_t prev = b == 2 ? 0 : uint16_t(b - 1), next = b == 5 ? 0 : uint16_t(b + 1);
        p[0] = uint8_t(prev); p[1] = uint8_t(prev >> 8); p[2] = uint8_t(next); p[3] = uint8_t(next >> 8);
    }
    std::string n;
    for (char c : name) {
        char u = (c >= 'a' && c <= 'z') ? char(c - 32) : c;
        if ((u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9' && !n.empty()) || (u == '.' && !n.empty())) n += u;
        if (n.size() == 15) break;
    }
    if (n.empty()) n = "HARD.DISK";
    uint8_t* h = blk(2) + 4;
    h[0] = uint8_t(0xF0 | n.size());
    memcpy(h + 1, n.data(), n.size());
    // creation date/time (ProDOS format)
    time_t now = time(nullptr);
    struct tm lt;
    localtime_r(&now, &lt);
    uint16_t date = uint16_t(((lt.tm_year % 100) << 9) | ((lt.tm_mon + 1) << 5) | lt.tm_mday);
    h[0x18] = uint8_t(date); h[0x19] = uint8_t(date >> 8);
    h[0x1A] = uint8_t(lt.tm_min); h[0x1B] = uint8_t(lt.tm_hour);
    h[0x1C] = 0; h[0x1D] = 0;                 // version, min version
    h[0x1E] = 0xC3;                           // access
    h[0x1F] = 0x27;                           // entry length
    h[0x20] = 0x0D;                           // entries per block
    h[0x21] = 0; h[0x22] = 0;                 // file count
    uint32_t bitmapBlocks = (blocks + 4095) / 4096;
    h[0x23] = 6; h[0x24] = 0;                 // bitmap pointer
    h[0x25] = uint8_t(blocks); h[0x26] = uint8_t(blocks >> 8);
    // Free-block bitmap: blocks 0-5 and the bitmap itself are in use.
    uint32_t used = 6 + bitmapBlocks;
    for (uint32_t b = 0; b < blocks; b++) {
        if (b < used) continue;
        uint8_t* bm = blk(6) + b / 8;
        *bm |= 0x80 >> (b & 7);
    }
    return d;
}

// ------------------------------------------------------------------ save states

namespace {
template <class T> void put(StateWriter& w, const T& v) { w.bytes(reinterpret_cast<const uint8_t*>(&v), sizeof v); }
template <class T> void get(StateReader& r, T& v) { r.bytes(reinterpret_cast<uint8_t*>(&v), sizeof v); }
}

std::vector<uint8_t> AppleIIgs::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_APPLE2GS);
    put(w, cpu.A); put(w, cpu.X); put(w, cpu.Y); put(w, cpu.S); put(w, cpu.D); put(w, cpu.PC);
    put(w, cpu.DBR); put(w, cpu.PBR); put(w, cpu.P); put(w, cpu.E); put(w, cpu.stopped); put(w, cpu.waiting); put(w, cpu.nmiPending);
    w.bytes(fast.data(), fast.size());
    w.bytes(slow.data(), slow.size());
    put(w, statereg); put(w, shadow); put(w, speed); put(w, slotRom); put(w, newVideo); put(w, textColour);
    put(w, clockCtl); put(w, clockData); put(w, store80); put(w, col80); put(w, altchar); put(w, textMode); put(w, mixed); put(w, hires);
    put(w, an3); put(w, mono); put(w, ticks); put(w, frameTick); put(w, vline); put(w, frames); put(w, qsecCount); put(w, secCount);
    put(w, c041); put(w, c046); put(w, c023);
    put(w, adbState); put(w, adbCmd); put(w, adbCmdData); put(w, adbData); put(w, adbRam); put(w, adbCmdLen); put(w, adbCmdSoFar);
    put(w, adbDataPending); put(w, adbIntByte); put(w, adbMode); put(w, c027); put(w, c025); put(w, kbdDevAddr); put(w, mouseDevAddr);
    put(w, kbdCtlAddr); put(w, mouseCtlAddr); put(w, kbdReg3); put(w, kbdReg0); put(w, kbdReg0Pos); put(w, kbdBuf); put(w, kbdBuffered);
    put(w, repeatDelay); put(w, repeatRate); put(w, capsLock);
    put(w, bram); put(w, clkMode); put(w, clkReg); put(w, clkRead); put(w, clkTime);
    put(w, speaker); w.bytes(docRam, sizeof docRam); put(w, gluCtl); put(w, gluSaved); put(w, gluPtr);
    put(w, osc); put(w, oscCount); put(w, docE0); put(w, docIrq); put(w, docTick);
    put(w, border); put(w, curDrive); put(w, phases); put(w, motorOn); put(w, q6); put(w, q7); put(w, latch); put(w, iwmMode); put(w, c031);
    for (auto& d : drv) { put(w, d.halfTrack); put(w, d.bitPos); }
    return w.v;
}

bool AppleIIgs::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_APPLE2GS) return false;
    get(r, cpu.A); get(r, cpu.X); get(r, cpu.Y); get(r, cpu.S); get(r, cpu.D); get(r, cpu.PC);
    get(r, cpu.DBR); get(r, cpu.PBR); get(r, cpu.P); get(r, cpu.E); get(r, cpu.stopped); get(r, cpu.waiting); get(r, cpu.nmiPending);
    r.bytes(fast.data(), fast.size());
    r.bytes(slow.data(), slow.size());
    get(r, statereg); get(r, shadow); get(r, speed); get(r, slotRom); get(r, newVideo); get(r, textColour);
    get(r, clockCtl); get(r, clockData); get(r, store80); get(r, col80); get(r, altchar); get(r, textMode); get(r, mixed); get(r, hires);
    get(r, an3); get(r, mono); get(r, ticks); get(r, frameTick); get(r, vline); get(r, frames); get(r, qsecCount); get(r, secCount);
    get(r, c041); get(r, c046); get(r, c023);
    get(r, adbState); get(r, adbCmd); get(r, adbCmdData); get(r, adbData); get(r, adbRam); get(r, adbCmdLen); get(r, adbCmdSoFar);
    get(r, adbDataPending); get(r, adbIntByte); get(r, adbMode); get(r, c027); get(r, c025); get(r, kbdDevAddr); get(r, mouseDevAddr);
    get(r, kbdCtlAddr); get(r, mouseCtlAddr); get(r, kbdReg3); get(r, kbdReg0); get(r, kbdReg0Pos); get(r, kbdBuf); get(r, kbdBuffered);
    get(r, repeatDelay); get(r, repeatRate); get(r, capsLock);
    get(r, bram); get(r, clkMode); get(r, clkReg); get(r, clkRead); get(r, clkTime);
    get(r, speaker); r.bytes(docRam, sizeof docRam); get(r, gluCtl); get(r, gluSaved); get(r, gluPtr);
    get(r, osc); get(r, oscCount); get(r, docE0); get(r, docIrq); get(r, docTick);
    get(r, border); get(r, curDrive); get(r, phases); get(r, motorOn); get(r, q6); get(r, q7); get(r, latch); get(r, iwmMode); get(r, c031);
    for (auto& d : drv) { get(r, d.halfTrack); get(r, d.bitPos); }
    if (!r.ok) return false;
    cpu.normalise();
    keyDown = hardKeyDown = false;
    memset(keyIsDown, 0, sizeof keyIsDown);
    mouseDx = mouseDy = 0;
    motorOffAt = -1;
    diskCycle = usecs();
    typeQueue.clear();
    updateIrq();
    return true;
}

std::string AppleIIgs::debugInfo() {
    char b[512];
    snprintf(b, sizeof b, "PC=%02X:%04X A=%04X X=%04X Y=%04X S=%04X D=%04X DBR=%02X P=%02X E=%d st=%03X sh=%02X spd=%02X nv=%02X line=%d",
             cpu.PBR, cpu.PC, cpu.A, cpu.X, cpu.Y, cpu.S, cpu.D, cpu.DBR, cpu.P, cpu.E, statereg, shadow, speed, newVideo, vline);
    char c[160];
    snprintf(c, sizeof c, " c041=%02X c046=%02X c023=%02X c025=%02X c027=%02X kbd=%02X/%d adbMode=%02X int=%02X pend=%d irq=%d",
             c041, c046, c023, c025, c027, kbdBuf[0], kbdBuffered, adbMode, adbIntByte, adbDataPending, cpu.irqLine);
    strncat(b, c, sizeof b - strlen(b) - 1);
    return b;
}
