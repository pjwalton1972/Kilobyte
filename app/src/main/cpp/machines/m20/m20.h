// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Olivetti M20 (1982). A segmented Z8001 at 4 MHz, 128K to 512K of memory, a
// 512 x 256 picture drawn dot by dot from the first 16K of each memory board,
// and an 8K boot ROM that tests everything first. A mapping PROM turns each
// segment, address and kind of access (instructions or data) into a block of
// memory, so that programs and data in the same segment are different places.
//
// I/O, on odd addresses: 01-07h the FD1797 disc controller, 21h drive select,
// motor and density (reading: how the machine is fitted out), 61h and 63h the
// 6845, 81-87h the 8255 with the printer, A1h and A3h the keyboard's 8251,
// C1h and C3h the serial port's, 121-127h the 8253, 140h and 142h the 8259 (on
// D1 to D8), 181-187h the palette, 1C1-1CFh the hard disc's WD1000 (there only
// with a disc in it). The 8253's third counter interrupts 20 times a second.
//
// Hardware details follow kdedon's M20_MiSTer documents and MAME's m20 driver
// (Christian Groessler, BSD-3-Clause), read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/stateio.h"
#include "../../core/usart8251.h"
#include "../../core/wd177x.h"
#include "../../core/z8000.h"
#include <string>
#include <vector>

class M20 : public Machine, public Z8000Bus {
public:
    // rom: the boot ROM (8K, or 16K)
    M20(const uint8_t* rom, size_t len);
    // Black and white with 512K, 4 of 8 colours or 8 colours with 512K, and as first sold: 128K
    enum Model { MONO = 1, FOUR_COLOURS = 2, EIGHT_COLOURS = 3, BASIC = 4 };

    static constexpr int LEFT = 32, TOP = 12, W = 512 + 2 * LEFT, H = 256 + 2 * TOP;
    static constexpr int CLOCK = 4000000, FPS = 60, FRAME = CLOCK / FPS;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return FPS; }
    double pixelAspect() const override { return 0.667; }
    void displayArea(int* r) const override { r[0] = LEFT; r[1] = TOP; r[2] = 512; r[3] = 256; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;

    // Keys: the M20's own numbers, 0 (RESET) to 47 for the main keys, 48 the space
    // bar, 49 ENTER, 50 and 51 S1 and S2, 52 on the keypad (. 0 00 1-9 + - * /).
    // CTRL and RESET together restart the system.
    static constexpr int KEYS = 68, KEY_SHIFT = 72, KEY_CTRL = 73, KEY_COMMAND = 74, KEY_RESTART = 75;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}

    int floppyDrives() const override { return 2; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override;
    bool driveLoaded(int d) const override { return ok(d) && disc[d].present(); }
    bool driveModified(int d) const override { return ok(d) && disc[d].dirty; }
    void driveEject(int d) override { if (ok(d)) disc[d] = WdDisk(); }
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }
    std::vector<uint8_t> takeHardDisk() override { hardChanged = false; return hard; }
    void removeHardDisk() override { hard.clear(); hardChanged = false; reset(); }

    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // A blank hard disc: 180 cylinders, 6 heads, 32 sectors of 256 bytes and a spare
    static constexpr int HARD_HEADS = 6, HARD_SECTORS = 33;
    static constexpr size_t HARD_LEN = size_t(180) * HARD_HEADS * HARD_SECTORS * 256;

    uint16_t zRead(uint32_t a, uint8_t st) override;
    void zWrite(uint32_t a, uint16_t v, uint16_t mask, uint8_t st) override;
    uint16_t zIn(uint16_t port, uint8_t st, bool word) override;
    void zOut(uint16_t port, uint16_t v, uint8_t st, bool word) override;
    uint16_t zAck(uint8_t st) override;

    // test access
    Z8001& cpuForTest() { return cpu; }
    const uint16_t* pictureForTest() const { return ram.data(); }
    void typeForTest(const std::string& s) { typeQueue += s; }
    bool typing() const { return !typeQueue.empty(); }
    bool trace = false;

private:
    int model = MONO;
    std::vector<uint16_t> rom, ram;                  // 8 blocks of 16K for each of the four boards
    Z8001 cpu;

    // The mapping PROM worked out for the model: where each 16K comes from, for
    // data and instructions. -1 nothing, -2 the boot ROM, else words into ram.
    int32_t map[2][16][4] = {};
    void buildMap();
    int32_t where(uint32_t a, uint8_t st) const { return st < 8 || st & 2 || a & 0x700000 ? -1 : map[st >> 2 & 1][a >> 16 & 15][a >> 14 & 3]; }
    bool boot = true;                                // the boot ROM is everywhere
    void after(uint32_t a, uint8_t st) { if (a & 8) boot = false; if (st & 8 && !(st & 2) && a & 0x700000) cpu.segt(); }

    // 8259
    struct Pic {
        uint8_t irr = 0, isr = 0, imr = 0xFF, icw1 = 0, vec = 0, slaves = 0, step = 0, lines = 0, lowest = 7;
        bool readIsr = false, poll = false, autoEnd = false, rotate = false;
        void write(int a, uint8_t v);
        uint8_t read(int a);
        void line(int n, bool on);
        int pending() const;
        int take();
        void end(int n);
    } pic;

    // 8253, its clock 16 MHz / 13
    struct Pit {
        uint16_t count = 0, reload = 0, latch = 0, writing = 0;
        uint8_t mode = 0, rw = 3;
        bool high = false, readHigh = false, latched = false, out = false, running = false, bcd = false;
        bool tick();                                 // true when the output rises
        void control(uint8_t v);
        void write(uint8_t v);
        uint8_t read();
    } pit[3];
    int pitAcc = 0;
    bool nvi = false;

    // 8255: mode 1 output for the printer
    uint8_t ppiMode = 0x9B, ppiC = 0, ppiA = 0;
    int ppiAck = 0;

    uint8_t latch = 0;                               // port 21h
    WdDisk disc[2];
    bool shortTrack[2] = {};                         // the image had the first track without its padding
    Wd177x fdc;
    static bool ok(int d) { return d == 0 || d == 1; }
    int head[2] = {}, drive = -1;                    // each drive's head stays where it was left
    void selectDrive();

    // the hard disc
    std::vector<uint8_t> hard;
    bool hardChanged = false;
    uint8_t hdReg[8] = {}, hdStatus = 0x50, hdError = 0, hdBuf[256] = {};
    int hdPos = 0, hdCmd = 0;
    uint8_t hdRead(int r);
    void hdWrite(int r, uint8_t v);
    long hdSector(bool track) const;                 // where in the image, or -1

    Usart8251 kbUsart, rsUsart;
    SerialLink kbLine;
    bool shift = false, ctrl = false, command = false;
    void sendKey(int key);
    void keyboardTick();

    uint8_t crtcReg = 0, crtc[18] = {}, palette[4] = {};
    void draw(uint32_t* pixels) const;

    int frameT = 0, bell = 0;
    double sampleAcc = 0, tonePhase = 0;
    void tick(int t);
    std::string typeQueue;
    int typeWait = 0;
    void typeStep();
    void io(StateIO& s);
};
