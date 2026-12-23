// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "m20.h"
#include <algorithm>
#include <cstring>

namespace {

// The mapping PROM (U44), for the four ways of fitting out the machine that are
// offered here. Each group of 32: segments 0-7, a byte for each 16K; first data
// then instructions, then the same for segments 8-15. Bit 7 low: ROM, and bits
// 0-2 which socket (0 the boot ROM, 4-6 the expansion ROMs); bit 5 low: memory,
// and bits 4 and 3 the board, 2-0 the block on it.
const char* const PROM[4] = {
    // black and white, 512K
    "C1C9D0D1C5C6C7C8C5C6C7C8C0E0E0E060D8D9E0C2C3C4A0C2C3C4E060646566" "C1C2C3C4C2C3C4E0C5C6C7C8C0E0E0E060E0E0E0646566A0C2C3C4E060646566"
    "C6C7CBCCC6C7CBCCC2C3C9CACDCECFD0D1D2D3D4D5D6D7D8D9DADBDCDDDEDFD8" "C2C3C9CAC6C7CBCCC2C3C9CACDCECFD0D1D2D3D4D5D6D7D8D9DADBDCDDDEDFD8",
    // four colours, 512K
    "C1D0D1D8C5C6C7C9C5C6C7C9C0C8E0E060646566C2C3C4A0C2C3C4E0606465D9" "C1C2C3C4C2C3C4E0C5C6C7C9C0C8E0E060646566646566A0C2C3C4E060646566"
    "C6C7CCCDC6C7CCCDC2C3CACBCECFD0D1D2D3D4D5D6D7D8D9DADBDCDDDEDFD8D9" "C2C3CACBC6C7CCCDC2C3CACBCECFD0D1D2D3D4D5D6D7D8D9DADBDCDDDEDFD8D9",
    // eight colours, 512K
    "C1D0D1D8C5C6C7C9C5C6C7C9C0C8D0D860646566C2C3C4E0C2C3C4E0606465D9" "C1C2C3C4C2C3C4E0C5C6C7C9C0C8D0D860646566646566A0C2C3C4E0606465D9"
    "C6C7CCCDC6C7CCCDC2C3CACBCECFD1D2D3D4D5D6D7D8D9DADBDCDDDEDFD8D9DA" "C2C3CACBC6C7CCCDC2C3CACBCECFD1D2D3D4D5D6D7D8D9DADBDCDDDEDFD8D9DA",
    // black and white, 128K
    "C1E0E0E0C5C6C7C4C5C6C7C4C0E0E0E060646566C2C3C4A0C2C3C4E060646566" "C1C2C3C4C2C3C4E0C5C6C7E0C0E0E0E060646566646566A0C2C3C4E060646566"
    "C6C7E0E0C6C7E0E0C2C3E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0" "C2C3E0E0C6C7E0E0C2C3E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0E0",
};
// port 21h's jumpers: bit 7 black and white, 6 the memory boards, 5 four colours
const uint8_t JUMPERS[4] = { 0xC0, 0x20, 0x00, 0x80 };

int hexDigit(char c) { return c <= '9' ? c - '0' : c - 'A' + 10; }

constexpr int BELL = M20::CLOCK / 20;                // 50 ms

}  // namespace

M20::M20(const uint8_t* r, size_t len) : ram(0x40000), cpu(this) {
    rom.assign(0x2000, 0xFFFF);
    for (size_t i = 0; i < 0x2000 && len >= 2; i++) { size_t k = i * 2 % (len & ~size_t(1)); rom[i] = uint16_t(r[k] << 8 | r[k + 1]); }
    kbUsart.setup(&kbLine);
    rsUsart.setup(&serial);
    fdc.cyclesPerByte = 128;                         // 32 us, for MFM
    fdc.stepCycles = 6 * CLOCK / 1000;
    fdc.settleCycles = 1000;
    fdc.indexCycles = CLOCK / 5;
    fdc.rotatingIds = true;
    buildMap();
    reset();
}

