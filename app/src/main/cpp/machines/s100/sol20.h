// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Processor Technology Sol-20 Terminal Computer (1976): an S-100 machine built
// like a video terminal. An 8080 at 2.045 MHz, 48K of RAM below the 2K
// "personality module" ROM (SOLOS, or DPMON) at C000h, 1K of system RAM at
// C800h and the VDM-style screen at CC00h: 64 x 16 characters from a 6574
// character ROM, 7 x 9 in a 9 x 13 cell, bit 7 the cursor (blinking), and a
// scroll register (port FEh) choosing the first line. At reset the ROM is
// also seen at 0000h, until the first jump into it.
// Ports: FAh status (bit 0 low = a key waiting; the tape UART's data
// available and transmitter empty, bits 6 and 7; cassette motors written in
// bits 7 and 6), FBh the tape UART, FCh the keyboard, F8h-F9h the serial port
// (the app's WiFi modem), FEh the scroll register, FFh the sense switches.
// The speaker follows the 8080's interrupt enable, as on the Sol's music
// software. Tapes: Solace's .SVT, turned into the bytes the tape UART
// receives at 1200 baud; programs also load from Intel HEX and ENT files.
//
// Hardware details follow MAME's ptcsol driver and sol_cas format (Robbbert;
// BSD-3-Clause), read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/i8080.h"
#include "../../core/stateio.h"
#include "northstar.h"
#include "helios.h"
#include <deque>
#include <string>
#include <vector>

class Sol20 : public Machine, public I8080Bus {
public:
    // roms: SOLOS (2K), DPMON (2K), then the 6574 and 6575 character ROMs (2K each)
    Sol20(const uint8_t* roms, size_t len);
    static constexpr size_t ROM_LEN = 0x2000;
    enum Model { SOLOS = 1, DPMON = 2 };

    static constexpr int COLS = 64, ROWS = 16, CW = 9, CH = 13;
    static constexpr int W = COLS * CW + 32, H = (ROWS * CH) * 2 + 32;
    static constexpr int CLOCK = 2045454;
    static constexpr int FPS = 60;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return FPS; }
    // (each line is drawn twice, which gives the 4:3 picture)
    double pixelAspect() const override { return 1.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;

    // Keys: ASCII (letters as capitals; SHIFT, CTRL and UPPER CASE apply) and the Sol's own.
    enum : int {
        KEY_SHIFT = 0x100, KEY_CTRL = 0x101, KEY_UPPER = 0x102,
        KEY_UP = 0x110, KEY_DOWN = 0x111, KEY_RIGHT = 0x112, KEY_LEFT = 0x113,
        KEY_MODE = 0x120, KEY_CLEAR = 0x121, KEY_HOME = 0x122,
    };
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override { tapeOn = play; }
    bool tapePlaying() const override { return tapeOn; }
    bool tapeLoaded() const override { return !tape.empty() || !saved.empty(); }
    void tapeRewind() override { tapePos = 0; tapeWait = 0; }
    void tapeEject() override { tape.clear(); tapeGaps.clear(); saved.clear(); tapePos = 0; tapeOn = false; }
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // Two drives: North Star discs (.NSI) on its controller at E800h, or Helios
    // discs (.SVH, or Catweasel .RAW captures) on the Helios II at F0h-F7h
    int floppyDrives() const override { return 2; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override { return helios.loaded(d) ? helios.image(d) : ns.image(d); }
    bool driveLoaded(int d) const override { return ns.loaded(d) || helios.loaded(d); }
    bool driveModified(int d) const override { return ns.modified(d) || helios.modified(d); }
    void driveEject(int d) override { ns.eject(d); helios.eject(d); }
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }
    // What SOLOS has SAVEd (the tape UART's bytes while a motor runs), as a Solace tape
    std::vector<uint8_t> tapeImage() override;
    std::string tapeImageExt() const override { return "svt"; }

    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // I8080Bus
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint8_t port) override;
    void out(uint8_t port, uint8_t v) override;

    // tests
    std::string screenText() const;
    void typeForTest(const std::string& s) { for (char c : s) keyQueue.push_back(uint8_t(c == '\n' ? '\r' : c)); }
    uint16_t pcForTest() const { return cpu.PC; }

private:
    int model = SOLOS;
    I8080 cpu;
    uint8_t rom[ROM_LEN] = {};
    uint8_t ram[0x10000] = {};
    bool shadow = true;                 // the ROM also at 0000h, until the first jump into it
    uint8_t fa = 1, fc = 0, fe = 0;
    int frames = 0;

    bool shift = false, ctrl = false, upper = true;
    std::deque<uint8_t> keyQueue;
    int keyGap = 0;                     // cycles before the next typed key is offered
    void typeKey(int key);

    // the tape: bytes for the tape UART, each after a pause in cycles
    std::vector<uint8_t> tape;
    std::vector<uint32_t> tapeGaps;
    size_t tapePos = 0;
    int tapeWait = 0;
    bool tapeOn = false, tapeDav = false, fastLoad = true;
    uint8_t tapeByte = 0;
    std::vector<uint8_t> saved;        // bytes SOLOS sent to the tape
    // an .SVT; its F lines name ENT files, found among `files` (a ZIP's) when given
    bool loadSvt(const uint8_t* d, size_t len, std::string& err, const std::vector<std::pair<std::string, std::vector<uint8_t>>>* files = nullptr);
    // an ENT file's bytes, where they load and where they start (-1: not an ENT file)
    static int parseEnt(const uint8_t* d, size_t len, std::vector<uint8_t>& bytes, int& exec);

    // the serial port: the WiFi modem
    bool serDav = false;
    uint8_t serByte = 0;

    // sound: the interrupt enable line, sampled
    int sampleAcc = 0;
    std::vector<int16_t> samples;

    uint32_t fb[W * H];
    void render(uint32_t* pixels);
    NorthStar ns{true};
    Helios helios;
    // the Horizon-style port's terminal (see termPut)
    bool termOn = false;
    int tRow = 0, tCol = 0, tEsc = 0;
    void termPut(uint8_t c);
    void io(StateIO& s);
};
