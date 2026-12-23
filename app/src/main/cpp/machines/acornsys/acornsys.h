// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn System 3 (1980) and System 5 (1982): Acorn's rack computers, built
// from Eurocards, that came before the Atom and the BBC Micro.
//
// System 3: a 6502 at 1 MHz with an INS8154 (keyboard on its port B) at &0E00,
// the 40 x 25 teletext VDU card (RAM &0400, 6845 at &0800, SAA5050), and
// Acorn DOS at &F000. System 5: a 6502A at 2 MHz with a 6522 in the INS8154's
// place (keyboard on port A), the 80 x 25 VDU card (RAM &1000, 6845 at &1840,
// its own character ROM) and the 80-column DOS. Both have the 8271 disc card
// at &0A00, its interrupt on NMI, with two drives of 10 x 256-byte sectors.
// The Versatile Interface Board's 6522 at &0C00 has the printer (CTRL-B, CTRL-C).
// The memory cards fill &2000-&BFFF and &C000-&DFFF, where System BASIC and
// its floating point routines go when they're loaded from disc.
//
// Hardware details follow MAME's acrnsys driver and Acorn bus cards (Nigel
// Barnes; BSD-3-Clause), read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/via6522.h"
#include "../bbc/i8271.h"
#include <string>
#include <vector>

class AcornSystem : public Machine, public Bus6502 {
public:
    // roms: the System 3's DOS (4K), the System 5's (4K), the 80-column character
    // ROM (2K), System BASIC (4K), its floating point (4K), then the teletext font.
    static constexpr size_t FONT = 3 * 96 * 160, ROM_LEN = 0x4800 + FONT;
    AcornSystem(const uint8_t* roms, size_t len);

    static constexpr int H = 266, TOP = 8, LEFT3 = 32, LEFT5 = 24, W3 = 640 + 2 * LEFT3, W5 = 480 + 2 * LEFT5;
    // Keys: the ASCII of the key on its own ('A' for letters), its CTRL codes with
    // 0xC0 added (the cursor and COPY keys), and these.
    static constexpr int KEY_BREAK = 0x80, KEY_SHIFT = 0xE0, KEY_CTRL = 0xE1, KEY_CAPS = 0xE2, KEY_REPT = 0xE3;

    int width() const override { return model == 5 ? W5 : W3; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    bool hasPrinter() const override { return true; }
    double pixelAspect() const override { return model == 5 ? 2.0 / 3 : 0.5; }
    void displayArea(int* r) const override { r[0] = model == 5 ? LEFT5 : LEFT3; r[1] = TOP; r[2] = model == 5 ? 480 : 640; r[3] = 250; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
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
    std::vector<uint8_t> driveImage(int d) override { return ok(d) ? disc[d] : std::vector<uint8_t>(); }
    bool driveLoaded(int d) const override { return ok(d) && !disc[d].empty(); }
    bool driveModified(int d) const override { return ok(d) && modified[d]; }
    void driveEject(int d) override { if (ok(d)) { disc[d].clear(); modified[d] = false; } }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    bool typing() const { return !typeQueue.empty() || typeStage; }
    std::string textForTest() const;
    const uint8_t* crtcForTest() const { return crtc; }

private:
    int model = 3;
    M6502 cpu;
    Via6522 via;                        // the System 5's processor card
    Via6522 vib;                        // the interface card: the printer is on its port A
    I8271 fdc;
    uint8_t dos3[0x1000], dos5[0x1000], chars[0x800], basic[0x1000], fp[0x1000], font[FONT];
    uint8_t ram[0x10000];
    static bool ok(int d) { return d == 0 || d == 1; }
    void powerOn();

    // the INS8154's port and RAM (port A, the cassette's, isn't connected to anything)
    uint8_t insOut[2] = {}, insDdr[2] = {}, insRam[128] = {};
    uint8_t insPins(int p);

    // the 6845
    uint8_t crtcSel = 0, crtc[18] = {};
    int frames = 0;
    void render(uint32_t* px);
    void teletextRow(uint32_t* px, int row, int ma);

    // the keyboard: an ASCII code, and a strobe that's low while a key is down
    uint8_t keyCode = 0;
    bool keyDown = false, caps = true, shift = false, ctrl = false, rept = false, breakHeld = false;
    std::vector<int> held;
    int repeatWait = 0, repeatStep = 0;
    bool strobe() const { return keyDown && (repeatStep & 1) == 0; }
    uint8_t keyPort();
    uint8_t ascii(int key) const;
    int portReads = 0;                  // how often the software has looked, for typing
    void keyFrame();

    std::vector<uint8_t> disc[2];
    bool modified[2] = {false, false};
    int busyDrive = 0;

    std::string typeQueue;
    int typeStage = 0, typeWait = 0;
    void typeStep();
    double sampleAcc = 0;
    int viaHalf = 0;                    // the 6522 runs at half the 6502A's speed
};