void M20::buildMap() {
    const char* p = PROM[model - 1];
    for (int hi = 0; hi < 2; hi++) for (int code = 0; code < 2; code++) for (int i = 0; i < 32; i++, p += 2) {
        int v = hexDigit(p[0]) << 4 | hexDigit(p[1]);
        map[code][hi * 8 + i / 4][i & 3] = !(v & 0x80) ? (v & 7 ? -1 : -2) : v & 0x20 ? -1 : (v & 0x1F) * 0x2000;
    }
}

void M20::reset() {
    boot = true;
    latch = 0;
    pic = Pic();
    for (auto& p : pit) p = Pit();
    pitAcc = 0; nvi = false;
    ppiMode = 0x9B; ppiC = ppiA = 0; ppiAck = 0;
    fdc.reset();
    head[0] = head[1] = 0; drive = -1;
    selectDrive();
    memset(hdReg, 0, sizeof hdReg);
    hdReg[6] = 0x20; hdStatus = 0x50; hdError = 0; hdPos = 256; hdCmd = 0;
    kbUsart.reset(); rsUsart.reset();
    kbLine = SerialLink(); kbLine.enabled = true;
    shift = ctrl = command = false;
    bell = 0;
    typeQueue.clear(); typeWait = 0;
    cpu.vi = cpu.nvi = false;
    cpu.reset();
}

// ------------------------------------------------------------------ memory

uint16_t M20::zRead(uint32_t a, uint8_t st) {
    if (boot) { uint16_t v = rom[a >> 1 & 0x1FFF]; after(a, st); return v; }
    int32_t b = where(a, st);
    if (a & 0x700000) after(a, st);
    return b >= 0 ? ram[size_t(b) + (a >> 1 & 0x1FFF)] : b == -2 ? rom[a >> 1 & 0x1FFF] : 0xFFFF;
}

void M20::zWrite(uint32_t a, uint16_t v, uint16_t mask, uint8_t st) {
    if (boot) { after(a, st); return; }
    int32_t b = where(a, st);
    if (a & 0x700000) after(a, st);
    if (b < 0) return;
    uint16_t& w = ram[size_t(b) + (a >> 1 & 0x1FFF)];
    w = uint16_t((w & ~mask) | (v & mask));
}

// ------------------------------------------------------------------ ports

uint16_t M20::zIn(uint16_t port, uint8_t st, bool) {
    if (st != IO) return 0xFFFF;
    int r = port >> 1 & 3;
    uint8_t v = 0xFF;
    switch (port >> 4) {
    case 0x00: if (port < 8) v = fdc.read(r); break;
    case 0x02: v = uint8_t(JUMPERS[model - 1] | (disc[0].tracks > 40 ? 0x18 : disc[0].present() && disc[0].sides == 1 ? 0x08 : 0x10) | (latch & 7)); break;
    case 0x06: if (r == 1 && crtcReg >= 14 && crtcReg < 18) v = crtc[crtcReg]; break;
    case 0x08:
        // Port B with a printer that's ready: selected, no fault, not busy
        if (r == 0) v = ppiA;
        else if (r == 1) v = 0xFD;
        else if (r == 2) v = uint8_t(0xF3 | (ppiC & 8));
        break;
    case 0x0A: v = kbUsart.read(r & 1); break;
    case 0x0C: v = rsUsart.read(r & 1); break;
    case 0x12: if (r < 3) v = pit[r].read(); break;
    case 0x14: return uint16_t(0xFE01 | pic.read(r & 1) << 1);
    case 0x1C: if (!hard.empty()) v = hdRead(port >> 1 & 7); break;
    }
    return uint16_t(0xFF00 | v);
}

