// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Apple II family: the original Apple ][ (Integer BASIC), ][+, //e, enhanced
// //e and //c. 6502 / 65C02 at 1.02 MHz, 48-128K with the language card and
// the //e's auxiliary memory, text / lo-res / hi-res / double hi-res video with
// NTSC colour, the speaker, paddles / joystick, and a Disk II controller with
// two drives (DSK/DO/PO, NIB and WOZ images, written back as the disk is used).
#pragma once
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/state.h"
#include <string>
#include <vector>

#include "../../core/acia6551.h"
#include "../../core/scsidisk.h"

class Apple2 : public Machine, public Bus6502 {
public:
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: ][ (12K), ][+ (12K), //e (16K), enhanced //e (16K), Disk II boot ROM (256),
    // ][ character ROM (2K), //e character ROM (4K), optionally the //c ROM (16K).
    Apple2(const uint8_t* roms, size_t romLen);

    enum Model { MODEL_II = 2, MODEL_IIPLUS = 3, MODEL_IIE = 5, MODEL_IIE_ENH = 6, MODEL_IIC = 7 };
    static constexpr int BX = 16, BY = 12;
    static constexpr int W = 560 + 2 * BX, H = 192 + 2 * BY;
    void displayArea(int* r) const override { r[0] = BX; r[1] = BY; r[2] = 560; r[3] = 192; }
    static constexpr int CLOCK = 1020484, CYCLES_PER_LINE = 65, LINES = 262;
    // Key codes: the ASCII of the key's unshifted legend, plus these.
    enum : int {
        KEY_LEFT = 8, KEY_TAB = 9, KEY_DOWN = 10, KEY_UP = 11, KEY_RETURN = 13, KEY_RIGHT = 21,
        KEY_ESC = 27, KEY_DELETE = 127,
        KEY_CTRL = 0x100, KEY_SHIFT = 0x101, KEY_CAPS = 0x102, KEY_OPEN_APPLE = 0x103,
        KEY_SOLID_APPLE = 0x104, KEY_RESET = 0x105, KEY_REPT = 0x106,
    };

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (CYCLES_PER_LINE * LINES); }
    // A pixel is one 14.3 MHz dot (half a hi-res pixel).
    double pixelAspect() const override { return 6.136 / 14.318; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    // ProDOS hard disk card in slot 7 (.HDV / .PO / .2MG volumes), read and written as a file.
    std::vector<uint8_t> takeHardDisk() override { return hd.take(); }
    void removeHardDisk() override { hd.clear(); }
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override;
    void diskEject() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint8_t peek(uint16_t a) { return main[a]; }
    uint16_t pcForTest() const { return cpu.PC; }
    uint64_t cyclesForTest() const { return cycles; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    int halfTrackForTest() const { return drives[0].halfTrack; }

    struct Drive {
        bool loaded = false, writeProtected = false, dirty = false;
        int format = 0;                          // FMT_*
        std::vector<std::vector<uint8_t>> tracks;    // one bit per byte
        int8_t tmap[160];
        int halfTrack = 0;
        size_t bitPos = 0;
        std::vector<uint8_t> original;           // the file as loaded (for WOZ / unchanged sectors)
        int bitCycles = 4;
    };
    enum { FMT_DOS = 1, FMT_PRODOS, FMT_NIB, FMT_WOZ1, FMT_WOZ2 };

private:
    M6502 cpu;
    int model = MODEL_IIE_ENH;
    uint8_t main[0x10000], aux[0x10000];
    uint8_t rom[5][0x4000];                      // C000-FFFF images per model (II / II+ use D000-FFFF)
    bool haveIIc = false;
    // Super Serial Card in slot 2 (the //c's own modem port) for the WiFi modem.
    Acia6551 ssc;
    uint8_t sscRom[2048];
    bool c8Ssc = false;                 // the card's ROM is at $C800-$CFFF
    bool sscOn() const { return serial.enabled; }
    uint8_t diskRom[256];
    // ---- slot 7: a ProDOS block device (the firmware traps to the emulator)
    ScsiDisk hd;
    size_t hdHeader = 0;                     // a .2MG file's header, kept when writing back
    std::vector<uint8_t> hdHead;
    uint8_t hdRom[256];
    uint8_t hdResult[3] = {};                // error code, X, Y
    void buildHdRom();
    uint8_t hdIo(int reg, bool isWrite);
    bool loadVolume(const uint8_t* data, size_t len);
    uint8_t charII[2048], charIIe[4096];
    uint64_t cycles = 0;
    bool isIIe() const { return model >= MODEL_IIE; }
    const uint8_t* sysRom() const;

    // memory switches
    bool store80 = false, ramrd = false, ramwrt = false, intcxrom = false, altzp = false;
    bool slotc3rom = false, col80 = false, altchar = false, intc8rom = false;
    bool lcBank2 = true, lcRead = false, lcWrite = true, lcPrewrite = false;
    bool textMode = true, mixed = false, page2 = false, hires = false, dhires = false;
    void lcSwitch(uint16_t a, bool isWrite);
    uint8_t io(uint16_t a, bool isWrite, uint8_t v);
    uint8_t floatingBus();
    uint8_t memRead(uint16_t a);
    void memWrite(uint16_t a, uint8_t v);
    void clock();
    void powerOn();

    // keyboard, paddles, speaker
    uint8_t kbd = 0;                             // latch, bit 7 = strobe
    bool keysDown[0x110] = {false};
    int lastKey = -1, repeatTimer = 0;
    bool capsLock = true;
    uint8_t joy = 0;
    uint64_t paddleStart = 0;
    void pressKey(int key);
    int asciiFor(int key) const;
    bool anyKeyDown() const;
    bool speaker = false;
    double samplePos = 0;
    float sampleAcc = 0;
    int sampleN = 0;
    float dcIn = 0, dcOut = 0;
    int16_t audioBuf[2048];
    int audioCount = 0;

    // video
    uint32_t fb[W * H];
    int lineCycle = 0, vline = 0;
    uint32_t frameCount = 0;
    bool frameDone = false, flashOn = false;
    bool monochrome = false;
    void renderLine(int v);
    void colourLine(const uint8_t* dots, uint32_t* out);
    uint16_t textAddr(int row, int col) const;
    uint16_t hiresAddr(int line, int col) const;

    // Disk II
    Drive drives[2];
    int curDrive = 0;
    bool motorOn = false, q6 = false, q7 = false;
    int64_t motorOffAt = -1;
    uint8_t phases = 0, latch = 0, pendBits = 0, holdBits = 0, writeReg = 0;
    uint64_t diskCycle = 0;
    uint32_t noise = 0x12345678;
    uint8_t diskIo(int reg, bool isWrite, uint8_t v);
    // With no disk in either drive the controller's ROM is hidden, so the
    // computer starts in BASIC instead of waiting for a disk forever.
    bool diskPresent() const { return drives[0].loaded || drives[1].loaded; }
    void diskAdvance();
    void diskBit();
    const std::vector<uint8_t>* currentTrack();
    void stepHead();
    bool insertDisk(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err);

    // autostart typing (the original ][ has no autostart ROM)
    std::string typeQueue;
    uint32_t typeAtFrame = 0;
    int typeState = 0, typeTimer = 0;
    void typeStep();
};
