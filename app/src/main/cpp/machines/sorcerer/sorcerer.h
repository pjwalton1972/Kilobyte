// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Exidy Sorcerer (1978). A Z80 at 2.106 MHz with 48K of RAM, the 4K Standard
// Monitor at E000h (also seen at 0000h from a reset until it's first run in
// its place), a ROM PAC of up to 8K at C000h, and a 64 x 30 screen at F080h
// whose characters come from ROM (F800h) and RAM (FC00h): 128 of each.
// Ports: FCh the tape and serial UART, FDh its status, FEh the keyboard's row,
// the cassette motors, the speed and tape or serial (bit 7), FFh the parallel
// port, with a printer, or a speaker's DAC for games. With a disc in, the
// Micropolis controller is at BE00h with its boot ROM at BC00h: four drives of
// 77 tracks of 16 hard sectors, 270 bytes each.
//
// Hardware details follow MAME's sorcerer driver (Kevin Thacker, Robbbert) and
// Fruit-bat's pico-sorcerer-2 (the disc controller), read for reference; the
// code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/stateio.h"
#include "../../core/z80.h"
#include <string>
#include <vector>

class Sorcerer : public Machine, public Z80Bus {
public:
    // roms: the monitor (4K), characters (1K), disc boot ROM (1K), then the ROM
    // PACs: Standard BASIC, the Word Processor, the Development PAC (8K each)
    Sorcerer(const uint8_t* roms, size_t len);
    static constexpr size_t ROM_LEN = 0x1800 + 3 * 0x2000;
    enum Model { BASIC = 1, WORDS = 2, DEVELOPMENT = 3, NO_PAC = 4 };

    static constexpr int LEFT = 24, TOP = 12, W = 512 + 2 * LEFT, H = 240 + 2 * TOP;
    static constexpr int CLOCK = 2106000, FPS = 60, FRAME = CLOCK / FPS;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return FPS; }
    double pixelAspect() const override { return 0.625; }
    void displayArea(int* r) const override { r[0] = LEFT; r[1] = TOP; r[2] = 512; r[3] = 240; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;

    // Keys: the keyboard's row (0-15) x 8 + bit (0-4), and the two RESET keys as one.
    // SHIFT LOCK locks (only the letters), and starts down.
    static constexpr int KEY_RESET = 0x80, KEY_SHIFT = 4, KEY_LOCK = 3, KEY_CTRL = 2, KEY_GRAPHIC = 1;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;

    // Tapes: the bytes the UART sends and receives, leaders and headers included.
    void tapePlay(bool play) override { tapeOn = play; }
    bool tapePlaying() const override { return tapeOn && motor() && tapePos < tape.size(); }
    bool tapeLoaded() const override { return !tape.empty(); }
    void tapeRewind() override { tapePos = 0; tapeWait = 0; }
    void tapeEject() override { tape.clear(); tapePos = 0; tapeDirty = false; }
    std::vector<uint8_t> tapeImage() override { return tapeDirty ? tape : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "tape"; }

    int floppyDrives() const override { return 4; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override { return ok(d) ? disc[d] : std::vector<uint8_t>(); }
    bool driveLoaded(int d) const override { return ok(d) && !disc[d].empty(); }
    bool driveModified(int d) const override { return ok(d) && modified[d]; }
    void driveEject(int d) override { if (ok(d)) { disc[d].clear(); modified[d] = false; } }
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }

    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    bool typing() const { return !typeQueue.empty() || typeKey >= 0; }
    std::string textForTest() const;

private:
    int model = BASIC;
    Z80 cpu;
    uint8_t rom[ROM_LEN] = {}, ram[0x10000] = {};
    std::vector<uint8_t> ownPac;        // a ROM PAC loaded from a file, in place of the model's
    int pacHidden = 0;                  // frames
    std::vector<uint8_t> program;       // a .BIN file to put in once the machine has started
    int programWait = 0;
    void startProgram();
    const uint8_t* pac() const { return pacHidden ? nullptr : !ownPac.empty() ? ownPac.data() : model == NO_PAC ? nullptr : rom + 0x1800 + (model - 1) * 0x2000; }
    bool shadow = true;
    uint8_t fe = 0, dac = 0, par = 0;
    int asked = 0;                      // 1: a program has just looked whether the printer is busy; 2: and written once
    uint8_t keys[16] = {};
    bool lock = true;                   // SHIFT LOCK: BASIC and the monitor want capitals
    int frames = 0, lineT = 0;

    // the UART
    bool motor() const { return !(fe & 0x80) && (fe & 0x30); }
    std::vector<uint8_t> tape;
    size_t tapePos = 0;
    int tapeWait = 0, serWait = 0;
    bool tapeOn = true, tapeDirty = false, fastLoad = true, dav = false;
    uint8_t rx = 0;
    void uartTick(int t);
    // the first program on the tape: where it loads, or -1
    int tapeLoadsAt() const;

    // the discs
    static constexpr int TRACKS = 77, SECTORS = 16, SECTOR = 270, DISC = TRACKS * SECTORS * SECTOR;
    static bool ok(int d) { return d >= 0 && d < 4; }
    std::vector<uint8_t> disc[4];
    bool modified[4] = {};
    bool discs = false;                 // the controller's there (from the next reset after a disc goes in)
    int drive = -1, track[4] = {}, sector = 0, sectorT = 0, at = 0, motorT = 0;
    bool newSector = false, ready = false, writing = false;
    uint8_t discRead(int reg);
    void discWrite(int reg, uint8_t v);
    void discTick(int t);

    double sampleAcc = 0, dcIn = 0, dcOut = 0;
    std::string typeQueue;
    int typeKey = -1, typeWait = 0;
    bool typeShift = false, typeDown = false;
    void typeStep();
    void io(StateIO& s);
};