void M20::zOut(uint16_t port, uint16_t w, uint8_t st, bool word) {
    if (st != IO) return;
    int r = port >> 1 & 3;
    uint8_t v = uint8_t(w);
    if (!word && !(port & 1) && port >> 4 != 0x14) return;
    switch (port >> 4) {
    case 0x00:
        if (port >= 8) break;
        if (r == 0 && v & 0x80 && (v & 0xF0) != 0xD0) fdc.side = v >> 1 & 1;      // the FD1797 picks the side itself
        fdc.write(r, v);
        break;
    case 0x02: latch = v; selectDrive(); break;
    case 0x06: if (r == 0) crtcReg = v & 31; else if (r == 1 && crtcReg < 16) crtc[crtcReg] = v; break;
    case 0x08:
        // (the boot ROM, in segment 4, tries the port with every value)
        if (r == 0) { ppiA = v; if (cpu.pc >> 16 != 4) printer.put(v); ppiC &= uint8_t(~8); ppiAck = 400; }
        else if (r == 3) {
            if (v & 0x80) { ppiMode = v; ppiC = 0; }
            else if (v & 1) ppiC |= uint8_t(1 << (v >> 1 & 7)); else ppiC &= uint8_t(~(1 << (v >> 1 & 7)));
        }
        break;
    case 0x0A: kbUsart.write(r & 1, v); break;
    case 0x0C: rsUsart.write(r & 1, v); break;
    case 0x12: if (r < 3) pit[r].write(v); else if (v >> 6 < 3) pit[v >> 6].control(v); break;
    case 0x14: pic.write(r & 1, uint8_t(w >> 1)); break;
    case 0x18: palette[r] = v & 15; break;
    case 0x1C: if (!hard.empty()) hdWrite(port >> 1 & 7, v); break;
    }
}

uint16_t M20::zAck(uint8_t st) {
    if (st == NVI_ACK) { nvi = false; return 0xFFFF; }
    if (st != VI_ACK) return 0xFFFF;
    int n = pic.take();
    return uint16_t(0xFE00 | (pic.vec | (n < 0 ? 7 : n)) << 1);
}

// ------------------------------------------------------------------ 8259 and 8253

void M20::Pic::write(int a, uint8_t v) {
    if (a == 0) {
        if (v & 0x10) { icw1 = v; imr = isr = irr = 0; step = 1; lowest = 7; autoEnd = rotate = readIsr = poll = false; return; }
        if (v & 0x08) { if (v & 4) poll = true; else if (v & 2) readIsr = v & 1; return; }
        int n = -1;
        if (v & 0x20) {
            if (v & 0x40) n = v & 7;
            else for (int i = 1; i <= 8 && n < 0; i++) if (isr >> ((lowest + i) & 7) & 1) n = (lowest + i) & 7;
            if (n >= 0) isr &= uint8_t(~(1 << n));
        } else if ((v & 0xE0) == 0xC0) n = v & 7;            // set the lowest priority
        if (v & 0x80 && n >= 0) lowest = uint8_t(n);
        return;
    }
    switch (step) {
    case 1: vec = v & 0xF8; step = !(icw1 & 2) ? 2 : icw1 & 1 ? 3 : 0; break;
    case 2: slaves = v; step = icw1 & 1 ? 3 : 0; break;
    case 3: autoEnd = v & 2; step = 0; break;
    default: imr = v;
    }
}

uint8_t M20::Pic::read(int a) {
    if (poll) { poll = false; int n = take(); return n < 0 ? 0 : uint8_t(0x80 | n); }
    return a ? imr : readIsr ? isr : irr;
}

// Edges ask; a request that goes away before it's taken is forgotten.
void M20::Pic::line(int n, bool on) {
    uint8_t bit = uint8_t(1 << n);
    if (on && !(lines & bit)) irr |= bit;
    if (!on) irr &= uint8_t(~bit);
    if (on) lines |= bit; else lines &= uint8_t(~bit);
}

int M20::Pic::pending() const {
    uint8_t want = irr & ~imr;
    if (!want || step) return -1;
    for (int i = 1; i <= 8; i++) {
        int n = (lowest + i) & 7;
        if (isr >> n & 1) return -1;
        if (want >> n & 1) return n;
    }
    return -1;
}

int M20::Pic::take() {
    int n = pending();
    if (n < 0) return n;
    irr &= uint8_t(~(1 << n));
    if (!autoEnd) isr |= uint8_t(1 << n);
    return n;
}

void M20::Pit::control(uint8_t v) {
    if (!(v & 0x30)) { if (!latched) { latch = count; latched = true; } return; }
    rw = v >> 4 & 3; mode = v >> 1 & 7; if (mode > 5) mode &= 3;
    bcd = v & 1;
    high = readHigh = latched = running = false;
    out = mode != 0;
}

