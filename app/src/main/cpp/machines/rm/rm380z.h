// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Research Machines 380Z (1977): a Z80 at 4 MHz (one wait state on every
// memory cycle) with 56K of RAM, the COS monitor in ROM at E000h (mirrored at
// 0000h until the program switches it out), the VDU-80 board (80 or 40 x 24
// text in 8 x 10 cells, with underline, dim and reverse attributes, hardware
// scrolling and 128 redefinable characters), an ASCII keyboard read through
// a latch, a speaker, and the FDS/MDS disc system: an FD1771 single-density
// controller with two 5.25-inch (MDS) or 8-inch (FDS) drives.
//
// Hardware details follow MAME's rm380z driver (Wilbert Pol, Gabriele
// D'Antona, Robin Sergeant; BSD-3-Clause), read for reference.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/wd177x.h"
#include <string>
#include <vector>

class Rm380z : public Machine, public Z80Bus {
public:
    // rom: COS 4.0 (4K at E000h), its extension (1K at F600h), the 512 bytes
    // at 1C00h and the VDU-80 character generator (2K), one after the other.
    // A COS ROM for 8-inch drives (/F) is told from its sign-on.
    Rm380z(const uint8_t* rom, size_t romLen);

    static constexpr int W = 640, H = 240;
    static constexpr int CLOCK = 4000000;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    double pixelAspect() const override { return 0.5; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: ASCII (letters as capitals; SHIFT, CTRL and CAPS LOCK are applied
    // here) or the KEY_ codes below.
    enum : int {
        KEY_SHIFT = 0x100, KEY_CTRL, KEY_CAPS,
        KEY_UP = 0x110, KEY_DOWN, KEY_RIGHT, KEY_LEFT,
    };
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }
    int floppyDrives() const override { return 2; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override;
    bool driveLoaded(int d) const override { return d >= 0 && d < 2 && disks[d].present(); }
    bool driveModified(int d) const override { return d >= 0 && d < 2 && disks[d].dirty; }
    void driveEject(int d) override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Z80Bus
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string screenText() const;

private:
    Z80 cpu;
    uint8_t cos[0x1000] = {}, cosExt[0x400] = {}, rom1c[0x200] = {}, chargen[0x800] = {};
    uint8_t ram[0xE000] = {};        // 56K
    uint8_t ramFA[0x100] = {}, ramFC[0x400] = {};
    uint8_t chars[24][80] = {}, attrs[24][80] = {};
    uint8_t udc[2048] = {};          // characters 80h-FFh
    uint32_t fb[W * H];

    uint8_t port0 = 0, kbd = 0, port1 = 0, fbfd = 0, fbfe = 0, scroll = 0;
    uint8_t charRow = 0, charSel = 0;
    bool eighty = true;
    int nmiCount = 0;
    uint64_t base = 0;
    uint64_t now() const { return base + uint64_t(cpu.t); }

    bool portsHigh() const { return port0 & 0x80; }
    uint8_t portRead(int off);
    void portWrite(int off, uint8_t v);
    bool rowCol(int off, int& row, int& col) const;
    uint8_t vramRead(int off);
    void vramWrite(int off, uint8_t v);
    void render();

    // floppy
    Wd177x fdc;
    WdDisk disks[2];
    int imdMode[2] = {-1, -1};
    int selected = -1;

    // speaker
    bool speaker = false;
    double sampleAcc = 0, level = 0;

    // keyboard
    bool shift = false, ctrl = false, caps = true;
    std::string typeQueue;
    int typeWait = 0;
    void keyIn(uint8_t c);
    void typeStep();
};
