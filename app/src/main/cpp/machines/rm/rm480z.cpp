// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "rm480z.h"
#include "rmdisk.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr int LINE_T = 256;                 // 64 us at 4 MHz
constexpr int LINES = 312;
constexpr int FRAME_T = LINE_T * LINES;
constexpr uint32_t TEXT[3] = {0xFF000000, 0xFFC0C0C0, 0xFFFFFFFF};

// The keyboard matrix (row * 8 + bit): unshifted and shifted characters.
const char* const MATRIX_LOW =
    "m,i9kl0o"  "xcw3sd4e"  "vbr5fg6t"  "\0\0[\\]\0\0\0"
    " ny7hj8u"  "\0zq1\0a2\0" "\0\0\0\0\0\0\0\0" "./p-;:^@";
const char* const MATRIX_HIGH =
    "M<I)KL_O"  "XCW#SD$E"  "VBR%FG&T"  "\0\0{|}\0\0\0"
    " NY'HJ(U"  "\0ZQ!\0A\"\0" "\0\0\0\0\0\0\0\0" ">?P=+*~`";
}

// ------------------------------------------------------------------ the MQ2

struct Rm480z::Mq2 : public Z80Bus {
    Z80 cpu;
    Z80Ctc ctc;
    Z80Sio sio;
    Wd177x fdc;
    WdDisk disks[2];
    int imdMode[2] = {-1, -1};
    uint8_t rom[0x2000] = {};
    uint8_t ram[0x800] = {};
    bool waiting = false, eight = false, nmiLine = false;
    uint64_t total = 0;

    Mq2() : cpu(this) {
        ctc.extRate[0] = 0.5;                       // 2 MHz on CLK/TRG0 (CPU at 4 MHz)
        sio.clock = [this](int c) { return c == 1 ? ctc.zcRate(0) : 0.0; };
        fdc.cyclesPerByte = 128;
        fdc.indexCycles = 800000;              // 300 rpm at 4 MHz
    }
    void reset() {
        cpu.reset(); ctc.reset(); sio.reset(); fdc.reset();
        fdc.drive = nullptr;
        waiting = false; total = 0;
        cpu.im = 1;
    }
    uint8_t read(uint16_t a) override {
        if (a < 0x2000) return rom[a];
        if (a >= 0xE000) return ram[a & 0x7FF];
        return 0xFF;
    }
    void write(uint16_t a, uint8_t v) override { if (a >= 0xE000) ram[a & 0x7FF] = v; }
    uint8_t in(uint16_t port) override {
        int p = port & 0xFF;
        if (p < 4) {
            uint8_t v = fdc.read(p);
            // with 8INCH set the index pulse comes from a pin 5.25-inch drives don't use
            if (p == 0 && eight) v &= 0xFD;
            return v;
        }
        if (p == 4) return 0xFF;                    // drives ready
        if (p == 7) {
            // syncs with the FDC: the CPU waits until DRQ or INTRQ
            if (!fdc.intrq && !fdc.drq) waiting = true;
            return 0;
        }
        if (p >= 0xE0 && p <= 0xE3) return ctc.read(p & 3);
        if (p >= 0xE4 && p <= 0xE7) return sio.read((p >> 1) & 1, p & 1);
        return 0xFF;
    }
    void out(uint16_t port, uint8_t v) override {
        int p = port & 0xFF;
        if (p < 4) { fdc.write(p, v); return; }
        if (p == 0x0E) {
            int d = ~v & 0x0F;
            int sel = d == 1 ? 0 : d == 2 ? 1 : -1;
            if (sel >= 0) {
                fdc.drive = &disks[sel];
                fdc.side = (v >> 5) & 1;
                // the IDC firmware steps in 45 and back to see whether a drive has
                // 40 or 80 tracks: a 40-track disc goes in a 40-track drive
                fdc.maxHead = disks[sel].present() && disks[sel].tracks <= 42 ? 42 : 83;
            }
            return;
        }
        if (p == 0x0D) {
            fdc.cyclesPerByte = (v & 2) ? 128 : 256;    // double or single density
            fdc.fm = (v & 2) ? 0 : 1;
            eight = v & 1;
            return;
        }
        if (p >= 0xE0 && p <= 0xE3) { ctc.write(p & 3, v); return; }
        if (p >= 0xE4 && p <= 0xE7) { sio.write((p >> 1) & 1, p & 1, v); return; }
    }
    // Runs for about `cycles` CPU cycles.
    void run(int cycles) {
        int done = 0;
        while (done < cycles) {
            int dt;
            if (waiting) {
                dt = 16;
                if (fdc.drq || fdc.intrq) waiting = false;
            } else if (fdc.intrq && cpu.iff1 && !cpu.eiDelay) {
                // taken before the next instruction: a wait on port 7 that INTRQ ends
                // goes straight to the handler (the read loop's INI must not run again)
                dt = cpu.interrupt(0xFF);
            } else {
                dt = cpu.step();
            }
            ctc.tick(dt); sio.tick(dt); fdc.tick(dt);
            done += dt; total += uint64_t(dt);
        }
    }
    // The 480Z's RTS goes to DCD here; falling (deasserted) it sends an NMI
    // that sets the baud rate back to 9600.
    void rtsIn(bool on) {
        sio.setDcd(1, on);
        if (!on && nmiLine && total > 200000) { waiting = false; cpu.nmi(); }
        nmiLine = on;
    }
};