void M20::Pit::write(uint8_t v) {
    if (rw == 1) writing = v;
    else if (rw == 2) writing = uint16_t(v << 8);
    else if (!high) { writing = v; high = true; if (mode == 0) running = false; return; }
    else { writing |= uint16_t(v << 8); high = false; }
    reload = writing;
    if (mode == 2 || mode == 3) { if (running) return; }     // a new count waits for the next round
    else if (mode == 0) out = false;
    count = reload;
    running = true;
}

uint8_t M20::Pit::read() {
    uint16_t c = latched ? latch : count;
    if (rw == 1) { latched = false; return uint8_t(c); }
    if (rw == 2) { latched = false; return uint8_t(c >> 8); }
    readHigh = !readHigh;
    if (readHigh) return uint8_t(c);
    latched = false;
    return uint8_t(c >> 8);
}

bool M20::Pit::tick() {
    if (!running) return false;
    bool was = out;
    switch (mode) {
    case 2:
        if (--count == 1) out = false;
        else if (count == 0) { count = reload; out = true; }
        break;
    case 3:                                                  // a square wave counts down in twos, once for each half
        if (count & 1) count = uint16_t(count - (out ? 1 : 3)); else count = uint16_t(count - 2);
        if (count == 0 || count == 0xFFFE) { out = !out; count = reload; }
        break;
    default: if (--count == 0) out = true;
    }
    return out && !was;
}

// ------------------------------------------------------------------ the discs

void M20::selectDrive() {
    int d = latch & 1 ? 0 : latch & 2 ? 1 : -1;
    if (d != drive) {
        if (drive >= 0) head[drive] = fdc.headTrack;
        if (d >= 0) fdc.headTrack = head[d];
        drive = d;
    }
    fdc.drive = d < 0 ? nullptr : &disc[d];
    fdc.fm = latch & 8 ? 1 : 0;
    fdc.cyclesPerByte = latch & 8 ? 256 : 128;
}

bool M20::driveLoad(int d, const uint8_t* data, size_t len, const std::string&, std::string& err) {
    if (!ok(d)) { err = "The M20 has two disc drives"; return false; }
    WdDisk k;
    // Some images leave out the unused half of the first track's sectors.
    std::vector<uint8_t> whole;
    const bool packed = len == 286720 - 2048 || len == 143360 - 2048 || len == 655360 - 2048;
    if (packed) {
        whole.resize(4096);
        for (size_t i = 0; i < 16; i++) std::copy_n(data + i * 128, 128, whole.begin() + long(i * 256));
        whole.insert(whole.end(), data + 2048, data + len);
        data = whole.data(); len = whole.size();
    }
    k.sectors = 16; k.secSize = 256; k.firstSector = 1;
    if (len == 286720) { k.tracks = 35; k.sides = 2; }
    else if (len == 143360) { k.tracks = 35; k.sides = 1; }
    else if (len == 655360) { k.tracks = 80; k.sides = 2; }
    else { err = "Not an M20 disc: 286,720 bytes (320K), 143,360 (160K) or 655,360 (640K)"; return false; }
    k.data.assign(data, data + len);
    // The first track of the first side is single density with 128-byte sectors,
    // each kept in the first half of 256.
    for (int t = 0; t < k.tracks; t++) for (int s = 0; s < k.sides; s++) for (int i = 0; i < 16; i++) {
        bool fm = !t && !s;
        k.secs.push_back({ t, s, i + 1, fm ? 128 : 256, ((long(t) * k.sides + s) * 16 + i) * 256, false, fm ? 1 : 0 });
    }
    disc[d] = k;
    shortTrack[d] = packed;
    return true;
}

std::vector<uint8_t> M20::driveImage(int d) {
    if (!ok(d)) return {};
    const auto& k = disc[d].data;
    if (!shortTrack[d] || k.size() < 4096) return k;
    std::vector<uint8_t> out;
    for (long i = 0; i < 16; i++) out.insert(out.end(), k.begin() + i * 256, k.begin() + i * 256 + 128);
    out.insert(out.end(), k.begin() + 4096, k.end());
    return out;
}

