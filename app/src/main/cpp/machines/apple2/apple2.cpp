// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "apple2.h"
#include <algorithm>
#include <cstring>
#include <zlib.h>

// Colours of the 16 lo-res / double hi-res values (bit n = dot n of 4).
static const uint32_t PALETTE[16] = {
    0xFF000000, 0xFFDD0033, 0xFF000099, 0xFFDD22DD, 0xFF007722, 0xFF555555, 0xFF2222FF, 0xFF66AAFF,
    0xFF885500, 0xFFFF6600, 0xFFAAAAAA, 0xFFFF9988, 0xFF11DD00, 0xFFFFFF00, 0xFF44FF99, 0xFFFFFFFF,
};

// ------------------------------------------------------------------ disk encoding

static const uint8_t DOS_ORDER[16] = {0, 7, 14, 6, 13, 5, 12, 4, 11, 3, 10, 2, 9, 1, 8, 15};
static const uint8_t PRODOS_ORDER[16] = {0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15};
static const uint8_t GCR62[64] = {
    0x96, 0x97, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F, 0xA6, 0xA7, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
    0xB4, 0xB5, 0xB6, 0xB7, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xCB, 0xCD, 0xCE, 0xCF, 0xD3,
    0xD6, 0xD7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC,
    0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
};

static void putByte(std::vector<uint8_t>& bits, uint8_t b, int n = 8) {
    for (int i = 7; i >= 0; i--) bits.push_back((b >> i) & 1);
    for (int i = 8; i < n; i++) bits.push_back(0);      // sync bytes are 10 bits long
}

static void put44(std::vector<uint8_t>& bits, uint8_t v) {
    putByte(bits, (v >> 1) | 0xAA);
    putByte(bits, v | 0xAA);
}

// A standard 16-sector track. `data` is 16 sectors in the image's order.
static void nibblizeTrack(const uint8_t* data, int track, const uint8_t* order, std::vector<uint8_t>& bits) {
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

// The nibbles of a track as the drive's read logic sees them (two turns, to
// catch sectors that wrap past the end).
static std::vector<uint8_t> trackNibbles(const std::vector<uint8_t>& bits, int turns = 2) {
    std::vector<uint8_t> out;
    uint8_t reg = 0;
    size_t n = bits.size();
    for (size_t i = 0; i < n * turns; i++) {
        reg = (reg << 1) | bits[i % n];
        if (reg & 0x80) { out.push_back(reg); reg = 0; }
    }
    return out;
}

static int un44(uint8_t a, uint8_t b) { return ((a << 1) | 1) & b; }

// Decodes the sectors found on a track into `data` (16 sectors in the image's order).
static void denibblizeTrack(const std::vector<uint8_t>& bits, const uint8_t* order, uint8_t* data) {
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

// ------------------------------------------------------------------ setup

Apple2::Apple2(const uint8_t* roms, size_t len) : cpu(this) {
    memset(rom, 0xFF, sizeof rom);
    memset(diskRom, 0xFF, sizeof diskRom);
    memset(charII, 0, sizeof charII);
    memset(charIIe, 0xFF, sizeof charIIe);
    size_t p = 0;
    auto take = [&](uint8_t* dst, size_t n) { if (p + n <= len) memcpy(dst, roms + p, n); p += n; };
    take(rom[0] + 0x1000, 0x3000);
    take(rom[1] + 0x1000, 0x3000);
    take(rom[2], 0x4000);
    take(rom[3], 0x4000);
    take(diskRom, 256);
    take(charII, 2048);
    take(charIIe, 4096);
    memset(sscRom, 0xFF, sizeof sscRom);
    take(sscRom, 2048);
    if (p + 0x4000 <= len) { memcpy(rom[4], roms + p, 0x4000); haveIIc = true; }
    memset(fb, 0, sizeof fb);
    powerOn();
}

const uint8_t* Apple2::sysRom() const {
    switch (model) {
        case MODEL_II: return rom[0];
        case MODEL_IIPLUS: return rom[1];
        case MODEL_IIE: return rom[2];
        case MODEL_IIC: return haveIIc ? rom[4] : rom[3];
        default: return rom[3];
    }
}

void Apple2::powerOn() {
    // Power-up RAM pattern of the real machines: pairs of $00 and $FF.
    for (int i = 0; i < 0x10000; i++) main[i] = aux[i] = (i & 2) ? 0xFF : 0x00;
    reset();
}

void Apple2::reset() {
    store80 = ramrd = ramwrt = intcxrom = altzp = slotc3rom = col80 = altchar = intc8rom = false;
    lcBank2 = true; lcRead = false; lcWrite = true; lcPrewrite = false;
    textMode = true; mixed = page2 = hires = dhires = false;
    if (model == MODEL_IIC) intcxrom = true;
    motorOn = false; motorOffAt = -1; q6 = q7 = false; phases = 0;
    ssc.setup(&serial, CLOCK);
    ssc.reset();
    c8Ssc = false;
    kbd &= 0x7F;
    typeState = 0;
    cpu.cmos = model == MODEL_IIE_ENH || model == MODEL_IIC;
    cpu.reset();
    cpu.exact = true;
}

void Apple2::setOption(int id, int value) {
    if (id == OPT_MODEL) {
        int m = value;
        if (m != MODEL_II && m != MODEL_IIPLUS && m != MODEL_IIE && m != MODEL_IIE_ENH && m != MODEL_IIC) m = MODEL_IIE_ENH;
        if (m == MODEL_IIC && !haveIIc) m = MODEL_IIE_ENH;
        if (m != model) { model = m; powerOn(); }
    }
}

int Apple2::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return drives[0].loaded ? 1 : 0;
        case OPT_DISK_MODIFIED: return drives[0].dirty ? 1 : 0;
        case OPT_HD_MODIFIED: return hd.dirty ? 1 : 0;
        case OPT_DRIVE_BUSY: return motorOn ? 1 : 0;
        case OPT_LEDS: return (capsLock ? 2 : 0) | (motorOn ? 1 : 0);
        default: return 0;
    }
}

