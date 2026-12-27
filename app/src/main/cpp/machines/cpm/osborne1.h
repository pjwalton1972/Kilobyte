// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Osborne 1 (1981): the first mass-market portable. A Z80 at 4 MHz with 64K
// of RAM; the boot ROM and the peripherals sit in a second bank at
// 0000h-3FFFh that the ROM, interrupts and the I/O ports switch in and out.
// A 52 x 24 window on a 128 x 32 character screen in the top 4K of RAM
// (scrolled by the video PIA), with a ninth "highlight" bit per character in
// a separate 4K bank; the keyboard matrix read through the address bus; an
// MB8877 with two single-sided 5.25-inch drives (single density 10 x 256, or
// double density 5 x 1024 with the upgrade); a beeper gated by the video
// timing; a 6850 serial port, with a printer on it; and an IEEE-488 PIA (not
// connected here).
//
// Hardware details follow MAME's osborne1 driver (Wilbert Pol, Vas Crabb;
// BSD-3-Clause), read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/wd177x.h"
#include "../../core/pia6821.h"
#include <string>
#include <vector>

class Osborne1 : public Machine, public Z80Bus {
public:
    // rom: the 4K boot ROM, then the 2K character generator.
    Osborne1(const uint8_t* rom, size_t romLen);

    static constexpr int W = 416, H = 240;
    static constexpr int CLOCK = 3993600;          // 15.9744 MHz / 4
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (256 * 260); }
    double pixelAspect() const override { return 0.77; }
    bool hasPrinter() const override { return true; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: row * 8 + bit of the keyboard matrix (MAME's ROW0-ROW7 order),
    // or KEY_RESET (the reset button above the keyboard).
    static constexpr int key(int row, int bit) { return row * 8 + bit; }
    enum : int {
        KEY_RETURN = 5, KEY_SHIFT = 4, KEY_CTRL = 2, KEY_TAB = 1, KEY_ESC = 0,
        KEY_LEFT = 17, KEY_UP = 16, KEY_SPACE = 19, KEY_DOWN = 49, KEY_RIGHT = 48,
        KEY_ALPHA_LOCK = 59, KEY_RESET = 64,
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
    uint8_t fetchOpcode(uint16_t a) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string screenText() const;
    bool alphaLock() const { return lock; }

private:
    Z80 cpu;
    uint8_t rom[0x1000] = {}, chargen[0x800] = {};
    uint8_t ram[0x10000] = {};
    uint8_t attr[0x1000] = {};
    uint32_t fb[W * H];

    // banking flip-flops (MAME's names)
    bool romMode = true, ub4a = true, ub6a = true, attrView = false;
    bool nmiLine = false;
    uint8_t scrollY = 0;
    int line = 0;                       // the scanline the CPU is on
    int32_t lineT = 0;

    Pia6821 pia0, pia1;                 // IEEE-488 and video
    uint8_t aciaCtrl = 0;

    uint8_t periphRead(int off);
    void periphWrite(int off, uint8_t v);
    void portsChanged();
    bool irqLine() const { return pia0.irqA() || pia1.irqA(); }
    uint8_t irqVector() const { return pia0.irqA() ? 0xF0 : pia1.irqA() ? 0xF8 : 0xFE; }
    void irqAck();
    void render();

    // floppy
    Wd177x fdc;
    WdDisk disks[2];
    int imdMode[2] = {-1, -1};
    int selected = -1;

    // beeper: PB5 of the video PIA, gated by the character row timing
    double sampleAcc = 0, level = 0;

    // keyboard (active-low rows)
    uint8_t rows[8];
    bool resetKey = false, lock = true;
    std::string typeQueue;
    int typeWait = 0, typeHeld = -1, typeShift = 0;
    void typeStep();
};