// ------------------------------------------------------------------ set-up

Rm480z::Rm480z(const uint8_t* rom, size_t romLen) : cpu(this), mq2(std::make_unique<Mq2>()) {
    size_t o = 0;
    auto take = [&](uint8_t* d, size_t n) { if (o < romLen) memcpy(d, rom + o, std::min(n, romLen - o)); o += n; };
    take(rom0, sizeof rom0);
    take(rom1, sizeof rom1);
    take(chargen, sizeof chargen);
    if (romLen >= o + sizeof mq2->rom) {
        take(mq2->rom, sizeof mq2->rom);
        // a missing ROM file comes as zeros
        for (uint8_t v : mq2->rom) if (v != 0x00 && v != 0xFF) { haveMq2 = true; break; }
    }

    ctc.extRate[0] = 0.5;                           // 2 MHz on CLK/TRG0
    sio.clock = [this](int c) { return c == 1 ? ctc.zcRate(0) : 0.0; };
    // channel B: the MQ2 (TxD to its RxD, RTS to its DCD, DTR to its CTS, and back)
    sio.send = [this](int c, uint8_t b) { if (c == 1 && haveMq2) mq2->sio.receive(1, b); };
    sio.lines = [this](int c, bool rts, bool dtr) {
        if (c != 1 || !haveMq2) return;
        mq2->rtsIn(rts);
        mq2->sio.setCts(1, dtr);
    };
    mq2->sio.send = [this](int c, uint8_t b) { if (c == 1) sio.receive(1, b); };
    mq2->sio.lines = [this](int c, bool rts, bool dtr) {
        if (c != 1) return;
        sio.setDcd(1, rts);
        sio.setCts(1, dtr);
    };
    reset();
}

Rm480z::~Rm480z() = default;

void Rm480z::reset() {
    cpu.reset();
    ctc.reset(); sio.reset();
    for (int i = 0; i < 4; i++) bank[i] = i;
    page = 0;
    memset(chars, 0x80, sizeof chars);
    memset(hrg, 0, sizeof hrg);
    hrgMode = 0; hrgPort0 = hrgPort1 = 0;
    hrgOpen = videoInhibit = hrgInhibit = false;
    for (auto& c : hrgPal) c = 0xFF000000;
    eighty = true; altChars = false;
    kbdReset = true; kbdReady = false; kbdCode = 0; scanPos = 0;
    memset(kbdState, 0, sizeof kbdState);
    speaker = false;
    if (haveMq2) mq2->reset();
}