// The WD1000: a sector at a time, through 256 bytes of its own.
long M20::hdSector(bool track) const {
    int head = hdReg[6] & 7, cyl = hdReg[4] | (hdReg[5] & 3) << 8, sec = track ? 0 : hdReg[3];
    if (hdReg[6] & 0x60 && (hdReg[6] & 0x60) != 0x20 ? true : head >= HARD_HEADS || sec >= HARD_SECTORS) return -1;
    long at = ((long(cyl) * HARD_HEADS + head) * HARD_SECTORS + sec) * 256;
    return at + (track ? HARD_SECTORS * 256 : 256) <= long(hard.size()) ? at : -1;
}

uint8_t M20::hdRead(int r) {
    if (r == 0) {
        uint8_t v = hdPos < 256 ? hdBuf[hdPos++] : 0xFF;
        if (hdPos >= 256) hdStatus &= uint8_t(~8);
        return v;
    }
    if (r == 1) return hdError;
    if (r == 7) return uint8_t(hdReg[6] & 0x18 ? hdStatus & ~0x40 : hdStatus);       // there's one drive
    return hdReg[r];
}

void M20::hdWrite(int r, uint8_t v) {
    if (r == 0) {
        if (!hdCmd || !(hdStatus & 8)) return;
        hdBuf[hdPos++ & 255] = v;
        if (hdPos < 256) return;
        long at = hdSector(hdCmd == 5);
        hdStatus = 0x50;
        if (at < 0) { hdStatus |= 1; hdError = 0x10; }
        else if (hdCmd == 5) { std::fill_n(hard.begin() + at, HARD_SECTORS * 256, uint8_t(0)); hardChanged = true; }
        else { std::copy(hdBuf, hdBuf + 256, hard.begin() + at); hardChanged = true; }
        hdCmd = 0;
        return;
    }
    if (r < 7) { hdReg[r] = v; return; }
    hdStatus = 0x50; hdError = 0; hdPos = 256; hdCmd = 0;
    if (hdReg[6] & 0x18) { hdStatus |= 1; hdError = 4; return; }
    switch (v >> 4) {
    case 1: case 7: return;                                  // restore, seek
    case 2: {
        long at = hdSector(false);
        if (at < 0) { hdStatus |= 1; hdError = 0x10; return; }
        std::copy_n(hard.begin() + at, 256, hdBuf);
        hdPos = 0; hdStatus |= 8;
        return;
    }
    case 3: case 5: hdCmd = v >> 4; hdPos = 0; hdStatus |= 8; return;
    default: hdStatus |= 1; hdError = 4;
    }
}

// ------------------------------------------------------------------ the keyboard

// Each key sends its number as it's pressed, moved on by SHIFT, CTRL or COMMAND.
void M20::sendKey(int key) {
    int n = key < 48 ? key : 0xC0 + key - 48;
    int held = int(shift) + int(ctrl) + int(command);
    if (held == 1) n += shift ? 0x30 : ctrl ? 0x60 : 0x90;
    if (kbLine.toMachine.size() < 8) kbLine.toMachine.push_back(uint8_t(n));
}

void M20::setKey(int key, bool down) {
    switch (key) {
    case KEY_SHIFT: shift = down; return;
    case KEY_CTRL: ctrl = down; return;
    case KEY_COMMAND: command = down; return;
    case KEY_RESTART: if (down) reset(); return;
    }
    if (down && key >= 0 && key < KEYS) sendKey(key);
}

void M20::keyboardTick() {
    uint8_t c = kbLine.toHost.front();
    kbLine.toHost.pop_front();
    if (c == 0x03) kbLine.toMachine.push_front(0x3F);        // a British keyboard, in order
    else if (c == 0x80) kbLine.toMachine.push_front(0x80);
    else if (c == 0x0A) bell = BELL;
}