// ------------------------------------------------------------------ keyboard

bool Apple2::anyKeyDown() const {
    for (int k = 0; k < 0x100; k++) if (keysDown[k]) return true;
    return false;
}

int Apple2::asciiFor(int key) const {
    bool shift = keysDown[KEY_SHIFT], ctrl = keysDown[KEY_CTRL];
    int c = key;
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') {
        if (ctrl) return c & 0x1F;
        if (!isIIe()) {
            if (shift && c == 'N') return '^';
            if (shift && c == 'M') return ']';
            if (shift && c == 'P') return '@';
            return c;
        }
        return (shift || capsLock) ? c : c + 32;
    }
    if (shift) {
        static const char* E_IN = "1234567890-=[]\\;',./`";
        static const char* E_OUT = "!@#$%^&*()_+{}|:\"<>?~";
        static const char* P_IN = "123456789:;-,./";
        static const char* P_OUT = "!\"#$%&'()*+=<>?";
        const char* in = isIIe() ? E_IN : P_IN;
        const char* out = isIIe() ? E_OUT : P_OUT;
        const char* f = (c > 0 && c < 128) ? strchr(in, c) : nullptr;
        if (f) c = out[f - in];
    }
    if (ctrl && c >= '@' && c <= '_') return c & 0x1F;
    return c;
}

void Apple2::pressKey(int key) {
    int c = asciiFor(key);
    if (c < 0 || c > 127) return;
    kbd = uint8_t(c) | 0x80;
}

void Apple2::setKey(int key, bool down) {
    if (key < 0 || key >= 0x110) return;
    if (key == KEY_RESET) {
        if (down) {
            // Ctrl+Open Apple+Reset restarts the computer from cold.
            if (keysDown[KEY_CTRL] && keysDown[KEY_OPEN_APPLE]) powerOn(); else reset();
        }
        return;
    }
    if (key == KEY_CAPS) { if (down) capsLock = !capsLock; return; }
    keysDown[key] = down;
    if (key >= 0x100) return;
    if (down) {
        pressKey(key);
        lastKey = key;
        repeatTimer = 32;
    } else if (key == lastKey) lastKey = -1;
}

// ------------------------------------------------------------------ memory

void Apple2::lcSwitch(uint16_t a, bool isWrite) {
    int n = a & 0x0F;
    lcBank2 = !(n & 8);
    lcRead = (n & 3) == 0 || (n & 3) == 3;
    if (n & 1) {
        if (!isWrite) { if (lcPrewrite) lcWrite = true; lcPrewrite = true; }
        else lcPrewrite = false;
    } else {
        lcWrite = false;
        lcPrewrite = false;
    }
}

uint16_t Apple2::textAddr(int row, int col) const {
    uint16_t base = (page2 && !store80) ? 0x800 : 0x400;
    return base + (row & 7) * 0x80 + (row >> 3) * 0x28 + col;
}

uint16_t Apple2::hiresAddr(int line, int col) const {
    uint16_t base = (page2 && !store80) ? 0x4000 : 0x2000;
    return base + (line & 7) * 0x400 + ((line >> 3) & 7) * 0x80 + (line >> 6) * 0x28 + col;
}

// What the video circuit is fetching right now: what reads of empty I/O return.
uint8_t Apple2::floatingBus() {
    int col = std::max(0, lineCycle - 25);
    int line = vline % 192;
    bool gr = !textMode && hires && !(mixed && line >= 160);
    uint16_t a = gr ? hiresAddr(line, std::min(col, 39)) : textAddr(line >> 3, std::min(col, 39));
    return main[a];
}

// Slot 1: a parallel printer card of our own. Its firmware (PR#1) sends each
// character to C090 and shows it on the screen too.
static const uint8_t PRINTER_ROM[8] = {
    0x8D, 0x90, 0xC0,               // STA $C090 : the printer
    0x4C, 0xF0, 0xFD,               // JMP $FDF0 : and the screen (COUT1)
    0x00, 0x00};