// ------------------------------------------------------------------ memory

const uint8_t* Rm480z::romAt(uint16_t a) const {
    // ROS 2.2 (two 16K ROMs) on pages 0 to 2; page 3 is all RAM
    switch (page) {
        case 0:
            if (a < 0x0800) return &rom0[a];
            if (a < 0x2000) return &rom1[a];
            if (a >= 0x7800 && a < 0x8000) return &rom0[0x3800 + (a - 0x7800)];
            if (a >= 0xE800 && a < 0xF800) return &rom0[0x2800 + (a - 0xE800)];
            return nullptr;
        case 1:
            if (a >= 0xE800 && a < 0xF800) return &rom0[0x2800 + (a - 0xE800)];
            return nullptr;
        case 2:
            if (a >= 0x9800 && a < 0xC000) return &rom1[0x1800 + (a - 0x9800)];
            if (a >= 0xC000 && a < 0xC800) return &rom1[a - 0xC000];
            if (a >= 0xC800 && a < 0xE800) return &rom0[0x0800 + (a - 0xC800)];
            if (a >= 0xE800 && a < 0xF800) return &rom0[0x2800 + (a - 0xE800)];
            return nullptr;
        default: return nullptr;
    }
}

uint8_t Rm480z::read(uint16_t a) {
    if (const uint8_t* r = romAt(a)) return *r;
    return ram[size_t(bank[a >> 14]) * 0x4000 + (a & 0x3FFF)];
}

void Rm480z::write(uint16_t a, uint8_t v) {
    ram[size_t(bank[a >> 14]) * 0x4000 + (a & 0x3FFF)] = v;
}

// ------------------------------------------------------------------ I/O

int Rm480z::hrgIndex() const {
    if (hrgPort0 < 192) return hrgPort1 < 80 ? hrgPort0 * 80 + hrgPort1 : -1;
    if (hrgPort1 >= 64 && hrgPort1 <= 79) return 15360 + (hrgPort0 - 192) * 16 + (hrgPort1 - 64);
    return -1;
}

uint8_t Rm480z::in(uint16_t port) {
    int p = port & 0xFF;
    if (p < 0x18) {
        int col = (port >> 8) & 0x7F;
        return col < 80 ? chars[p][col] : 0;
    }
    if (p >= 0x18 && p <= 0x1D) {
        int t = int(now() % FRAME_T);
        bool hblank = t % LINE_T >= 160, vblank = t / LINE_T >= 240;
        switch (p - 0x18) {
            case 1: {
                uint8_t v = 0;
                if (!hblank) v |= 0x01;
                if (vblank) v |= 0x02;
                if (!kbdReady) v |= 0x04;
                return v;
            }
            case 3: kbdReady = false; return kbdCode;
            default: return 0;
        }
    }
    if (p >= 0x20 && p <= 0x23) return ctc.read(p & 3);
    if (p >= 0x24 && p <= 0x27) return sio.read(p & 1, (p >> 1) & 1);
    if (p >= 0x38 && p <= 0x3B) {
        int t = int(now() % FRAME_T);
        switch (p & 3) {
            case 2: {
                uint8_t v = 0;
                if (t % LINE_T >= 160) v |= 0x01;
                if (t / LINE_T >= 240) v |= 0x02;
                if (!hrgOpen) v |= 0x40;
                return v;
            }
            case 3: { int i = hrgIndex(); return i >= 0 ? hrg[i] : 0; }
            default: return 0;
        }
    }
    return 0xFF;
}

