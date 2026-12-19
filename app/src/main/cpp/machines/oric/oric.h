// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Tangerine Oric Atmos and Oric-1: 6502 at 1 MHz, 48K RAM + 16K ROM, the ULA's
// 40x28 text and 240x200 HIRES screens with serial attributes, a 6522 VIA and
// an AY-3-8912 (sound, and the keyboard columns through its I/O port).
// Tapes (.TAP) load through the ROM's own sync and read-byte routines.
#pragma once
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/wd177x.h"
#include "../../core/via6522.h"
#include "../../core/ay8912.h"
#include <string>
#include <vector>

class Oric : public Machine, public Bus6502 {
public:
    // roms: Atmos BASIC 1.1 (16K) then Oric-1 BASIC 1.0 (16K).
    Oric(const uint8_t* roms, size_t romLen);

    static constexpr int MODEL_ATMOS = 1, MODEL_ORIC1 = 2;
    static constexpr int W = 256, H = 240;
    static constexpr int CLOCK = 1000000, LINE = 64, LINES = 312, FRAME = LINE * LINES;
    static constexpr int FIRST_LINE = 44;      // first line of the 224-line picture
    void displayArea(int* r) const override { r[0] = 8; r[1] = 8; r[2] = 240; r[3] = 224; }
    // Key codes: row * 8 + column of the keyboard matrix.
    static constexpr int KEY_SPACE = 32, KEY_RETURN = 61, KEY_LSHIFT = 36, KEY_RSHIFT = 60, KEY_CTRL = 20,
                         KEY_FUNCT = 44, KEY_ESC = 13, KEY_DEL = 45,
                         KEY_UP = 35, KEY_LEFT = 37, KEY_DOWN = 38, KEY_RIGHT = 39;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / FRAME; }
    bool hasPrinter() const override { return true; }
    double pixelAspect() const override { return 7.375 / 6.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return !tape.empty(); }
    void tapeRewind() override { tapePos = 0; }
    void tapeEject() override { tape.clear(); tapePos = 0; tapeDirty = false; }
    // Microdisc: a WD1793 at &310, its control at &314, its EPROM at &E000
    // and the 16K of RAM under the BASIC ROM; plugged in when a disk goes in.
    std::vector<uint8_t> diskImage() override { return disks[0].dirty ? disks[0].data : std::vector<uint8_t>(); }
    void diskEject() override { disks[0] = WdDisk(); }
    std::vector<uint8_t> tapeImage() override { return tapeDirty ? tape : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "tap"; }
    bool tapeDirty = false;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint8_t peek(uint16_t a) const { return ram[a]; }
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }

private:
    M6502 cpu;
    Via6522 via;
    AY8912 ay;
    uint8_t romAtmos[0x4000], rom1[0x4000];
    uint8_t ram[0x10000];
    std::vector<uint8_t> mdRom;           // the Microdisc EPROM (8K)
    WdDisk disks[4];
    Wd177x fdc;
    bool microdisc = false;
    uint8_t md314 = 0;
    void mdControl(uint8_t v);
    bool insertDisk(const uint8_t* d, size_t len, std::string& err);
    uint32_t fb[W * H];
    uint32_t colours[8];
    int model = MODEL_ATMOS;
    const uint8_t* rom() const { return model == MODEL_ATMOS ? romAtmos : rom1; }

    uint8_t keys[8] = {};               // pressed columns per row
    void updateKeySense();
    void ayBus();                       // the AY's BC1 / BDIR lines (VIA CA2 / CB2) changed

    // Video
    bool hires = false;                 // the ULA's mode, kept from line to line
    int frames = 0;
    int cyc = 0, lineDone = 0;
    void renderLine(int y);

    // Sound
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    double sampleAcc = 0, dcIn = 0, dcOut = 0;

    // Tape (.TAP bytes as they are on the tape), read through ROM traps
    std::vector<uint8_t> tape;
    size_t tapePos = 0;
    bool tapeTrap();

    // Typing
    std::string typeQueue;
    int typeAtFrame = 0, typeTimer = 0;
    void typeStep();
    void powerOn();
};