uint8_t Apple2::io(uint16_t a, bool isWrite, uint8_t v) {
    uint8_t lo = a & 0xFF;
    if (lo == 0x90) { if (isWrite) printer.put(uint8_t(v & 0x7F)); return 0; }   // slot 1: the printer
    if (lo < 0x10) {
        if (isWrite && isIIe()) {
            switch (lo) {
                case 0x00: store80 = false; break;   case 0x01: store80 = true; break;
                case 0x02: ramrd = false; break;     case 0x03: ramrd = true; break;
                case 0x04: ramwrt = false; break;    case 0x05: ramwrt = true; break;
                case 0x06: if (model != MODEL_IIC) intcxrom = false; break;
                case 0x07: intcxrom = true; break;
                case 0x08: altzp = false; break;     case 0x09: altzp = true; break;
                case 0x0A: slotc3rom = false; break; case 0x0B: slotc3rom = true; break;
                case 0x0C: col80 = false; break;     case 0x0D: col80 = true; break;
                case 0x0E: altchar = false; break;   case 0x0F: altchar = true; break;
            }
            return 0;
        }
        return kbd;
    }
    if (lo < 0x20) {
        if (lo == 0x10 || isWrite || !isIIe()) {
            bool any = anyKeyDown();
            kbd &= 0x7F;
            return isIIe() ? uint8_t((any ? 0x80 : 0) | kbd) : floatingBus();
        }
        bool f = false;
        switch (lo) {
            case 0x11: f = lcBank2; break;    case 0x12: f = lcRead; break;
            case 0x13: f = ramrd; break;      case 0x14: f = ramwrt; break;
            case 0x15: f = intcxrom; break;   case 0x16: f = altzp; break;
            case 0x17: f = slotc3rom; break;  case 0x18: f = store80; break;
            case 0x19: f = vline < 192; break;
            case 0x1A: f = textMode; break;   case 0x1B: f = mixed; break;
            case 0x1C: f = page2; break;      case 0x1D: f = hires; break;
            case 0x1E: f = altchar; break;    case 0x1F: f = col80; break;
        }
        return (f ? 0x80 : 0) | (kbd & 0x7F);
    }
    if (lo >= 0x30 && lo < 0x40) { speaker = !speaker; return floatingBus(); }
    if (lo >= 0x50 && lo < 0x60) {
        switch (lo) {
            case 0x50: textMode = false; break;  case 0x51: textMode = true; break;
            case 0x52: mixed = false; break;     case 0x53: mixed = true; break;
            case 0x54: page2 = false; break;     case 0x55: page2 = true; break;
            case 0x56: hires = false; break;     case 0x57: hires = true; break;
            case 0x5E: if (isIIe()) dhires = true; break;
            case 0x5F: if (isIIe()) dhires = false; break;
        }
        return floatingBus();
    }
    if (lo >= 0x60 && lo < 0x70) {
        uint8_t fl = floatingBus() & 0x7F;
        switch (lo & 7) {
            case 1: return fl | (((joy & JOY_FIRE) || keysDown[KEY_OPEN_APPLE]) ? 0x80 : 0);
            case 2: return fl | (keysDown[KEY_SOLID_APPLE] ? 0x80 : 0);
            case 4: case 5: case 6: case 7: {
                int p = lo & 3;
                int val = 127;
                if (p == 0) val = (joy & JOY_LEFT) ? 0 : (joy & JOY_RIGHT) ? 255 : 127;
                if (p == 1) val = (joy & JOY_UP) ? 0 : (joy & JOY_DOWN) ? 255 : 127;
                return fl | ((cycles - paddleStart) < uint64_t(val * 11) ? 0x80 : 0);
            }
            default: return fl;
        }
    }
    if (lo >= 0x70 && lo < 0x80) { paddleStart = cycles; return floatingBus(); }
    if (lo >= 0x80 && lo < 0x90) { lcSwitch(a, isWrite); return floatingBus(); }
    if (lo >= 0xE0 && lo < 0xF0) return diskIo(lo & 15, isWrite, v);
    if (lo >= 0xF0 && hd.present()) return hdIo(lo & 15, isWrite);
    if (lo >= 0xA0 && lo < 0xB0 && sscOn()) {
        // Slot 2: the ACIA at $C0A8-$C0AB, the DIP switches at $C0A1/$C0A2
        // (9600 baud, communications mode, 8N1).
        if (lo & 8) { if (isWrite) { ssc.write(lo & 3, v); return 0; } return ssc.read(lo & 3); }
        uint8_t b = 0xFF;
        if (!(lo & 2)) b &= 0xEC;
        if (!(lo & 1)) b &= 0x52;
        return b;
    }
    return floatingBus();
}

