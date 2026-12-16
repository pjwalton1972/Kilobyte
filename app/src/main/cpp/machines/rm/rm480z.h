// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Research Machines LINK 480Z (1981; Mk2 with ROS 2.2): a Z80 at 4 MHz with
// 256K of RAM seen through four 16K windows, ROS and BASIC in ROM on one of
// four memory pages, 80 or 40 x 24 text from video memory reached through
// I/O ports, the high-resolution graphics (640 x 192 mono, 320 x 192 in 4
// colours, 160 x 96 in 16), a matrix keyboard that interrupts through the
// CTC, a speaker, and a Z80 SIO whose channel B goes to an MQ2 dual floppy
// drive: a Z80 computer of its own with an FD1793, which sends the disc
// software to the 480Z when it boots.
//
// Hardware details follow MAME's rm480z and rm_mq2 drivers (Robin Sergeant;
// BSD-3-Clause), read for reference.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/z80peri.h"
#include "../../core/wd177x.h"
#include <memory>
#include <string>
#include <vector>

class Rm480z : public Machine, public Z80Bus {
public:
    // rom: ROS 2.2's two 16K ROMs, the 8K character generator, then the
    // MQ2's 8K ROM (IDC 3.1; without it there are no discs).
    Rm480z(const uint8_t* rom, size_t romLen);
    ~Rm480z() override;

    static constexpr int W = 640, H = 240;
    static constexpr int CLOCK = 4000000;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    double pixelAspect() const override { return 0.5; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: the matrix position, row * 8 + bit (see the table in rm480z.cpp).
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
    bool driveLoaded(int d) const override;
    bool driveModified(int d) const override;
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
    void reti() override;

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string screenText() const;
    bool hasDiscUnit() const { return haveMq2; }

    enum : int { K_SHIFT = 24, K_REPEAT = 25, K_LF = 29, K_DEL = 30, K_CR = 31, K_SPACE = 32,
                 K_CTRL = 40, K_CAPS = 44, K_ESC = 47,
                 K_F3 = 48, K_DOWN = 49, K_RIGHT = 50, K_UP = 51, K_F4 = 52, K_LEFT = 53, K_F2 = 54, K_F1 = 55 };

private:
    Z80 cpu;
    uint8_t rom0[0x4000] = {}, rom1[0x4000] = {}, chargen[0x2000] = {};
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x40000);
    int bank[4] = {0, 1, 2, 3};
    int page = 0;
    const uint8_t* romAt(uint16_t a) const;

    uint8_t chars[24][80] = {};
    bool eighty = true, altChars = false;
    uint8_t hrg[16384] = {};
    uint8_t hrgPort0 = 0, hrgPort1 = 0;
    int hrgMode = 0;                 // 0 none, 1 high, 2 medium page 0, 3 medium page 1, 4 extra high
    bool hrgOpen = false, videoInhibit = false, hrgInhibit = false;
    uint32_t hrgPal[16] = {};
    uint32_t fb[W * H];
    void render();
    int hrgIndex() const;

    Z80Ctc ctc;
    Z80Sio sio;
    void serviceInterrupts();

    // keyboard
    bool kbdReset = true, kbdReady = false;
    uint8_t kbdCode = 0, scanPos = 0;
    uint8_t kbdState[8] = {}, keys[8] = {};
    bool capsOn = false;
    int scanAcc = 0;
    void scanStep();

    bool speaker = false;
    double sampleAcc = 0, level = 0;
    uint64_t base = 0;
    uint64_t now() const { return base + uint64_t(cpu.t); }

    // typing (tests and auto-boot)
    std::string typeQueue;
    int typePhase = 0, typeKey = -1;
    bool typeShift = false;
    bool keyFor(char c, int& code, bool& shift) const;
    void typeStep();

    // the MQ2 disc unit
    struct Mq2;
    std::unique_ptr<Mq2> mq2;
    bool haveMq2 = false;
};
