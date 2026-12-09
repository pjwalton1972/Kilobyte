// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Dragon 32 / Dragon 64 and the Tandy Color Computer 2 (same design, NTSC,
// a different keyboard matrix and BASIC ROM layout).
// Dragon 32 / Dragon 64: 6809 at 0.89 MHz, SAM 6883 (memory map, video
// addressing), VDG 6847 (text, semigraphics, eight graphics modes), two 6821
// PIAs (keyboard, joysticks, sound DAC, cassette, VDG mode), 32K or 64K RAM.
// Tapes (.CAS) load through the BASIC ROM's own block and byte routines;
// cartridges (.ROM / .CCC) start through the CART line as on the real machine.
#pragma once
#include "../../core/machine.h"
#include "../../core/m6809.h"
#include "../../core/acia6551.h"
#include "../../core/wd177x.h"
#include <string>
#include <vector>

// Motorola 6821 PIA: two 8-bit ports, CA1/CB1 interrupt inputs, CA2/CB2 lines.
struct Pia6821 {
    uint8_t ora = 0, ddra = 0, cra = 0, orb = 0, ddrb = 0, crb = 0;
    uint8_t inA = 0xFF, inB = 0xFF;
    bool ca1 = true, cb1 = true;
    uint8_t read(int r);
    void write(int r, uint8_t v);
    void setCA1(bool level);
    void setCB1(bool level);
    bool irqA() const { return (cra & 0x80) && (cra & 0x01); }
    bool irqB() const { return (crb & 0x80) && (crb & 0x01); }
    bool irq() const { return irqA() || irqB(); }
    bool ca2() const { return (cra & 0x30) == 0x30 ? (cra & 0x08) != 0 : true; }
    bool cb2() const { return (crb & 0x30) == 0x30 ? (crb & 0x08) != 0 : true; }
    uint8_t outA() const { return uint8_t((ora & ddra) | ~ddra); }
    uint8_t outB() const { return uint8_t((orb & ddrb) | ~ddrb); }
};

class Dragon : public Machine, public Bus6809 {
public:
    // roms: Dragon 32 BASIC (16K), then optionally Dragon 64 ROM 1 and ROM 2 (16K each).
    // With coco = true: the Tandy CoCo 2 (roms: Extended + Color BASIC, 16K).
    Dragon(const uint8_t* roms, size_t romLen, bool coco = false);

    static constexpr int MODEL_32 = 32, MODEL_64 = 64;
    static constexpr int W = 320, H = 240;
    static constexpr int LINE = 57;
    int clockHz() const { return coco ? 894886 : 888625; }
    int lines() const { return coco ? 262 : 312; }
    int frameCycles() const { return LINE * lines(); }
    static constexpr int TOP = 24;                 // first line of the 192-line picture
    void displayArea(int* r) const override { r[0] = 32; r[1] = 24; r[2] = 256; r[3] = 192; }
    // Key codes: row * 8 + column of the keyboard matrix.
    static constexpr int KEY_ENTER = 48, KEY_CLEAR = 49, KEY_BREAK = 50, KEY_SHIFT = 55, KEY_SPACE = 47,
                         KEY_UP = 43, KEY_DOWN = 44, KEY_LEFT = 45, KEY_RIGHT = 46;

    // The Dragon 64's built-in 6551 (&FF04), or a CoCo RS-232 Pak (&FF68) when no cartridge is in.
    bool hasSerialPort() const override { return coco || have64; }
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(clockHz()) / frameCycles(); }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return !tape.empty(); }
    void tapeRewind() override { tapePos = 0; }
    void tapeEject() override { tape.clear(); tapePos = 0; tapeDirty = false; recBits.clear(); recRise = 0; }
    std::vector<uint8_t> tapeImage() override { if (!recMotor) flushRecording(); return tapeDirty ? tape : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "cas"; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // Disks: DragonDOS (WD2797 at &FF40, control at &FF48) or CoCo Disk BASIC
    // (control at &FF40, WD1793 at &FF48), plugged in when a disk goes in.
    std::vector<uint8_t> diskImage() override { return disks[0].dirty ? disks[0].data : std::vector<uint8_t>(); }
    void diskEject() override { disks[0] = WdDisk(); }

    // test access
    uint8_t peek(uint16_t a) const { return ram[a]; }
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }

private:
    bool coco = false;
    M6809 cpu;
    Acia6551 acia;
    std::vector<uint8_t> dosRom;          // DragonDOS / Disk BASIC (8K)
    WdDisk disks[4];
    Wd177x fdc;
    uint8_t dskCtrl = 0;
    bool diskMode = false, nmiLast = false;
    bool dosOn() const { return diskMode && !dosRom.empty() && cart.empty(); }
    void fdcControl(uint8_t v);
    void fdcLines();
    bool insertDisk(const uint8_t* d, size_t len, std::string& err);
    bool aciaHere() const { return serial.enabled && (coco ? cart.empty() : model == MODEL_64); }
    void aciaIrq();
    Pia6821 pia0, pia1;
    uint8_t rom32[0x4000], rom64a[0x4000], rom64b[0x4000];
    bool have64 = false;
    std::vector<uint8_t> cart;
    uint8_t ram[0x10000];
    uint32_t fb[W * H];
    uint32_t palette[12];
    int model = MODEL_32;

    uint16_t sam = 0;                     // the SAM's 16 control bits
    int samV() const { return sam & 7; }
    uint16_t videoBase() const { return uint16_t(((sam >> 3) & 0x7F) << 9); }
    bool allRam() const { return (model == MODEL_64 || coco) && (sam & 0x8000); }
    const uint8_t* basicRom() const;

    uint8_t keys[7] = {};                 // pressed columns per row
    uint8_t joy = 0;
    void updateInputs();

    // Video: rendered a line at a time
    int cyc = 0, lineDone = 0;
    void renderLine(int y);
    void endOfLine(int line);

    // Sound
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    double sampleAcc = 0, dcIn = 0, dcOut = 0;

    // Tape: the bytes of a .CAS file, read through ROM traps
    std::vector<uint8_t> tape;
    size_t tapePos = 0;
    // Saving: the DAC's sine waves while the motor runs (a cycle of 1200 Hz is
    // a 0, of 2400 Hz a 1), turned back into the bytes of a .CAS
    bool tapeDirty = false, recMotor = false;
    uint8_t recLastDac = 0;
    int64_t recRise = 0;
    std::vector<uint8_t> recBits;
    void recordDac();
    void flushRecording();
    int trapLeader = -1, trapBlockIn = -1, trapByteIn = -1;
    void findTraps();
    bool tapeTrap();
    void rts() { cpu.PC = uint16_t((ram[cpu.S] << 8) | ram[uint16_t(cpu.S + 1)]); cpu.S += 2; }

    // Typing and start-up
    std::string typeQueue;
    int typeAtFrame = 0, typeTimer = 0, frames = 0;
    void typeStep();
    void powerOn();
};
