// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore 900 (1985): the Unix workstation Commodore had almost finished when
// it bought the Amiga instead. A Z8001 at 6 MHz with a Z8010 memory manager, 1 MB
// of RAM and a hard disc, running Mark Williams' Coherent, and one of two display
// boards: 1024 x 800 dots with a mouse, or 80 x 25 text.
//
// Physical memory: 000000h the boot ROM, 080000h the RAM, 370000h the text
// board's characters, 3E0000h the graphics board's picture. I/O: 0000h and 0080h
// two Z8036s (the keyboard, the clock chip, the printer, the speaker, the 100 Hz
// tick), 0100h a Z8030 with two serial ports, 0200h the keyboard's enable, 0300h
// the text board's two Z8030s, 0400h the display board, 0500h the bell that sends
// both disc controllers to look at their command blocks in memory.
//
// Hardware details follow kdedon's C900_MiSTer documents and Michal Pleban's
// commodore-900-emulator (MIT), read for reference, and Coherent's own drivers;
// the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/stateio.h"
#include "../../core/z8000.h"
#include "../../core/z8036.h"
#include "../../core/z8530.h"
#include <deque>
#include <string>
#include <vector>

// Zilog Z8010: 64 segments, each with a base, a length and what may be done there.
class Z8010 {
public:
    enum : uint8_t { READ_ONLY = 1, SYSTEM = 2, NO_CPU = 4, EXECUTE = 8, NO_DMA = 16, STACK = 32, CHANGED = 64, REFERRED = 128 };
    void reset();
    // The physical address, or false when it isn't allowed (and the trap line goes on).
    bool translate(uint32_t a, bool write, bool normal, uint8_t status, uint32_t& to) {
        uint8_t n = uint8_t(a >> 16 & 0x7F);
        if ((mode & 0xC0) != 0xC0 || (n >> 6) != (mode >> 5 & 1)) { to = a; return true; }
        Segment& s = seg[n & 63];
        if (s.plain) { s.attr |= write ? REFERRED | CHANGED : REFERRED; to = (uint32_t(s.base) << 8) + (a & 0xFFFF); to &= 0xFFFFFF; return true; }
        return check(s, a, write, normal, status, to);
    }
    uint8_t read(uint8_t command);
    void write(uint8_t command, uint8_t v);
    bool trap = false;                                  // a violation or a warning to tell the processor about
    uint32_t instruction = 0;                           // where the one now running was fetched from
    uint8_t id() const { return mode & 7; }
    void io(StateIO& s);

private:
    struct Segment { uint16_t base = 0; uint8_t limit = 0, attr = 0; bool plain = false; } seg[64];
    uint8_t mode = 0x80, sar = 0, dsc = 0, type = 0, vsn = 0, voff = 0, status = 0, isn = 0, ioff = 0;
    bool check(Segment& s, uint32_t a, bool write, bool normal, uint8_t st, uint32_t& to);
    void violation(uint8_t t, uint32_t a, bool write, bool normal, uint8_t st, bool warning);
    uint8_t field(int which) const;
    void field(int which, uint8_t v);
    void step(uint8_t command, bool last);
};

class C900 : public Machine, public Z8000Bus {
public:
    // rom: the boot ROM's 32K; then optionally the text board's character ROM (4K, 16 rows each)
    C900(const uint8_t* rom, size_t len);
    enum Model { GRAPHICS = 1, TEXT = 2 };

