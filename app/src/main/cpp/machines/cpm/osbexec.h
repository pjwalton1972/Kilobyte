// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Osborne Executive (1982): the Osborne 1's successor. A Z80 at 4 MHz with
// 128K of RAM in two 64K banks (the top 4K common), an 8K boot ROM that
// loads the character set into 4K of font RAM, an 80 x 24 screen from an 8K
// video RAM (characters and attributes: highlight, underline, blink, the
// alternate font and inverse), the Osborne keyboard matrix read through the
// port address, an MB8877 with two single-sided drives (Osborne single and
// double density), two 6821 PIAs, a Z80 SIO, an 8253 and a frame counter.
//
// Hardware details follow MAME's osbexec driver (Wilbert Pol;
// BSD-3-Clause), read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/z80peri.h"
#include "../../core/wd177x.h"
#include "../../core/pia6821.h"
#include <string>
#include <vector>

class OsborneExec : public Machine, public Z80Bus {
public:
    // rom: the 8K boot ROM.
    OsborneExec(const uint8_t* rom, size_t romLen);

    static constexpr int W = 640, H = 240;
    static constexpr int CLOCK = 3993600;          // 23.9616 MHz / 6
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (256 * 260); }
    bool hasPrinter() const override { return true; }
    double pixelAspect() const override { return 0.5; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: the Osborne 1's codes (row * 8 + bit), KEY_ALPHA_LOCK toggles.
    enum : int { KEY_CTRL = 2, KEY_SHIFT = 4, KEY_ALPHA_LOCK = 59 };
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
    void reti() override { sio.reti(); }

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string screenText() const;

private:
    Z80 cpu;
    uint8_t rom[0x2000] = {};
    uint8_t ram[0x22000] = {};          // two 64K banks, then the 8K "ROM RAM" at 2000h while the ROM is in
    uint8_t vram[0x2000] = {};          // characters, then attributes
    uint8_t font[0x1000] = {};
    uint32_t fb[W * H];

    Pia6821 pia0, pia1;
    Z80Sio sio;
    uint8_t porta = 0xC0, portb = 0;    // PIA 0's outputs as the hardware sees them
    uint8_t tempAttr = 0;
    uint8_t rtc = 0;                    // counts frames
    int line = 0;
    int32_t lineT = 0;
    bool romIn() const { return porta & 0x80; }
    bool vramIn() const { return porta & 0x40; }
    uint32_t bankBase() const { return (porta & 1) ? 0x10000 : 0; }
    void pia0Changed();
    void render();

    // floppy
    Wd177x fdc;
    WdDisk disks[2];
    int imdMode[2] = {-1, -1};
    int selected = -1;

    double sampleAcc = 0, level = 0;

    // keyboard (active-low rows, the Osborne 1's numbering)
    uint8_t rows[8];
    bool lock = true;
    std::string typeQueue;
    int typeWait = 0, typeHeld = -1, typeShift = 0;   // typeShift: the modifier held (SHIFT or CTRL), 0 none
    void typeStep();
};
