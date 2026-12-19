// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn Electron: 6502 at 2 MHz (RAM at 1 MHz, and held off while the ULA
// fetches the picture in modes 0-3), 32K RAM, the ULA with screen modes 0-6,
// a 16-entry palette, one square-wave sound channel, the cassette interface
// (UEF tapes) and the keyboard read through paged ROM 8. BASIC is ROM 10/11;
// a cartridge (.rom) goes in slots 0 and 1, as on the Plus 1, whose printer
// and joystick ports are fitted when its ROM is there.
#pragma once
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/uef.h"
#include "../../core/wd177x.h"
#include <string>
#include <vector>

class Electron : public Machine, public Bus6502 {
public:
    // roms: OS 1.00 (16K), BASIC 2 (16K)
    Electron(const uint8_t* roms, size_t romLen);

    static constexpr int W = 768, H = 272;
    static constexpr int CLOCK = 2000000;
    static constexpr int LINE = 128, LINES = 312, FRAME = LINE * LINES;
    void displayArea(int* r) const override { r[0] = 64; r[1] = 8; r[2] = 640; r[3] = 256; }

    // Key codes: column * 4 + row of the keyboard matrix, plus BREAK.
    static constexpr int KEY_SPACE = 3, KEY_RETURN = 6, KEY_SHIFT = 55, KEY_CTRL = 54, KEY_FUNC = 53,
                         KEY_ESCAPE = 52, KEY_BREAK = 0x80;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / FRAME; }
    double pixelAspect() const override { return 7.375 / 16.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool hasPrinter() const override { return havePlus1; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override { tapeDeckPlay = play && !tapeEvents.empty(); }
    bool tapePlaying() const override { return tapeDeckPlay && (ctrl & 0x40) && tapePos < tapeEvents.size(); }
    bool tapeLoaded() const override { return !tapeEvents.empty(); }
    void tapeRewind() override { tapePos = 0; tapeTimer = 0; }
    void tapeEject() override { tapeEvents.clear(); tapePos = 0; tapeDeckPlay = false; tapeDirty = false; }
    std::vector<uint8_t> tapeImage() override { return tapeDirty ? uefWrite(tapeEvents) : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "uef"; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint8_t peek(uint16_t a) { return a < 0x8000 ? ram[a] : 0; }
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    // Plus 3: a WD1770 at &FCC4, its control latch at &FCC0, ADFS in ROM 4 and
    // a 1770 DFS in ROM 5; plugged in when a disk goes in.
    std::vector<uint8_t> diskImage() override { return disks[0].dirty ? disks[0].data : std::vector<uint8_t>(); }
    void diskEject() override { disks[0] = WdDisk(); }
    uint8_t soundForTest() const { return soundDiv; }
    size_t tapeForTest() const { return tapePos * 1000; }
    size_t tapeLenForTest() const { return tapeEvents.size(); }

private:
    M6502 cpu;
    uint8_t os[0x4000], basic[0x4000];
    std::vector<uint8_t> cart;          // up to 32K: slots 0 and 1
    uint8_t ram[0x8000];
    uint32_t fb[W * H];
    uint32_t colours[8];

    // ULA
    uint8_t isr = 0x02, ier = 0;
    uint8_t addrLo = 0, addrHi = 0;
    uint8_t ctrl = 0;                   // &FE07: sound / cassette mode, screen mode, motor
    uint8_t soundDiv = 0;
    uint8_t pal[16] = {};
    uint8_t romSel = 0, intRom = 10;
    bool extRom = false;
    uint8_t tapeLatch = 0;
    int mode() const { return (ctrl >> 3) & 7; }

    // Timing: 2 MHz cycles since the start of the frame.
    int fc = 0;
    int lineDone = 0;                   // lines processed this frame
    uint16_t screenAddr = 0, rowAddr = 0;
    int rowLine = 0;
    uint8_t frameMode = 6;
    void ramWait();
    void endOfLine(int line);
    void renderLine(int line);
    void updateIrq() { cpu.irqLine = (isr & ier & 0x7C) != 0; if (cpu.irqLine) isr |= 1; else isr &= ~1; }

    // Keyboard
    uint16_t keyCols[14] = {};          // bit per row
    uint8_t readKeys(uint16_t a) const;

    // Sound: square wave, sampled per line.
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    double sampleAcc = 0, phase = 0;
    double dcIn = 0, dcOut = 0;

    // Tape
    std::vector<uint16_t> tapeEvents;
    // Saving: the ULA's cassette output (mode 2 of &FE07) goes on the end of the tape
    bool tapeDirty = false;
    int64_t outClock = 0, lastOut = 0;
    int32_t txTimer = 0;
    size_t tapePos = 0;
    int32_t tapeTimer = 0, byteTime = CLOCK / 120;
    bool tapeDeckPlay = false, fastTape = true;
    int32_t tapeStall = 0;
    uint8_t lastState = 0;
    void tapeLine();

    // Typing and start-up
    std::string typeQueue;
    uint8_t adfsRom[0x4000], dfsRom[0x4000];
    // Plus 1: its ROM in slot 12, the Centronics printer port (data &FC71,
    // busy in bit 7 of &FC72) and the ADC0844 joystick port (&FC70; bit 6 of
    // &FC72 goes low when a conversion is done, bits 4-5 are the fire buttons).
    uint8_t plus1Rom[0x1000];
    // The Plus 3's ROMs to choose from: ADFS 1.00, PRES ADFS 1.13 and 1.15; ACP DFS 2.10 and Advanced DFS 2.00.
    std::vector<uint8_t> adfsChoices[3], dfsChoices[2];
    int adfsPick = 0, dfsPick = 0;
    void pickPlus3Roms();
    bool havePlus1 = false;
    uint8_t joy = 0, adcValue = 0x80;
    int adcBusy = 0;                    // CPU cycles until the conversion ends; -1 = result read
    uint8_t adcChannel(int ch) const;
    bool haveAdfs = false, haveDfs = false, plus3 = false, nmiLast = false;
    WdDisk disks[2];
    Wd177x fdc;
    uint8_t plus3Ctrl = 0;
    void plus3Control(uint8_t v);
    void plus3Lines();
    int typeAtFrame = 0, typeTimer = 0;
    int frameCount = 0;
    bool breakHeld = false;
    void typeStep();
    void powerOn();
};
