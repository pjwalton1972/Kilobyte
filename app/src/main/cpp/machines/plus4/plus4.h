// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore 16 and Plus/4 (PAL): 7501/8501 CPU (a 6502 with an I/O port at
// $00/$01), the TED (video with 121 colours, two-voice sound, three timers,
// keyboard latch, single/double clock), 16K (C16) or 64K (Plus/4) RAM, BASIC
// 3.5 and the KERNAL, plus the Plus/4's 3-plus-1 ROMs in bank 1. Programs
// (.PRG, .T64) are put straight into memory; .D64 disks load through a
// KERNAL LOAD trap (a "virtual" drive 8).
#pragma once
#include "../../core/cbmprinter.h"
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include <string>
#include <vector>

#include "../../core/acia6551.h"

class Plus4 : public Machine, public Bus6502 {
public:
    // The Plus/4's built-in 6551 (at $FD00) goes to the WiFi modem; the C16 has none.
    bool hasSerialPort() const override { return model == MODEL_PLUS4; }
    bool hasPrinter() const override { return true; }
    enum { MODEL_C16 = 16, MODEL_PLUS4 = 4 };
    // roms: BASIC (16K), KERNAL (16K), 3-plus-1 low (16K), 3-plus-1 high (16K)
    Plus4(const uint8_t* roms, size_t romLen);

    static constexpr int W = 384, H = 272;
    static constexpr int SINGLE = 886724;                 // TED single clock (PAL)
    static constexpr int LINES = 312, LINE_SINGLE = 57;
    void displayArea(int* r) const override { r[0] = 32; r[1] = 36; r[2] = 320; r[3] = 200; }

    // Keys: column * 8 + row of the matrix (column = $FD30 bit, row = $FF08 bit).
    static constexpr int KEY_RETURN = 1, KEY_SHIFT = 15, KEY_SPACE = 60, KEY_RESET = 0x80;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(SINGLE) / (LINES * LINE_SINGLE); }
    double pixelAspect() const override { return 0.9375; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override { vfiles.clear(); tapeDirty = false; }
    std::vector<uint8_t> tapeImage() override;
    std::string tapeImageExt() const override { return "t64"; }
    std::vector<uint8_t> diskImage() override { return d64; }
    bool d64Dirty = false;
    void diskEject() override { d64.clear(); }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    uint8_t peek(uint16_t a) { return ramAt(a); }

private:
    M6502 cpu;
    CbmPrinter prn;                       // the printer as device 4 (see cbmprinter.h)
    int model = MODEL_PLUS4;
    uint8_t basic[0x4000], kernal[0x4000], tpoLo[0x4000], tpoHi[0x4000];
    uint8_t ram[0x10000];
    uint8_t& ramAt(uint16_t a) { return ram[model == MODEL_C16 ? (a & 0x3FFF) : a]; }
    uint32_t fb[W * H];
    uint32_t palette[128];
    int frames = 0;

    // ---- memory configuration
    bool romOn = true;
    uint8_t romBank = 0;                  // $FDD0+n: bits 0-1 low ROM, 2-3 high ROM
    uint8_t portDdr = 0, portOut = 0;     // CPU I/O port

    // ---- TED
    uint8_t ted[0x40] = {};
    uint16_t timer[3] = {0, 0, 0}, timerLatch = 0;
    bool timerRun[3] = {false, false, false};
    uint8_t irqFlags = 0;
    int line = 0;
    int lineCycle = 0, lineBudget = 109;
    int timerAcc = 0;
    void tedWrite(int r, uint8_t v);
    uint8_t tedRead(int r);
    void tickTimers(int singles);
    void updateIrq() { cpu.irqLine = (irqFlags & ted[0x0A] & 0x5E) != 0 || acia.irq(); }
    Acia6551 acia;
    bool aciaOn() const { return model == MODEL_PLUS4 && serial.enabled; }
    void renderLine(int ln);
    uint32_t colour(uint8_t c) const { return palette[c & 0x7F]; }
    int blink = 0;

    // ---- keyboard / joystick
    bool keys[64] = {};
    uint8_t kbdCol = 0xFF, kbdLatch = 0xFF, joy = 0;

    // ---- sound
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    double sampleAcc = 0, dcIn = 0, dcOut = 0;
    double phase[2] = {0, 0};
    uint8_t lfsr = 0xFF;
    void sample();

    // ---- loading
    std::vector<uint8_t> d64;
    struct VFile { std::string name; std::vector<uint8_t> data; };
    std::vector<VFile> vfiles;            // .PRG / .T64 contents (and what's SAVEd to tape)
    bool tapeDirty = false;
    std::vector<uint8_t> injectPrg;
    int injectAt = 0;
    bool trapLoad();
    bool trapSave();
    std::string typeQueue;
    void typeStep();
    bool resetHeld = false;
};