void M20::typeStep() {
    if (typeWait > 0) { typeWait--; return; }
    if (typeQueue.empty()) return;
    char c = typeQueue[0];
    typeQueue.erase(0, 1);
    // what each key gives, plain and with SHIFT, from key 1
    static const char PLAIN[] = "\\abcdefghijklmnopqrstuvwxyz0123456789-^@[;:],./";
    static const char SHIFTED[] = "|ABCDEFGHIJKLMNOPQRSTUVWXYZ_!\"#$%&'()=~`{+*}<>?";
    int key = -1; bool s = false;
    if (c == '\r') key = 49;
    else if (c == ' ') key = 48;
    else if (const char* p = strchr(PLAIN, c)) key = int(p - PLAIN) + 1;
    else if (const char* q = strchr(SHIFTED, c)) { key = int(q - SHIFTED) + 1; s = true; }
    if (key < 0) return;
    bool was = shift;
    shift = s;
    sendKey(key);
    shift = was;
    typeWait = c == '\r' ? 12 : 2;
}

// ------------------------------------------------------------------ running

void M20::tick(int t) {
    fdc.tick(t);
    kbUsart.tick(t);
    rsUsart.tick(t);
    if (!kbLine.toHost.empty()) keyboardTick();
    if (ppiAck > 0 && (ppiAck -= t) <= 0 && ppiC & 0x40) ppiC |= 8;      // the printer has it: ask for more, if wanted
    pitAcc += t * 4;
    while (pitAcc >= 13) {
        pitAcc -= 13;
        pit[0].tick(); pit[1].tick();
        if (pit[2].tick()) nvi = true;
    }
    pic.line(0, fdc.intrq);
    pic.line(3, rsUsart.rxReady());
    pic.line(4, kbUsart.rxReady());
    pic.line(5, rsUsart.txReady());
    pic.line(6, ppiC & 8);
    cpu.vi = pic.pending() >= 0;
    cpu.nvi = nvi;
}

int M20::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    rsUsart.setBitCycles((pit[0].reload ? pit[0].reload : 65536) * 3.25);
    kbUsart.setBitCycles((pit[1].reload ? pit[1].reload : 65536) * 3.25);
    int n = 0;
    while (frameT < FRAME) {
        int t = cpu.step();
        frameT += t;
        tick(t);
        sampleAcc += t * (double(SAMPLE_RATE) / CLOCK);
        if (bell > 0) bell -= t;
        while (sampleAcc >= 1) {
            sampleAcc -= 1;
            tonePhase += 3100.0 / SAMPLE_RATE;
            if (tonePhase >= 1) tonePhase -= 1;
            if (n < maxSamples) audio[n++] = int16_t(bell > 0 ? (tonePhase < 0.5 ? 5000 : -5000) : 0);
        }
    }
    frameT -= FRAME;
    draw(pixels);
    return n;
}

void M20::draw(uint32_t* pixels) const {
    std::fill(pixels, pixels + W * H, 0xFF000000u);
    if (!crtc[1] || !crtc[6]) return;
    const int start = crtc[12] << 8 | crtc[13], lines = (crtc[9] & 31) + 1;
    const int across = std::min<int>(crtc[1], 32), down = std::min(crtc[6] * lines, 256);
    const uint16_t* plane[4];
    for (int i = 0; i < 4; i++) plane[i] = ram.data() + size_t(i) * 0x10000;
    // a colour: bit 0 red, 1 green, 2 blue, 3 bright (which lightens what's off)
    auto colour = [](int c) { uint32_t off = c & 8 ? 0x55 : 0; return 0xFF000000u | (c & 1 ? 0xFFu : off) << 16 | (c & 2 ? 0xFFu : off) << 8 | (c & 4 ? 0xFFu : off); };
    for (int y = 0; y < down; y++) {
        int row = y / lines, ra = y % lines;
        uint32_t* o = pixels + (TOP + y) * W + LEFT;
        for (int c = 0; c < across; c++, o += 16) {
            int ma = start + row * crtc[1] + c;
            size_t at = size_t((ma >> 5 & 15) << 9 | (ra & 15) << 5 | (ma & 31));
            uint16_t a = plane[0][at], b = plane[1][at];
            if (model == MONO || model == BASIC) { for (int x = 0; x < 16; x++) if (a & (0x8000 >> x)) o[x] = 0xFFFFFFFFu; continue; }
            uint16_t r = plane[2][at], i = plane[3][at];
            for (int x = 0; x < 16; x++) {
                int m = 0x8000 >> x;
                int v = model == FOUR_COLOURS ? palette[(a & m ? 2 : 0) | (b & m ? 1 : 0)] : (a & m ? 2 : 0) | (b & m ? 4 : 0) | (r & m ? 1 : 0) | (i & m ? 8 : 0);
                if (v) o[x] = colour(v);
            }
        }
    }
}

