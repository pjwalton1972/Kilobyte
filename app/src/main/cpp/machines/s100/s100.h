// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The S-100 front-panel computers: the MITS Altair 8800 (1975) and the IMSAI
// 8080 (1975). An 8080 at 2 MHz with 64K of RAM, programmed from the front
// panel's switches and lights, with a terminal on a serial card and 8-inch
// floppy drives:
//  - the front panel: the address and data lights, the status lights, the 16
//    address switches (the top 8 are the sense switches, read at port FFh),
//    and RUN, STOP, SINGLE STEP, EXAMINE (NEXT), DEPOSIT (NEXT) and RESET. The
//    IMSAI adds its programmed output lights (port FFh, written).
//  - a MITS 88-2SIO (two 6850 ACIAs at ports 10h-13h): the terminal on its
//    first port, the app's WiFi modem on the second; and the older 88-SIO's
//    port (00h-01h) on the same terminal, for software that uses it.
//  - a MITS 88-DCDD controller (ports 08h-0Ah) with up to four 8-inch drives:
//    77 tracks of 32 hard sectors, 137 bytes each, as SIMH's .DSK images
//    (the 5.25-inch minidisk's 35 tracks of 16 too).
//  - a disc boot loader at FF00h, as the Altair's boot PROM: our own, loading
//    the disc's first 23K from track 0 and starting it at 0000h, the way
//    MITS's did, so CP/M discs made for the Altair start (set the switches to
//    FF00h, EXAMINE, RUN).
// The terminal is drawn as an 80 x 24 screen (an ADM-3A's control codes, with
// VT52 and the common VT100 ones) below the panel. Programs can also be loaded
// straight into memory (Intel HEX, or binary at 0000h).
//
// The disc controller's behaviour follows SIMH's AltairZ80 (Peter Schorn;
// MIT-style licence), read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/i8080.h"
#include "../../core/stateio.h"
#include <deque>
#include <string>
#include <vector>

class S100 : public Machine, public I8080Bus {
public:
    enum Model { ALTAIR = 1, IMSAI = 2 };
    explicit S100(int model = ALTAIR);

    static constexpr int COLS = 80, ROWS = 24, CW = 12, CH = 20;
    static constexpr int PANEL_H = 232, TERM_Y = PANEL_H + 8;
    static constexpr int W = COLS * CW + 32, H = TERM_Y + ROWS * CH + 16;
    static constexpr int CLOCK = 2000000;
    static constexpr int FPS = 60;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return FPS; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;

    // Keys: ASCII for the terminal (letters as capitals; SHIFT, CTRL and CAPS
    // LOCK apply), and the front panel's switches.
    enum : int {
        KEY_SHIFT = 0x100, KEY_CTRL = 0x101, KEY_CAPS = 0x102,
        KEY_UP = 0x110, KEY_DOWN = 0x111, KEY_RIGHT = 0x112, KEY_LEFT = 0x113,
        SW_ADDR = 0x200,                    // + 0..15: flip address switch A0..A15
        SW_RUN = 0x210, SW_STOP, SW_STEP, SW_EXAMINE, SW_EXAMINE_NEXT, SW_DEPOSIT, SW_DEPOSIT_NEXT, SW_RESET,
        SW_CLEAR_ALL,                       // all the address switches down
    };
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}

    static constexpr int DRIVES = 4;
    int floppyDrives() const override { return 2; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override;
    bool driveLoaded(int d) const override { return d >= 0 && d < DRIVES && !drv[d].img.empty(); }
    bool driveModified(int d) const override { return d >= 0 && d < DRIVES && drv[d].modified; }
    void driveEject(int d) override;
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }
    bool hasSerialPort() const override { return true; }

    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // An Altair disc image: 77 tracks (or the minidisk's 35) of 32 (16) sectors of 137 bytes.
    static bool isDiscImage(size_t len);

    // I8080Bus
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint8_t port) override;
    void out(uint8_t port, uint8_t v) override;

    // tests
    std::string screenText() const;
    void typeForTest(const std::string& s) { for (char c : s) keyQueue.push_back(uint8_t(c == '\n' ? '\r' : c)); }
    uint16_t pcForTest() const { return cpu.PC; }
    bool runningForTest() const { return running; }

private:
    int model;
    I8080 cpu;
    uint8_t ram[0x10000] = {};
    bool running = false;
    uint16_t switches = 0;
    uint8_t progOut = 0;               // the IMSAI's programmed output lights
    int frames = 0;

    // the terminal
    uint8_t screen[ROWS][COLS] = {};
    int curX = 0, curY = 0;
    int escState = 0;
    uint8_t escArg[8] = {};
    int escN = 0;
    bool shift = false, ctrl = false, caps = true;
    std::deque<uint8_t> keyQueue;      // typed, waiting for the serial port
    int rxGap = 0;                     // cycles until the next character may arrive
    bool rxReady = false;
    uint8_t rxByte = 0;
    void termPut(uint8_t c);
    void termCsi(uint8_t final);
    void scrollUp();
    void typeKey(int key);
    void pumpSerial(int cycles);

    // the 88-2SIO's second port: the WiFi modem
    bool modemRx = false;
    uint8_t modemByte = 0;

    // the 88-DCDD
    struct Drive {
        std::vector<uint8_t> img;
        bool modified = false;
        int track = 0, sector = 0xFF, byte = 0xFF;
        uint8_t flags = 0;
        int sectors() const;
        int tracks() const;
    };
    Drive drv[DRIVES];
    int cur = DRIVES;                  // the selected drive (DRIVES: none)
    bool sectorTrue = false;
    uint8_t secBuf[137] = {};
    bool dirty = false;
    int busy = 0;                      // frames left of the drive light
    size_t bootSectorsAt = 0;          // the boot loader's sectors-per-track byte, and its value
    uint8_t bootSectors = 32;
    long secOffset(const Drive& d) const;
    void writeBack();

    // drawing
    uint32_t fb[W * H];
    void render(uint32_t* pixels);
    void drawPanel();
    void drawTerminal();
    void text(int x, int y, const char* s, uint32_t col, bool big = false);
    void led(int x, int y, bool on);
    void toggle(int x, int y, int state, uint32_t paddle);

    void examine(uint16_t a);
    void io(StateIO& s);
};
