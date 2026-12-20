// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Amstrad PCW8256 and PCW8512 (1985), and PCW9512 (1987): the word processor that ran CP/M Plus
// and LocoScript. A Z80 (about 3.4 MHz with the gate array's waits) and 256K
// or 512K of RAM in 16K banks, any bank in any of the four 16K blocks (or
// separate read and write banks, CPC-style); a 720 x 256 green screen drawn
// from any RAM through "roller RAM", a table of 256 line addresses; a uPD765
// with one or two 3" drives, its interrupt routed to INT or NMI; a 300 Hz
// timer; and a keyboard whose own processor writes the key state into the
// top 16 bytes of bank 3.
//
// There is no boot ROM: the printer controller feeds the Z80 a small loader
// that reads the first sector of the disc in drive A into F000h and runs it
// from F010h. That loader is done here directly.
//
// Hardware details follow MAME's pcw driver (BSD-3-Clause) and John Elliott's
// and Jacob Nevins's notes on the PCW, read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/fdc765.h"
#include "../../core/mcs48.h"
#include <memory>
#include <string>
#include <vector>

class Pcw : public Machine, public Z80Bus {
public:
    // rom: the 8256/8512 printer controller's 8041 program (1K), if it's here
    explicit Pcw(const uint8_t* rom = nullptr, size_t romLen = 0);

    static constexpr int BORDER = 8;
    static constexpr int W = 720 + 2 * BORDER, H = 256 + 2 * BORDER;
    static constexpr int CLOCK = 3400000;
    static constexpr int FRAME_T = CLOCK / 50;
    static constexpr int SAMPLE_RATE = 44100;

    bool hasPrinter() const override { return true; }
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    // 720 x 256 filling a 4:3 monitor: tall, narrow pixels
    double pixelAspect() const override { return 0.5; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;

    // Keys: the keyboard's line (0-10, the byte at 3FF0h + line) x 8 + bit.
    enum : int { KEY_SHIFT = 2 * 8 + 5, KEY_RETURN = 2 * 8 + 2, KEY_SPACE = 5 * 8 + 7, KEY_ALT = 10 * 8 + 7, KEY_EXTRA = 10 * 8 + 1 };
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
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

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
private:
    uint16_t biosBase = 0;
    bool listTrap();

    // The 8256/8512's printer: an 8041 with Amstrad's program (40026) runs the
    // 9-pin head. P1 and P2 bit 0 are the needles (low fires), P2 bits 1-3
    // clock, data and strobe a shift register whose outputs drive the two
    // stepper motors (head: high nibble, paper: low nibble), P2 bits 4 and 5
    // power the motors, bit 6 strikes the needles; T0 is high away from the
    // left margin.
    uint8_t prnRom[0x400] = {};
    std::unique_ptr<Mcs48> prn;
    double prnAcc = 0;
    uint8_t prnP2 = 0xFF, prnP2Prev = 0xFF, prnShift = 0, prnShiftOut = 0;
    uint16_t prnPins = 0x1FF;
    int headPos = 0, headPhase = 0, feedPhase = 0;
    uint8_t cenLatch = 0;
    int64_t feedPos = 0;
    void prnRun(int zt);
    void prnP2Write(uint8_t v);
    void prnFire();
    void prnStep(bool head);

    // The 9512's daisywheel printer, at the level of the commands its
    // controller takes (John Elliott's PCW hardware notes): 16-bit commands
    // (high byte out 01FCh, low byte out 00FCh), status in 00FDh, printer
    // status in 01FCh, replies in 00FCh. The characters struck are placed on
    // the paper where the carriage (1/120 inch steps) and paper (1/192) put them.
    uint8_t dwHi = 0, dwReply = 0;
    bool dwHasReply = false, dwIntOn = false, dwIrq = false;
    int dwX = 0, dwY = 0;                  // the carriage and paper, in 1/120 and 1/192 inch
    void dwCommand(uint16_t c);
public:
    void typeForTest(const std::string& s) { typeQueue += s; }
    uint8_t peekBank(int bank, int off) const { return ram[(size_t(bank % banksFitted()) << 14) | (off & 0x3FFF)]; }

private:
    Z80 cpu;
    int model = 8256;                    // 8256 (256K), 8512 or 9512 (512K)
    std::vector<uint8_t> ram;            // 512K, of which 256K or 512K answers
    int banksFitted() const { return model == 8256 ? 16 : 32; }
    uint32_t fb[W * H];

    // memory: the four blocks' read and write banks
    uint8_t bankReg[4] = {0x80, 0x81, 0x82, 0x83};
    uint8_t bankForce = 0xF0;            // F4h: CPC-style blocks read their write bank
    int rdBank[4] = {0, 1, 2, 3}, wrBank[4] = {0, 1, 2, 3};
    void mapBlock(int b);

    // video
    uint8_t rollerReg = 0, scrollReg = 0, videoCtl = 0;

    // system
    int intCounter = 0;                  // 300 Hz ticks since F4h was read (to 15)
    int timerT = 0, pulseT = 0;          // the next tick; the INT pulse left
    int fdcRoute = 2;                    // 0 = NMI, 1 = INT, 2 = neither
    bool nmiHeld = false, lastFdcIrq = false;
    bool beep = false;
    double beepPhase = 0;

    Fdc765 fdc;

    // keyboard: the keys held (bytes 0-0Ah), and the bytes at 3FF0h-3FFFh of
    // bank 3 as the keyboard last sent them; it sends the whole state about
    // every 10 ms, toggling bit 6 of byte 0Fh each time
    uint8_t matrix[11] = {};
    uint8_t keys[16] = {};
    bool ticker = false;
    int kbdT = 0;
    void keyboardSend();
    uint8_t joy = 0;
    std::string typeQueue;
    int typeWait = 0, typeKey = -1, typeShift = 0;
    void typeStep();

    void bootLoader();
    void render();
    bool inVblank() const;
};
