// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sinclair ZX81 with 1K or a 16K RAM pack. Z80 at 3.25 MHz; the picture is
// made the ZX81 way: the processor runs the display file, and the video logic
// (ULA) takes each character it fetches, draws it from the character set and
// hands the processor a NOP instead. Programs load from .P / .81 / .P81 files.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/state.h"
#include "../../core/zxprinter.h"
#include <string>
#include <vector>

class Zx81 : public Machine, public Z80Bus {
public:
    enum Model { MODEL_1K = 1, MODEL_16K = 16 };
    explicit Zx81(const uint8_t* rom, size_t romLen);

    static constexpr int W = 320, H = 240;
    static constexpr int CLOCK = 3250000, LINE_T = 207, LINES = 312;
    // Same key numbering as the Spectrum: half-row * 5 + bit.
    static constexpr int KEY_SHIFT = 0, KEY_NEWLINE = 30, KEY_SPACE = 35, KEY_DOT = 36;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (LINE_T * LINES); }
    bool hasPrinter() const override { return true; }
    ZxPrinter zxPrinter;                  // on port FBh
    void displayArea(int* r) const override { r[0] = 32; r[1] = 24; r[2] = 256; r[3] = 192; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return !program.empty(); }
    void tapeRewind() override {}
    void tapeEject() override { program.clear(); savedP.clear(); saveBuf.clear(); }
    // SAVE: the name and program the ROM sends to tape, as a .P81 (name, then the .P)
    std::vector<uint8_t> tapeImage() override { return savedP; }
    std::string tapeImageExt() const override { return "p81"; }
    std::vector<uint8_t> savedP, saveBuf;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    uint8_t fetchOpcode(uint16_t a) override;

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    uint8_t peek(uint16_t a) { return read(a); }
    void typeForTest(const std::string& s) { typeText(s); }

private:
    static void expandDisplay(std::vector<uint8_t>& p);
    Z80 cpu;
    int model = MODEL_16K;
    uint8_t rom[0x2000];
    uint8_t ram[0x4000];
    int ramMask() const { return model == MODEL_1K ? 0x3FF : 0x3FFF; }
    uint8_t keys[8] = {0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F};

    // video
    uint32_t fb[W * H];
    bool nmiOn = false, vsync = false, frameDone = false;
    int lineCtr = 0, beamLine = 0;
    int32_t hsyncT = 0, nextHsync = LINE_T;
    int32_t frameT = 0;
    void hsync();
    void powerOn();

    // the program to load, LOAD "" being trapped in the ROM
    std::vector<uint8_t> program;
    bool programPending = false;

    // typing (auto-start): key, shift
    std::vector<std::pair<int, bool>> typeQueue;
    int typeState = 0, typeTimer = 0, typeDelay = 0;
    void typeText(const std::string& s);
    void typeStep();
};