// ------------------------------------------------------------------ loading, options and state

bool M20::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "hdd" || len == HARD_LEN) {
        if (len < size_t(HARD_HEADS * HARD_SECTORS * 256) || len > size_t(1024) * HARD_HEADS * HARD_SECTORS * 256) { err = "Not an M20 hard disc (9,123,840 bytes)"; return false; }
        hard.assign(data, data + len);
        hardChanged = false;
        reset();
        return true;
    }
    if (ext != "img" && ext != "dsk" && ext != "ima") { err = "The M20 takes discs (.IMG) and a hard disc (.HDD)"; return false; }
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) reset();
    return true;
}

void M20::setOption(int id, int value) {
    if (id == OPT_MODEL && value >= MONO && value <= BASIC && value != model) {
        model = value;
        buildMap();
        std::fill(ram.begin(), ram.end(), uint16_t(0));
        reset();
    }
}

int M20::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return disc[0].present();
        case OPT_DISK_MODIFIED: return disc[0].dirty;
        case OPT_HD_MODIFIED: return hardChanged;
        case OPT_DRIVE_BUSY: return fdc.busy();
        default: return 0;
    }
}

void M20::io(StateIO& s) {
    s.v(model);
    cpu.io(s);
    std::vector<uint8_t> m(ram.size() * 2);
    if (s.saving) memcpy(m.data(), ram.data(), m.size());
    s.sparse(m.data(), m.size());
    if (!s.saving) memcpy(ram.data(), m.data(), m.size());
    s.v(boot); s.v(pic); s.arr(pit); s.v(pitAcc); s.v(nvi); s.v(ppiMode); s.v(ppiC); s.v(ppiA); s.v(ppiAck); s.v(latch); s.arr(head); s.v(drive);
    s.v(fdc.side); s.v(fdc.headTrack); s.v(fdc.status); s.v(fdc.track); s.v(fdc.sector); s.v(fdc.data); s.v(fdc.intrq);
    s.arr(hdReg); s.v(hdStatus); s.v(hdError); s.arr(hdBuf); s.v(hdPos); s.v(hdCmd);
    for (Usart8251* u : { &kbUsart, &rsUsart }) { Usart8251 c = *u; c.setup(nullptr); s.v(c); if (!s.saving) *u = c; }
    s.deque(kbLine.toHost); s.deque(kbLine.toMachine);
    s.v(crtcReg); s.arr(crtc); s.arr(palette); s.v(frameT); s.v(bell);
}

std::vector<uint8_t> M20::saveState() {
    std::vector<uint8_t> out = {'O', 'M', '2', '0', 1};
    StateIO s(out);
    io(s);
    return out;
}

bool M20::loadState(const uint8_t* data, size_t len) {
    if (len < 5 || memcmp(data, "OM20\x01", 5) != 0) return false;
    StateIO s(data + 5, len - 5);
    int was = model;
    fdc.reset();
    io(s);
    kbUsart.setup(&kbLine);
    rsUsart.setup(&serial);
    bool good = s.ok && model >= MONO && model <= BASIC && frameT >= 0 && frameT < FRAME && hdPos >= 0 && hdPos <= 256 && crtcReg < 32
        && fdc.headTrack >= 0 && fdc.headTrack < 84 && head[0] >= 0 && head[0] < 84 && head[1] >= 0 && head[1] < 84 && drive >= -1 && drive < 2 && pic.lowest < 8 && pitAcc >= 0 && pitAcc < 13;
    if (!good) { model = was; buildMap(); frameT = 0; pitAcc = 0; reset(); return false; }
    if (hdCmd == 0 && !(hdStatus & 8)) hdPos = 256;
    fdc.status &= uint8_t(~3);
    buildMap();
    selectDrive();
    shift = ctrl = command = false;
    typeQueue.clear();
    return true;
}