uint8_t Apple2::memRead(uint16_t a) {
    if (a < 0x0200) return (altzp ? aux : main)[a];
    if (a < 0xC000) {
        bool useAux = ramrd;
        if (store80) {
            if (a >= 0x400 && a < 0x800) useAux = page2;
            else if (hires && a >= 0x2000 && a < 0x4000) useAux = page2;
        }
        return (useAux && isIIe() ? aux : main)[a];
    }
    if (a < 0xC100) return io(a, false, 0);
    const uint8_t* r = sysRom();
    if (a < 0xD000) {
        if (a == 0xCFFF) c8Ssc = false;
        if (!isIIe()) {
            if (a >= 0xC100 && a < 0xC200) return (a & 0xFF) < sizeof PRINTER_ROM ? PRINTER_ROM[a & 0xFF] : 0;
            if (a >= 0xC600 && a < 0xC700) return diskPresent() ? diskRom[a & 0xFF] : floatingBus();
            if (a >= 0xC700 && a < 0xC800 && hd.present()) return hdRom[a & 0xFF];
            if (sscOn() && a >= 0xC200 && a < 0xC300) { c8Ssc = true; return sscRom[0x700 + (a & 0xFF)]; }
            if (sscOn() && c8Ssc && a >= 0xC800) return sscRom[a - 0xC800];
            return floatingBus();
        }
        if (a == 0xCFFF) intc8rom = false;
        if (intcxrom) return r[a - 0xC000];
        if (a < 0xC800) {
            int slot = (a >> 8) & 7;
            if (slot == 3 && !slotc3rom) { intc8rom = true; return r[a - 0xC000]; }
            if (slot == 1) return (a & 0xFF) < sizeof PRINTER_ROM ? PRINTER_ROM[a & 0xFF] : 0;
            if (slot == 6) return diskPresent() ? diskRom[a & 0xFF] : floatingBus();
            if (slot == 7 && hd.present()) return hdRom[a & 0xFF];
            if (slot == 2 && sscOn()) { c8Ssc = true; return sscRom[0x700 + (a & 0xFF)]; }
            return floatingBus();
        }
        if (intc8rom) return r[a - 0xC000];
        if (c8Ssc && sscOn()) return sscRom[a - 0xC800];
        return floatingBus();
    }
    if (lcRead) {
        const uint8_t* m = (altzp && isIIe()) ? aux : main;
        if (a < 0xE000 && !lcBank2) return m[a - 0x1000];      // bank 1 lives at $C000-$CFFF
        return m[a];
    }
    return r[a - 0xC000];
}

void Apple2::memWrite(uint16_t a, uint8_t v) {
    if (a < 0x0200) { (altzp && isIIe() ? aux : main)[a] = v; return; }
    if (a < 0xC000) {
        bool useAux = ramwrt;
        if (store80) {
            if (a >= 0x400 && a < 0x800) useAux = page2;
            else if (hires && a >= 0x2000 && a < 0x4000) useAux = page2;
        }
        (useAux && isIIe() ? aux : main)[a] = v;
        return;
    }
    if (a < 0xC100) { io(a, true, v); return; }
    if (a < 0xD000) { if (a == 0xCFFF) { intc8rom = false; c8Ssc = false; } return; }
    if (lcWrite) {
        uint8_t* m = (altzp && isIIe()) ? aux : main;
        if (a < 0xE000 && !lcBank2) m[a - 0x1000] = v; else m[a] = v;
    }
}

uint8_t Apple2::read(uint16_t a) {
    clock();
    return memRead(a);
}

void Apple2::write(uint16_t a, uint8_t v) {
    clock();
    memWrite(a, v);
}

// ------------------------------------------------------------------ timing

void Apple2::clock() {
    cycles++;
    sampleAcc += speaker ? 1.0f : -1.0f;
    sampleN++;
    samplePos += 1.0;
    const double perSample = double(CLOCK) / SAMPLE_RATE;
    if (samplePos >= perSample) {
        samplePos -= perSample;
        float x = sampleAcc / sampleN * 0.3f;
        sampleAcc = 0; sampleN = 0;
        float y = x - dcIn + 0.995f * dcOut;
        dcIn = x; dcOut = y;
        int s = int(y * 32000.0f);
        if (audioCount < 2048) audioBuf[audioCount++] = (int16_t)std::max(-32768, std::min(32767, s));
    }
    if (motorOffAt >= 0 && int64_t(cycles) >= motorOffAt) { diskAdvance(); motorOn = false; motorOffAt = -1; }
    if (++lineCycle >= CYCLES_PER_LINE) {
        lineCycle = 0;
        if (vline < 192) renderLine(vline);
        if (++vline == 192) frameDone = true;
        if (vline >= LINES) vline = 0;
    }
}

// ------------------------------------------------------------------ video

// NTSC colour: each dot's colour comes from the four dots around it, the way
// a colour TV decodes the Apple's dot pattern.
void Apple2::colourLine(const uint8_t* d, uint32_t* out) {
    if (monochrome) {
        for (int x = 0; x < 560; x++) out[x] = d[x] ? 0xFFFFFFFF : 0xFF000000;
        return;
    }
    for (int x = 0; x < 560; x++) {
        int v = 0;
        for (int k = -1; k <= 2; k++) {
            int xx = x + k;
            if (xx >= 0 && xx < 560 && d[xx]) v |= 1 << (xx & 3);
        }
        out[x] = PALETTE[v];
    }
}