void Rm480z::out(uint16_t port, uint8_t v) {
    int p = port & 0xFF;
    if (p < 0x18) {
        int col = (port >> 8) & 0x7F;
        if (col < 80) chars[p][col] = v;
        return;
    }
    if (p >= 0x18 && p <= 0x1D) {
        switch (p - 0x18) {
            case 0: bank[(port >> 8) & 3] = v & 0x0F; break;
            case 1: page = v & 3; kbdReset = !(v & 0x40); break;
            case 2: speaker = v & 0x20; altChars = v & 0x40; eighty = v & 0x80; break;
            default: break;
        }
        return;
    }
    if (p >= 0x20 && p <= 0x23) { ctc.write(p & 3, v); return; }
    if (p >= 0x24 && p <= 0x27) { sio.write(p & 1, (p >> 1) & 1, v); return; }
    if (p >= 0x38 && p <= 0x3B) {
        switch (p & 3) {
            case 0: hrgPort0 = v; break;
            case 1: hrgPort1 = v; break;
            case 2:
                if (v & 0x80) {
                    // a palette entry: bits 6, 7 and 4 of the inverted value are red, green and blue
                    uint8_t c = uint8_t(255 - hrgPort0);
                    hrgPal[v & 15] = 0xFF000000 | ((c & 0x40) ? 0xFF0000 : 0) | ((c & 0x80) ? 0x00FF00 : 0) | ((c & 0x10) ? 0x0000FF : 0);
                } else {
                    switch ((v >> 4) & 3) {
                        case 0: hrgMode = 4; break;
                        case 1: hrgMode = 1; break;
                        case 3: hrgMode = (v & 8) ? 3 : 2; break;
                        default: hrgMode = 0; break;
                    }
                }
                hrgInhibit = !(v & 0x02);
                videoInhibit = !(v & 0x04);
                hrgOpen = !(v & 0x40);
                break;
            case 3: { int i = hrgIndex(); if (i >= 0) hrg[i] = v; break; }
        }
    }
}

// ------------------------------------------------------------------ interrupts

void Rm480z::serviceInterrupts() {
    if (!cpu.iff1 || cpu.eiDelay) return;
    bool blocked = false;
    int s = sio.requesting(blocked);
    if (s >= 0) { cpu.interrupt(sio.acknowledge(s)); return; }
    if (blocked) return;
    int c = ctc.requesting(blocked);
    if (c >= 0) cpu.interrupt(ctc.acknowledge(c));
}

void Rm480z::reti() {
    if (!sio.reti()) ctc.reti();
}

// ------------------------------------------------------------------ keyboard

void Rm480z::scanStep() {
    // scans one matrix position at 15625 Hz while the firmware is ready for keys
    if (kbdReset || kbdReady) return;
    int row = scanPos >> 3, mask = 1 << (scanPos & 7);
    uint8_t cur = keys[row];
    if (row == 5 && capsOn) cur |= 0x10;
    if ((cur ^ kbdState[row]) & mask) {
        kbdCode = uint8_t(scanPos | ((cur & mask) ? 0 : 0x80));
        kbdReady = true;
        kbdState[row] ^= uint8_t(mask);
        ctc.trigger(2);
    }
    scanPos = (scanPos + 1) & 0x3F;
}

void Rm480z::setKey(int key, bool down) {
    if (key < 0 || key >= 64) return;
    if (key == K_CAPS) { if (down) capsOn = !capsOn; return; }
    if (down) keys[key >> 3] |= uint8_t(1 << (key & 7));
    else keys[key >> 3] &= uint8_t(~(1 << (key & 7)));
}

bool Rm480z::keyFor(char c, int& code, bool& shift) const {
    if (c == '\r' || c == '\n') { code = K_CR; shift = false; return true; }
    if (c == 8) { code = K_DEL; shift = false; return true; }
    if (c == 27) { code = K_ESC; shift = false; return true; }
    if (c >= 'A' && c <= 'Z') c = char(c + 32);       // typed as lower case: ROS shifts with CAPS LOCK
    for (int i = 0; i < 64; i++) {
        if (MATRIX_LOW[i] && MATRIX_LOW[i] == c) { code = i; shift = false; return true; }
        if (MATRIX_HIGH[i] && MATRIX_HIGH[i] == c) { code = i; shift = true; return true; }
    }
    return false;
}

