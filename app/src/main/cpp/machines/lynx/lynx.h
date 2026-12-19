// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Camputers Lynx 48K, 96K and 128K (1983). A Z80 (4 MHz; 6 MHz on the 128K)
// with RAM in banks the CPU can write to several of at once: bank 1 the user
// RAM, bank 2 the red and blue screen planes, bank 3 the green and "alt
// green" planes (on the 128K, red, blue, green and alt green all in bank 2);
// a 6845 drawing 256 x 248 in eight colours (512 x 248 on the 128K) from the
// three planes, its VSYNC the interrupt; a 6-bit DAC for sound and the tape;
// a 10-line keyboard; and on the 96K and 128K an FD1793 with the disc ROM.
//
// Tapes (.TAP, as Pale and Jynx write them) are turned back into the tape
// signal: 8 bits a byte, MSB first, a 1 a long cycle and a 0 a short one, at
// the 48K's speed or twice it on the 128K. Discs (.LDF) are plain 200K or 800K
// dumps of 512-byte sectors, ten a track.
//
// Hardware details follow MAME's camplynx driver and formats (Robbbert,
// Nigel Barnes; BSD-3-Clause), read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/wd177x.h"
#include <string>
#include <vector>

class Lynx : public Machine, public Z80Bus {
public:
    // roms: the 48K's 16K, the 96K's 24K (its 4K third ROM padded to 8K),
    // the 128K's 24K, then the 8K disc ROM. Missing parts are left empty.
    Lynx(const uint8_t* roms, size_t len);
    static constexpr size_t ROM_48 = 0, ROM_96 = 0x4000, ROM_128 = 0xA000, ROM_DOS = 0x10000, ROM_SIZE = 0x12000;

    static constexpr int W = 512, H = 256;
    static constexpr int SAMPLE_RATE = 44100;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    double pixelAspect() const override { return 2.0 / 3.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;

    // Keys: line (0-9) x 8 + bit, as the keyboard is read at port (line << 8) | 80h.
    enum : int { KEY_SHIFT = 0 * 8 + 7, KEY_ESC = 0 * 8 + 6, KEY_CTRL = 2 * 8 + 6, KEY_RETURN = 9 * 8 + 3, KEY_SPACE = 4 * 8 + 3 };
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool hasPrinter() const override { return model != 48; }   // the 96K and 128K ROMs drive the Centronics port
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override { tapeOn = play; }
    bool tapePlaying() const override { return tapeOn; }
    bool tapeLoaded() const override { return !tape.empty(); }
    void tapeRewind() override { tapeCyc = 0; }
    void tapeEject() override { tape.clear(); tapeCyc = 0; tapeOn = false; }
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }
    int floppyDrives() const override { return model == 48 ? 0 : 2; }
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

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }

private:
    Z80 cpu;
    int model = 48;                      // 48, 96 or 128
    bool is128() const { return model == 128; }
    int clock() const { return is128() ? 6000000 : 4000000; }
    int frameT() const { return clock() / 50; }

    uint8_t romAll[ROM_SIZE] = {};
    uint8_t rom[0x10000] = {};           // this model's ROM, in eight 8K pages
    std::vector<uint8_t> ram;            // 320K: the bank pages (8K each)
    uint32_t fb[W * H];

    // banking: each 8K slot's page (0-7 a ROM page, 8 and up an 8K RAM page),
    // and which banks the writes go to
    int rdPage[8] = {};
    uint8_t joy = 0;
    uint8_t bankData = 0, wbyte = 0, port58 = 0, port80 = 0;
    void bank48(uint8_t v);
    void bank128(uint8_t v);
    void rebank() { if (is128()) bank128(bankData); else bank48(bankData); }

    // 6845
    uint8_t crtcSel = 0, crtc[18] = {};
    int vsyncLeft = 0;                   // CPU cycles the VSYNC interrupt is still held
    void render();

    // keyboard: active-low lines, as read
    uint8_t lines[10];
    std::string typeQueue;
    int typeWait = 0, typeKey = -1;
    bool typeShift = false;
    void typeStep();

    // sound and tape
    uint8_t dac = 0;
    std::vector<int16_t> audioAcc;
    int64_t audioT = 0;
    std::vector<uint8_t> tape;           // the tape signal: one sample per entry (1 high, 0 low)
    int64_t tapeCyc = 0;
    bool tapeOn = false;
    bool motorOn() const { return port80 & (is128() ? 0x08 : 0x02); }
    bool tapeLevel() const;
    std::vector<uint8_t> makeTape(const uint8_t* d, size_t n, std::string& firstName, char& firstType) const;

    // discs
    Wd177x fdc;
    WdDisk disks[2];
};