void Apple2::renderLine(int v) {
    uint32_t* out = fb + (BY + v) * W + BX;
    uint8_t dots[560];
    bool text = textMode || (mixed && v >= 160);
    bool dbl = isIIe() && col80 && dhires && !textMode;
    if (text) {
        int row = v >> 3, r = v & 7;
        auto glyph = [&](uint8_t code, uint8_t* dst, int width) {
            uint8_t bits;
            bool lit[7];
            if (!isIIe()) {
                bits = charII[(code & 0x3F) * 8 + r];
                bool inv = code < 0x40 || (code < 0x80 && flashOn);
                for (int i = 0; i < 7; i++) lit[i] = (((bits >> (6 - i)) & 1) != 0) != inv;
            } else {
                int g = code;
                bool flip = false;
                if (!altchar && code >= 0x40 && code < 0x80) { g = code - 0x40; flip = !flashOn; }
                else if (altchar && model == MODEL_IIE && code >= 0x40 && code < 0x60) g = code - 0x40;
                bits = charIIe[g * 8 + r];
                for (int i = 0; i < 7; i++) lit[i] = (((bits >> i) & 1) == 0) != flip;
            }
            for (int i = 0; i < 7; i++)
                for (int k = 0; k < width; k++) dst[i * width + k] = lit[i];
        };
        for (int c = 0; c < 40; c++) {
            uint16_t a = textAddr(row, c);
            if (isIIe() && col80) {
                glyph(aux[a], dots + c * 14, 1);
                glyph(main[a], dots + c * 14 + 7, 1);
            } else glyph(main[a], dots + c * 14, 2);
        }
        for (int x = 0; x < 560; x++) out[x] = dots[x] ? (monochrome ? 0xFFFFFFFF : 0xFFFFFFFF) : 0xFF000000;
        return;
    }
    if (!hires) {
        int row = v >> 3;
        for (int c = 0; c < 40; c++) {
            uint16_t a = textAddr(row, c);
            auto nib = [&](uint8_t b) { return (v & 4) ? (b >> 4) : (b & 15); };
            if (dbl) {
                int an = nib(aux[a]);
                an = ((an >> 1) | (an << 3)) & 15;        // aux colours are rotated by one dot
                for (int k = 0; k < 7; k++) out[c * 14 + k] = PALETTE[an];
                for (int k = 7; k < 14; k++) out[c * 14 + k] = PALETTE[nib(main[a])];
            } else {
                uint32_t col = PALETTE[nib(main[a])];
                for (int k = 0; k < 14; k++) out[c * 14 + k] = col;
            }
        }
        return;
    }
    if (dbl) {
        for (int c = 0; c < 40; c++) {
            uint16_t a = hiresAddr(v, c);
            uint8_t ab = aux[a], mb = main[a];
            for (int i = 0; i < 7; i++) {
                dots[c * 14 + i] = (ab >> i) & 1;
                dots[c * 14 + 7 + i] = (mb >> i) & 1;
            }
        }
    } else {
        uint8_t last = 0;
        for (int c = 0; c < 40; c++) {
            uint8_t b = main[hiresAddr(v, c)];
            uint8_t* d = dots + c * 14;
            for (int i = 0; i < 7; i++) d[2 * i] = d[2 * i + 1] = (b >> i) & 1;
            if (b & 0x80) {                       // half-dot delay: the palette-shifted colours
                for (int i = 13; i > 0; i--) d[i] = d[i - 1];
                d[0] = last;
            }
            last = d[13];
        }
    }
    colourLine(dots, out);
}

// ------------------------------------------------------------------ Disk II

const std::vector<uint8_t>* Apple2::currentTrack() {
    Drive& d = drives[curDrive];
    if (!d.loaded) return nullptr;
    int q = d.halfTrack * 2;
    if (q < 0 || q >= 160) return nullptr;
    int t = d.tmap[q];
    if (t < 0 || t >= (int)d.tracks.size() || d.tracks[t].empty()) return nullptr;
    return &d.tracks[t];
}

void Apple2::diskBit() {
    Drive& d = drives[curDrive];
    const std::vector<uint8_t>* tr = currentTrack();
    if (q7) {
        // Writing: the register's top bit goes onto the disk.
        if (tr && !d.writeProtected) {
            auto& bits = const_cast<std::vector<uint8_t>&>(*tr);
            d.bitPos %= bits.size();
            bits[d.bitPos] = writeReg >> 7;
            d.dirty = true;
        }
        writeReg <<= 1;
        if (tr) d.bitPos = (d.bitPos + 1) % tr->size(); else d.bitPos++;
        return;
    }
    uint8_t b;
    if (tr) {
        d.bitPos %= tr->size();
        b = (*tr)[d.bitPos];
        d.bitPos = (d.bitPos + 1) % tr->size();
    } else {
        noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;
        b = (noise & 7) == 0;                     // no track here: random flux
        d.bitPos++;
    }
    // The sequencer holds a complete byte for two bit times, then carries on
    // with the bits that arrived meanwhile.
    if (latch & 0x80) {
        pendBits = (pendBits << 1) | b;
        if (++holdBits >= 2) { latch = pendBits; pendBits = 0; holdBits = 0; }
    } else {
        latch = (latch << 1) | b;
    }
}

