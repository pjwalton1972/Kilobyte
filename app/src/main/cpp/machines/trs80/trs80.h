// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Tandy TRS-80 Model I (Level II BASIC, with the lower-case upgrade) and
// Model III: Z80, 48K RAM, memory-mapped keyboard and 64x16 text screen with
// 2x3 block graphics, cassette port sound, the Model III's 30 Hz clock
// interrupt. Tapes (.CAS) load through the ROM's leader and byte routines;
// .CMD programs go straight into memory.
#pragma once
#include "../../core/machine.h"
#include "../../core/wd177x.h"
#include "../../core/z80.h"
#include <string>
#include <vector>

class Trs80 : public Machine, public Z80Bus {
public:
    // roms: Model I Level II (12K), Model III (14K).
    Trs80(const uint8_t* roms, size_t romLen);

    static constexpr int MODEL_I = 1, MODEL_III = 3;
    static constexpr int W = 544, H = 224;
    void displayArea(int* r) const override { r[0] = 16; r[1] = 16; r[2] = 512; r[3] = 192; }
    // Key codes: row * 8 + bit of the keyboard matrix at &3800.
    static constexpr int KEY_ENTER = 48, KEY_CLEAR = 49, KEY_BREAK = 50, KEY_UP = 51, KEY_DOWN = 52,
                         KEY_LEFT = 53, KEY_RIGHT = 54, KEY_SPACE = 55, KEY_SHIFT = 56, KEY_RSHIFT = 57;

    // The RS-232-C interface (the Model I's add-on board, the Model III's own):
    // a TR1602 UART at &E8-&EB, polled, at the rate the BR1941 is set to.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // Disks: the Model I's Expansion Interface (FD1771 at 37EC, drive select
    // at 37E0, a 40 Hz clock interrupt) or the Model III's controller (FD1793
    // at ports F0-F3, drive select at F4, NMI on INTRQ), fitted when a disk
    // goes in. JV1 and JV3 images.
    std::vector<uint8_t> diskImage() override { return disks[0].dirty ? disks[0].data : std::vector<uint8_t>(); }
    void diskEject() override { disks[0] = WdDisk(); }
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 60.0; }
    double pixelAspect() const override { return 0.5; }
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
    std::vector<uint8_t> tapeImage() override { return tapeDirty ? tape : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "cas"; }
    bool tapeDirty = false;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;

    // test access
    uint8_t peek(uint16_t a) { return read(a); }
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }

private:
    Z80 cpu;
    uint8_t rom1[0x3000], rom3[0x3800];
    uint8_t ram[0x10000];
    WdDisk disks[4];
    Wd177x fdc;
    bool diskMode = false, fdcWait = false, nmiLast = false, nmiPending = false, eiClock = false;
    uint8_t nmiMask = 0;
    int eiClockCount = 0;
    void driveSelect(uint8_t v);
    void fdcLines();
    void fdcWaitForDrq();
    bool insertDisk(const uint8_t* d, size_t len, std::string& err);
    uint32_t fb[W * H];
    int model = MODEL_I;
    int clock() const { return model == MODEL_III ? 2027520 : 1774080; }

    uint8_t keys[8] = {};
    uint8_t portFF = 0;               // cassette output (sound), Model I 32-column mode
    uint8_t portEC = 0;               // Model III: 32-column, alternate characters, motor
    uint8_t rsBaud = 0xEE, rsData = 0;
    bool rsAvail = false;
    double rsRxTime = 0;
    void rsTick(int n);
    uint8_t intMask = 0;              // Model III interrupt mask (&E0)
    bool rtcPending = false;
    bool wide() const { return model == MODEL_III ? (portEC & 0x04) : (portFF & 0x08); }

    void render();

    // Sound: the cassette output level, sampled as the CPU runs
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    double sampleAcc = 0, dcIn = 0, dcOut = 0;
    int level() const;

    // Tape (.CAS bytes) through ROM traps; programs (.CMD) loaded directly
    std::vector<uint8_t> tape;
    size_t tapePos = 0;
    bool tapeTrap();
    void ret();
    std::vector<uint8_t> cmd;
    int cmdAtFrame = -1;
    void loadCmd();

    std::string typeQueue;
    int typeAtFrame = 0, typeTimer = 0, frames = 0;
    void typeStep();
    void powerOn();
};