void Rm480z::typeStep() {
    // three frames down, three up
    if (typeKey >= 0) {
        if (++typePhase == 3) { setKey(typeKey, false); if (typeShift) setKey(K_SHIFT, false); }
        if (typePhase >= 6) typeKey = -1;
        return;
    }
    while (!typeQueue.empty()) {
        char c = typeQueue[0];
        typeQueue.erase(0, 1);
        int code; bool sh;
        if (!keyFor(c, code, sh)) continue;
        typeKey = code; typeShift = sh; typePhase = 0;
        if (sh) setKey(K_SHIFT, true);
        setKey(code, true);
        return;
    }
}

// ------------------------------------------------------------------ video

void Rm480z::render() {
    for (int i = 0; i < W * H; i++) fb[i] = TEXT[0];
    if (!hrgOpen && hrgMode) {
        for (int y = 0; y < 192; y++) {
            uint32_t* line = fb + y * W;
            for (int x = 0; x < 80; x++) {
                uint8_t d = hrg[y * 80 + x];
                if (hrgMode == 4) {
                    for (int b = 0; b < 8; b++) if (d & (0x80 >> b)) line[x * 8 + b] = TEXT[2];
                } else if (hrgMode == 1) {
                    for (int b = 0; b < 4; b++, d >>= 2) { uint32_t c = hrgPal[d & 3]; line[x * 8 + b * 2] = line[x * 8 + b * 2 + 1] = c; }
                }
            }
        }
        if (hrgMode == 2 || hrgMode == 3) {
            int pg = hrgMode == 3;
            for (int y = 0; y < 96; y++)
                for (int x = 0; x < 80; x++) {
                    uint8_t d = hrg[(y * 2 + pg) * 80 + x];
                    for (int c = 0; c < 2; c++, d >>= 2) {
                        uint32_t col = hrgPal[((d >> 2) & 0x0C) | (d & 3)];
                        for (int yy = 0; yy < 2; yy++)
                            for (int xx = 0; xx < 4; xx++) fb[(y * 2 + yy) * W + (x * 2 + c) * 4 + xx] = col;
                    }
                }
        }
    }
    if (videoInhibit) return;
    const int cols = eighty ? 80 : 40, pw = eighty ? 1 : 2;
    for (int row = 0; row < 24; row++)
        for (int col = 0; col < cols; col++) {
            int ch = chars[row][col];
            bool rev = false;
            if (ch > 128 && altChars) { ch -= 128; rev = true; }
            for (int r = 0; r < 10; r++) {
                uint8_t bits = chargen[(ch * 16 + r) & 0x1FFF];
                uint32_t* line = fb + (row * 10 + r) * W + col * 8 * pw;
                for (int x = 0; x < 8; x++, bits <<= 1) {
                    bool on = (bits & 0x80) != 0;
                    if (rev) on = !on;
                    if (on) for (int k = 0; k < pw; k++) line[x * pw + k] = TEXT[2];
                }
            }
        }
}

std::string Rm480z::screenText() const {
    std::string s;
    const int cols = eighty ? 80 : 40;
    for (int row = 0; row < 24; row++) {
        std::string l;
        for (int c = 0; c < cols; c++) { uint8_t ch = chars[row][c]; l += (ch >= 32 && ch < 127) ? char(ch) : ' '; }
        while (!l.empty() && l.back() == ' ') l.pop_back();
        s += l + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ running

int Rm480z::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    const double perT = double(SAMPLE_RATE) / CLOCK;
    int n = 0;
    bool vbl = false;
    while (cpu.t < FRAME_T) {
        int32_t t0 = cpu.t;
        cpu.step();
        serviceInterrupts();
        int dt = cpu.t - t0;
        ctc.tick(dt); sio.tick(dt);
        if (haveMq2) mq2->run(dt);
        scanAcc += dt;
        while (scanAcc >= 256) { scanAcc -= 256; scanStep(); }
        if (!vbl && cpu.t >= 240 * LINE_T) { vbl = true; ctc.trigger(3); }   // 50 Hz for the key repeat
        sampleAcc += dt * perT;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            level += ((speaker ? 6000.0 : -6000.0) - level) * 0.5;
            if (n < maxSamples) audio[n++] = int16_t(level);
        }
    }
    cpu.t -= FRAME_T;
    base += FRAME_T;
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ discs

bool Rm480z::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d > 1) { err = "The MQ2 has two drives"; return false; }
    if (!haveMq2) { err = "The MQ2 disc unit's ROM isn't here, so the 480Z has no drives"; return false; }
    WdDisk k;
    int mode;
    if (!rmdisk::load(k, data, len, ext, mode, err)) return false;
    mq2->disks[d] = std::move(k);
    mq2->imdMode[d] = mode;
    return true;
}