void Apple2::diskAdvance() {
    int bc = drives[curDrive].bitCycles;
    if (!motorOn) { diskCycle = cycles; return; }
    uint64_t n = (cycles - diskCycle) / bc;
    diskCycle += n * bc;
    if (n > 200 && !q7) {
        // Nobody was reading: just move the disk on.
        const std::vector<uint8_t>* tr = currentTrack();
        Drive& d = drives[curDrive];
        if (tr) d.bitPos = (d.bitPos + (n - 64)) % tr->size();
        n = 64;
    }
    while (n--) diskBit();
}

void Apple2::stepHead() {
    Drive& d = drives[curDrive];
    int ht = d.halfTrack;
    int dir = 0;
    if (phases & (1 << ((ht + 1) & 3))) dir++;
    if (phases & (1 << ((ht + 3) & 3))) dir--;
    if (!dir) return;
    const std::vector<uint8_t>* before = currentTrack();
    size_t oldLen = before ? before->size() : 51200;
    d.halfTrack = std::max(0, std::min(79, ht + dir));
    const std::vector<uint8_t>* after = currentTrack();
    if (after && oldLen) d.bitPos = d.bitPos * after->size() / oldLen;
}

uint8_t Apple2::diskIo(int reg, bool isWrite, uint8_t v) {
    diskAdvance();
    switch (reg) {
        case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: {
            int ph = reg >> 1;
            if (reg & 1) phases |= 1 << ph; else phases &= ~(1 << ph);
            if (motorOn) stepHead();
            break;
        }
        case 8:
            if (motorOn && motorOffAt < 0) motorOffAt = cycles + CLOCK;   // the motor runs on for a second
            break;
        case 9: motorOn = true; motorOffAt = -1; break;
        case 10: curDrive = 0; break;
        case 11: curDrive = 1; break;
        case 12: q6 = false; break;
        case 13: q6 = true; break;
        case 14: q7 = false; break;
        case 15: q7 = true; break;
    }
    if (isWrite && q7 && q6) writeReg = v;     // load the byte to write
    if (reg & 1) return floatingBus();
    if (q6 && !q7) return (drives[curDrive].writeProtected ? 0x80 : 0) | (latch & 0x7F);
    return latch;
}

bool Apple2::insertDisk(int dn, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    Drive d;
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
                if (v2 && sz > 39 && c[39]) d.bitCycles = std::max(3, std::min(5, (c[39] + 4) / 8));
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
            for (int q = std::max(0, t * 4 - 1); q <= std::min(159, t * 4 + 1); q++) d.tmap[q] = t;
        }
    } else {
        if (len < 143360) { err = "Not a 140K Apple disk image"; return false; }
        bool prodos = ext == "po";
        if (ext == "dsk") {
            // DOS 3.3 order unless the disk has ProDOS's volume directory where it expects it.
            bool dosVtoc = data[0x11000 + 1] == 17 && data[0x11000 + 3] == 3;
            bool proVol = data[0x400] == 0 && data[0x401] == 0 && (data[0x404] & 0xF0) == 0xF0;
            prodos = proVol && !dosVtoc;
        }
        d.format = prodos ? FMT_PRODOS : FMT_DOS;
        d.tracks.resize(35);
        for (int t = 0; t < 35; t++) {
            nibblizeTrack(data + t * 4096, t, prodos ? PRODOS_ORDER : DOS_ORDER, d.tracks[t]);
            for (int q = std::max(0, t * 4 - 1); q <= std::min(159, t * 4 + 1); q++) d.tmap[q] = t;
        }
    }
    d.loaded = true;
    d.halfTrack = drives[dn].halfTrack;
    drives[dn] = std::move(d);
    return true;
}

std::vector<uint8_t> Apple2::diskImage() {
    Drive& d = drives[0];
    if (!d.loaded || !d.dirty) return {};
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
        // WOZ: the bits go back where they came from, then the CRC is redone.
        bool v2 = d.format == FMT_WOZ2;
        size_t p = 12;
        uint8_t* trks = nullptr;
        while (p + 8 <= out.size()) {
            uint32_t sz = out[p + 4] | (out[p + 5] << 8) | (out[p + 6] << 16) | (uint32_t(out[p + 7]) << 24);
            if (memcmp(out.data() + p, "TRKS", 4) == 0) { trks = out.data() + p + 8; break; }
            p += 8 + sz;
        }
        if (!trks) return {};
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

void Apple2::diskEject() {
    drives[0] = Drive();
    memset(drives[0].tmap, -1, sizeof drives[0].tmap);
}

// ------------------------------------------------------------------ frame

void Apple2::typeStep() {
    if (lastKey >= 0 && keysDown[lastKey] && (isIIe() || keysDown[KEY_REPT])) {
        // //e auto-repeat after half a second, 15 characters a second; the ][+ repeats with REPT.
        if (--repeatTimer <= 0) { pressKey(lastKey); repeatTimer = 4; }
    }
    if (typeQueue.empty() || frameCount < typeAtFrame || (kbd & 0x80)) return;
    if (++typeTimer < 3) return;
    typeTimer = 0;
    kbd = uint8_t(typeQueue[0]) | 0x80;
    typeQueue.erase(0, 1);
}

int Apple2::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    audioCount = 0;
    frameDone = false;
    if (++frameCount % 16 == 0) flashOn = !flashOn;
    uint64_t start = cycles;
    while (!frameDone && cycles - start < 40000) {
        int c = cpu.step();
        if (serial.enabled) ssc.tick(c);
    }
    memcpy(pixels, fb, sizeof fb);
    int n = std::min(audioCount, maxSamples);
    memcpy(audio, audioBuf, n * sizeof(int16_t));
    return n;
}