    static constexpr int W1 = 1024, H1 = 800, W2 = 720, H2 = 350;
    static constexpr int CLOCK = 6000000, FPS = 60, FRAME = CLOCK / FPS;
    int width() const override { return model == TEXT ? W2 : W1; }
    int height() const override { return model == TEXT ? H2 : H1; }
    double frameRate() const override { return FPS; }
    double pixelAspect() const override { return model == TEXT ? 0.648 : 1.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;

    // Keys: the keyboard's own codes, 1 to 98 (an IBM PC's, and more).
    static constexpr int KEY_LAST = 100;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    void setMouse(int dx, int dy, int buttons) override;
    bool hasMouse() const override { return model == GRAPHICS; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}

    int floppyDrives() const override { return 2; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override { return ok(d) ? floppy[d] : std::vector<uint8_t>(); }
    bool driveLoaded(int d) const override { return ok(d) && !floppy[d].empty(); }
    bool driveModified(int d) const override { return ok(d) && changed[d]; }
    void driveEject(int d) override { if (ok(d)) { floppy[d].clear(); changed[d] = false; } }
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }
    std::vector<uint8_t> takeHardDisk() override { hardChanged = false; return hard; }
    void removeHardDisk() override { hard.clear(); hardChanged = false; reset(); }

    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    static constexpr size_t FLOPPY = 2392 * 512;        // two sides of 80 tracks in four zones
    static constexpr size_t HARD_LEN = 612 * 4 * 17 * 512;

    uint16_t zRead(uint32_t a, uint8_t st) override;
    void zWrite(uint32_t a, uint16_t v, uint16_t mask, uint8_t st) override;
    uint16_t zIn(uint16_t port, uint8_t st, bool word) override;
    void zOut(uint16_t port, uint16_t v, uint8_t st, bool word) override;
    uint16_t zAck(uint8_t st) override;

    // test access
    Z8001& cpuForTest() { return cpu; }
    std::string textForTest() const;
    void typeForTest(const std::string& s) { typeQueue += s; }
    bool typing() const { return !typeQueue.empty() || !keys.empty(); }

private:
    int model = GRAPHICS;
    std::vector<uint16_t> rom, ram, picture;            // the picture, or 2048 characters with their attributes
    std::vector<uint8_t> glyphs;                        // 16 rows each
    Z8001 cpu;
    Z8010 mmu;

    uint16_t physRead(uint32_t a) const;
    void physWrite(uint32_t a, uint16_t v, uint16_t mask);
    uint8_t physByte(uint32_t a) const { uint16_t w = physRead(a); return uint8_t(a & 1 ? w : w >> 8); }
    void physByte(uint32_t a, uint8_t v) { physWrite(a, uint16_t(v * 0x101), a & 1 ? 0xFF : 0xFF00); }

    Z8036 cio1, cio2;
    Z8530 scc[3];                                       // on the main board, and two on the text board
    uint8_t sccRead(int n, int reg);
    void sccWrite(int n, int reg, uint8_t v);
    int cio2Acc = 0;

    // the keyboard: codes on their way, and the one waiting to be read
    std::deque<uint8_t> keys;
    bool down[KEY_LAST + 1] = {};
    bool kbEnabled = false, kbReady = false;
    int kbWait = 0;
    void keyboardTick(int t);

    // the clock chip, an MSM58321
    uint8_t rtcReg = 0, rtcLast = 0;
    int64_t rtcOffset = 0;                              // seconds from the device's clock
    uint8_t rtcRead(int r) const;
    void rtcWrite(int r, uint8_t v);
    void portsChanged();

    bool strobe = true;
    int ackT = 0;                                       // the printer's acknowledgement

    // discs
    static bool ok(int d) { return d == 0 || d == 1; }
    std::vector<uint8_t> floppy[2], hard;
    bool changed[2] = {}, hardChanged = false;
    uint32_t block = 0x80000;                           // where the hard disc's commands are
    int hardWait = 0, floppyWait = 0;
    bool discIrq = false;
    void discCommand(uint32_t at, bool isFloppy);

    // the display boards
    uint8_t crtcReg = 0, crtc[18] = {}, textOn = 0, control = 0;
    uint16_t mouseX = 0, mouseY = 0;
    uint8_t mouseButtons = 0;
    int moreX = 0, moreY = 0;
    void draw(uint32_t* pixels) const;

    int stepping = 0;                                   // single step: instructions until the interrupt
    int frameT = 0, frames = 0;
    double sampleAcc = 0, dcIn = 0, dcOut = 0;
    void tick(int t);
    std::string typeQueue;
    int typeWait = 0;
    void typeStep();
    void io(StateIO& s);
};