std::vector<uint8_t> Rm480z::driveImage(int d) {
    if (d < 0 || d > 1) return {};
    return rmdisk::save(mq2->disks[d], mq2->imdMode[d]);
}

bool Rm480z::driveLoaded(int d) const { return d >= 0 && d < 2 && mq2->disks[d].present(); }
bool Rm480z::driveModified(int d) const { return d >= 0 && d < 2 && mq2->disks[d].dirty; }

void Rm480z::driveEject(int d) {
    if (d < 0 || d > 1) return;
    mq2->disks[d] = WdDisk();
    mq2->imdMode[d] = -1;
}

bool Rm480z::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (!driveLoad(0, data, len, ext, err)) return false;
    if (autoStart) {
        reset();
        typeQueue = "b";                            // ROS: B boots CP/M
    }
    return true;
}

// ------------------------------------------------------------------ options and state

void Rm480z::setOption(int id, int value) { (void)id; (void)value; }

int Rm480z::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return 1;
        case OPT_DISK_LOADED: return mq2->disks[0].present();
        case OPT_DISK_MODIFIED: return mq2->disks[0].dirty;
        case OPT_DRIVE_BUSY: return mq2->fdc.busy();
        case OPT_LEDS: return capsOn ? 2 : 0;
        default: return 0;
    }
}

std::vector<uint8_t> Rm480z::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_RM480Z);
    w.cpu(cpu);
    w.bytes(ram.data(), ram.size());
    for (int i = 0; i < 4; i++) w.u8(uint8_t(bank[i]));
    w.u8(uint8_t(page));
    w.bytes(&chars[0][0], sizeof chars);
    w.bytes(hrg, sizeof hrg);
    w.u8(eighty); w.u8(altChars); w.u8(hrgPort0); w.u8(hrgPort1); w.u8(uint8_t(hrgMode));
    w.u8(hrgOpen); w.u8(videoInhibit); w.u8(hrgInhibit);
    for (auto c : hrgPal) w.u32(c);
    w.u8(kbdReset); w.u8(kbdReady); w.u8(kbdCode); w.u8(scanPos); w.bytes(kbdState, 8); w.u8(capsOn);
    w.u32(uint32_t(base)); w.u32(uint32_t(base >> 32));
    return w.v;
}

bool Rm480z::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1 || r.u8() != MACHINE_RM480Z) return false;
    r.cpu(cpu);
    r.bytes(ram.data(), ram.size());
    for (int i = 0; i < 4; i++) bank[i] = r.u8() & 15;
    page = r.u8() & 3;
    r.bytes(&chars[0][0], sizeof chars);
    r.bytes(hrg, sizeof hrg);
    eighty = r.u8(); altChars = r.u8(); hrgPort0 = r.u8(); hrgPort1 = r.u8(); hrgMode = r.u8();
    hrgOpen = r.u8(); videoInhibit = r.u8(); hrgInhibit = r.u8();
    for (auto& c : hrgPal) c = r.u32();
    kbdReset = r.u8(); kbdReady = r.u8(); kbdCode = r.u8(); scanPos = r.u8(); r.bytes(kbdState, 8); capsOn = r.u8();
    base = r.u32(); base |= uint64_t(r.u32()) << 32;
    return r.ok;
}