// ------------------------------------------------------------------ slot 7: ProDOS hard disk

// The card's firmware: the boot and ProDOS block device signatures, a boot
// routine that reads block 0 to $800 (or hands over to the Disk II when it
// has a disk in), and a driver that traps to the emulator through $C0F0.
void Apple2::buildHdRom() {
    static const uint8_t code[] = {
        // $C700: signature bytes at $C701/3/5/7 = $20 $00 $03 $3C
        0xA2, 0x20, 0xA0, 0x00, 0xA2, 0x03, 0xA9, 0x3C,
        // $C708: a floppy in the Disk II? boot that instead
        0xAD, 0xF4, 0xC0,             // LDA $C0F4
        0x10, 0x03,                   // BPL +3
        0x4C, 0x00, 0xC6,             // JMP $C600
        // $C710: read block 0 into $0800 with the driver
        0xA9, 0x01, 0x85, 0x42,       // LDA #1 : STA $42 (READ)
        0xA9, 0x70, 0x85, 0x43,       // LDA #$70 : STA $43 (slot 7, drive 1)
        0xA9, 0x00, 0x85, 0x44,       // LDA #0 : STA $44
        0x85, 0x46, 0x85, 0x47,       // STA $46 : STA $47 (block 0)
        0xA9, 0x08, 0x85, 0x45,       // LDA #8 : STA $45 (buffer $0800)
        0x20, 0x40, 0xC7,             // JSR $C740
        0xB0, 0x05,                   // BCS fail
        0xA2, 0x70,                   // LDX #$70
        0x4C, 0x01, 0x08,             // JMP $0801
        0x4C, 0x00, 0xE0,             // fail: JMP $E000 (BASIC)
    };
    static const uint8_t driver[] = {
        // $C740: the ProDOS driver entry
        0x8D, 0xF0, 0xC0,             // STA $C0F0: do the command in $42-$47
        0xAE, 0xF2, 0xC0,             // LDX $C0F2
        0xAC, 0xF3, 0xC0,             // LDY $C0F3
        0xAD, 0xF1, 0xC0,             // LDA $C0F1 (error code)
        0xC9, 0x01,                   // CMP #1: carry set on an error
        0x60,                         // RTS
    };
    memset(hdRom, 0, sizeof hdRom);
    memcpy(hdRom, code, sizeof code);
    memcpy(hdRom + 0x40, driver, sizeof driver);
    hdRom[0xFC] = 0; hdRom[0xFD] = 0;   // blocks: ask with a status call
    hdRom[0xFE] = 0x0F;                 // status, read, write, format; one volume
    hdRom[0xFF] = 0x40;                 // the driver's entry point
}

uint8_t Apple2::hdIo(int reg, bool isWrite) {
    if (reg == 0 && isWrite) {
        // ProDOS's command block in the zero page: $42 command, $43 unit, $44 buffer, $46 block.
        uint8_t cmd = memRead(0x42), unit = memRead(0x43);
        uint16_t buf = uint16_t(memRead(0x44) | memRead(0x45) << 8), blk = uint16_t(memRead(0x46) | memRead(0x47) << 8);
        uint32_t blocks = std::min<uint32_t>(hd.blocks(), 0xFFFF);
        hdResult[0] = 0; hdResult[1] = 0; hdResult[2] = 0;
        if (unit & 0x80) { hdResult[0] = 0x28; return 0; }   // drive 2: none
        uint8_t b[512];
        switch (cmd) {
            case 0: hdResult[1] = uint8_t(blocks); hdResult[2] = uint8_t(blocks >> 8); break;
            case 1:
                if (blk >= blocks || !hd.readBlock(blk, b)) { hdResult[0] = 0x27; break; }
                for (int i = 0; i < 512; i++) memWrite(uint16_t(buf + i), b[i]);
                break;
            case 2:
                if (blk >= blocks) { hdResult[0] = 0x27; break; }
                for (int i = 0; i < 512; i++) b[i] = memRead(uint16_t(buf + i));
                if (!hd.writeBlock(blk, b)) hdResult[0] = 0x27;
                break;
            case 3: break;                                      // format: nothing to do
            default: hdResult[0] = 0x01; break;
        }
        return 0;
    }
    switch (reg) {
        case 1: return hdResult[0];
        case 2: return hdResult[1];
        case 3: return hdResult[2];
        case 4: return diskPresent() ? 0x80 : 0x00;
        default: return 0;
    }
}

// A ProDOS-order volume: .HDV/.PO as they are, .2MG after its header.
bool Apple2::loadVolume(const uint8_t* data, size_t len) {
    hdHeader = 0; hdHead.clear();
    if (len >= 64 && memcmp(data, "2IMG", 4) == 0) {
        size_t off = size_t(data[0x18] | data[0x19] << 8 | data[0x1A] << 16 | uint32_t(data[0x1B]) << 24);
        size_t n = size_t(data[0x1C] | data[0x1D] << 8 | data[0x1E] << 16 | uint32_t(data[0x1F]) << 24);
        if (off == 0) off = 64;
        if (off > len) return false;
        if (n == 0 || off + n > len) n = len - off;
        hdHeader = off; hdHead.assign(data, data + off);
        data += off; len = n;
    }
    if (!hd.load(data, len)) return false;
    buildHdRom();
    return true;
}

int Apple2::attachHardDiskFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 1;
    std::vector<uint8_t> d;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n > 0) { d.resize(size_t(n)); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
    fclose(f);
    if (d.empty() || !loadVolume(d.data(), d.size())) return 1;
    powerOn();
    return 0;
}

int Apple2::flushHardDiskFile(const std::string& path) {
    if (!hd.dirty) return 0;
    if (hdHeader == 0) return hd.flushFile(path);
    // A .2MG: the blocks sit after the header.
    FILE* f = fopen(path.c_str(), "r+b");
    if (!f) return 1;
    bool ok = true;
    for (size_t c = 0; c < hd.chunkDirty.size(); c++) {
        if (!hd.chunkDirty[c]) continue;
        size_t at = c << 16, n = std::min<size_t>(0x10000, hd.data.size() - at);
        if (fseek(f, long(hdHeader + at), SEEK_SET) != 0 || fwrite(hd.data.data() + at, 1, n, f) != n) { ok = false; break; }
        hd.chunkDirty[c] = 0;
    }
    if (fclose(f) != 0) ok = false;
    if (ok) hd.dirty = false;
    return ok ? 0 : 1;
}

bool Apple2::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    // A ProDOS hard disk volume (bigger than a floppy) goes in the slot 7 card.
    if (ext == "hdv" || ((ext == "po" || ext == "2mg" || ext == "2img") && len > 819264)) {
        if (!loadVolume(data, len)) { err = "That hard disk volume is too small"; return false; }
        powerOn();
        return true;
    }
    if (ext == "dsk" || ext == "do" || ext == "po" || ext == "nib" || ext == "woz") {
        if (!insertDisk(0, data, len, ext, err)) return false;
        if (autoStart) {
            powerOn();
            // The original ][ has no autostart ROM: boot the disk from the monitor.
            if (model == MODEL_II) { typeQueue = "C600G\r"; typeAtFrame = frameCount + 30; }
        }
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

// ------------------------------------------------------------------ save states

std::vector<uint8_t> Apple2::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_APPLE2);
    w.u8(uint8_t(model));
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending);
    w.bytes(main, sizeof main);
    w.bytes(aux, sizeof aux);
    uint32_t sw = 0;
    bool flags[] = {store80, ramrd, ramwrt, intcxrom, altzp, slotc3rom, col80, altchar, intc8rom,
                    lcBank2, lcRead, lcWrite, lcPrewrite, textMode, mixed, page2, hires, dhires, capsLock};
    for (int i = 0; i < 19; i++) if (flags[i]) sw |= 1u << i;
    w.u32(sw);
    w.u8(kbd);
    w.u16(uint16_t(lineCycle)); w.u16(uint16_t(vline));
    w.u8(uint8_t(curDrive)); w.u8(motorOn); w.u8(q6); w.u8(q7); w.u8(phases); w.u8(latch);
    for (auto& d : drives) { w.u8(uint8_t(d.halfTrack)); w.u32(uint32_t(d.bitPos)); }
    return w.v;
}

bool Apple2::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_APPLE2) return false;
    int m = r.u8();
    if (m == MODEL_IIC && !haveIIc) return false;
    model = m;
    cpu.cmos = model == MODEL_IIE_ENH || model == MODEL_IIC;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8();
    r.bytes(main, sizeof main);
    r.bytes(aux, sizeof aux);
    uint32_t sw = r.u32();
    bool* flags[] = {&store80, &ramrd, &ramwrt, &intcxrom, &altzp, &slotc3rom, &col80, &altchar, &intc8rom,
                     &lcBank2, &lcRead, &lcWrite, &lcPrewrite, &textMode, &mixed, &page2, &hires, &dhires, &capsLock};
    for (int i = 0; i < 19; i++) *flags[i] = (sw >> i) & 1;
    kbd = r.u8();
    lineCycle = r.u16(); vline = r.u16();
    curDrive = r.u8() & 1; motorOn = r.u8(); q6 = r.u8(); q7 = r.u8(); phases = r.u8(); latch = r.u8();
    for (auto& d : drives) { d.halfTrack = r.u8(); d.bitPos = r.u32(); }
    motorOffAt = -1;
    diskCycle = cycles;
    memset(keysDown, 0, sizeof keysDown);
    typeQueue.clear();
    cpu.exact = true;
    return r.ok;
}
