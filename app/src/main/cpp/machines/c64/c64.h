// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore 64 (PAL).
#pragma once
#include "../../core/cbmprinter.h"
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/cia6526.h"
#include "../../core/sid6581.h"
#include "drive1541.h"
#include "cartridge.h"
#include "../c128/vdc8563.h"
#include <memory>
#include <string>
#include <vector>

#include "../../core/acia6551.h"
#include "../../core/taperecorder.h"

class C64 : public Machine, public Bus6502 {
public:
    Printer* prnOut = &printer;          // the C128 points this at its own printer
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: BASIC (8K), KERNAL (8K), CHARGEN (4K), optionally the 1541 DOS ROM (16K).
    // As a C128 (c128 = true): C64 BASIC (8K), C64 KERNAL (8K), CHARGEN (8K: the C64 set,
    // then the C128 set), C128 BASIC low and high (16K each), C128 KERNAL (16K).
    C64(const uint8_t* roms, size_t romLen, bool c128 = false);

    // ---- Commodore 128
    bool c128 = false;                 // this is a C128 (in C128 or C64 mode)
    bool c128Mode = false;             // running in C128 mode (MMU active)
    bool key4080 = false, capsLock = false;
    Vdc8563 vdc;
    bool show80() const { return c128 && key4080; }
    const uint32_t* vicFrame() const { return fb; }
    uint8_t extKeys[3] = {0};          // C128 keypad rows K0-K2: bit = row

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (CYCLES_PER_LINE * LINES); }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override { tapeDeckPlay = play && !tapePulses.empty(); }
    bool tapePlaying() const override { return (tapeDeckPlay && motorOn()) || (fastDisk && driveActive() && drive->motorOn()); }
    bool tapeLoaded() const override { return !tapePulses.empty(); }
    void tapeRewind() override { tapePos = 0; tapeRemain = 0; }
    void tapeEject() override { tapePulses.clear(); tapeDeckPlay = false; vfiles.clear(); tapRaw.clear(); tapDirty = false; rec.take(); }
    std::vector<uint8_t> tapeImage() override { if (!motorOn()) flushRecording(); return tapDirty ? tapRaw : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "tap"; }
    void diskEject() override { d64.clear(); d64Dirty = false; d64Writable = false; if (drive) drive->eject(); }
    std::vector<uint8_t> diskImage() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;            // CPU bus: one cycle per access
    void write(uint16_t a, uint8_t v) override;

    static constexpr int W = 384, H = 272;
    // PAL (6569) or NTSC (6567R8) timing; see setOption(OPT_VIDEO).
    int CLOCK = 985248;
    int CYCLES_PER_LINE = 63, LINES = 312;
    bool ntsc = false;
    int spriteFetchAt[8] = {58, 60, 62, 1, 3, 5, 7, 9};
    void setVideoStandard(bool ntsc);
    static constexpr int FIRST_LINE = 16;          // first raster line shown
    void displayArea(int* r) const override { r[0] = 32; r[1] = 51 - FIRST_LINE; r[2] = 320; r[3] = 200; }
    static constexpr int KEY_RESTORE = 64;         // not in the matrix: triggers NMI

    // test access
    Drive1541* driveForTest() { return drive.get(); }
    uint8_t peek(uint16_t a) const { return ram[a]; }
    uint8_t peek1(uint16_t a) const { return ram1[a]; }
    uint16_t pcForTest() const { return cpu.PC; }
    void poke(uint16_t a, uint8_t v) { ram[a] = v; }
    void addFileForTest(const std::string& name, const std::vector<uint8_t>& data) { vfiles.push_back(VFile{name, 0x82, data}); }
    std::string lastLoadForTest;
    void (*ioLog)(bool write, uint16_t a, uint8_t v, uint64_t cycle) = nullptr;
    void stepForTest() { cpu.step(); }
    int rasterForTest() const { return raster; }
    int lineCycleForTest() const { return lineCycle; }
    uint64_t cyclesForTest() const { return cycles; }
    size_t tapePosForTest() const { return tapePos; }
    uint8_t vicForTest(int r) const { return vic[r]; }
    uint8_t vicPeekForTest(uint16_t a) { return vicRead(a); }
    size_t tapeLenForTest() const { return tapePulses.size(); }
    bool motorForTest() const { return motorOn(); }
    const M6502& cpuForTest() const { return cpu; }
    void typeForTest(const std::string& s) { typeQueue += s; }

private:
    // True 1541 emulation on the serial (IEC) bus.
    std::unique_ptr<Drive1541> drive;
    Drive1541::Bus iec;              // lines the C64 is pulling low
    bool trueDrive = true, fastDisk = true;
    double driveDebt = 0;
    int preSynced = 0;
    int diskRunPhase = 0;            // autostart with the real drive: 1 loading, 2 waiting
    uint32_t idleFrames = 0;
    bool driveActive() const { return drive && trueDrive && drive->hasDisk(); }
    void driveRun(int c64Cycles);
    void updateIec();

    M6502 cpu;
    Cartridge cart;
    // Swiftlink (a 6551 at $DE00, NMI) for the WiFi modem, when no cartridge is in.
    Acia6551 swift;
    bool swiftNmi = false;
    bool swiftOn() const { return serial.enabled && !cart.present(); }
    Cia6526 cia1, cia2;
    Sid6581 sid;
    uint8_t ram[65536];
    uint8_t ram1[65536];                 // C128: RAM bank 1
    uint8_t basic128[0x8000], kernal128[0x4000], chargen128[0x1000];
    uint8_t mmuCr = 0, mmuPcr[4] = {0, 0, 0, 0}, mmuMcr = 0xB1, mmuRcr = 0, mmuP0h = 0, mmuP1h = 1;
    uint8_t vic2f = 0xFF, vic30 = 0;
    uint8_t& ramBank(int bank, uint16_t a) {
        // Common RAM ($D506): bottom and/or top area always bank 0.
        static const uint16_t SIZES[4] = {0x400, 0x1000, 0x2000, 0x4000};
        uint16_t size = SIZES[mmuRcr & 3];
        if (((mmuRcr & 4) && a < size) || ((mmuRcr & 8) && a >= 0x10000 - size)) bank = 0;
        return (bank & 1) ? ram1[a] : ram[a];
    }
    uint8_t mem128Read(uint16_t a);
    void mem128Write(uint16_t a, uint8_t v);
    bool mmuRead(uint16_t a, uint8_t& v);
    uint8_t colorRam[1024];
    uint8_t basic[0x2000], kernal[0x2000], chargen[0x1000];
    uint8_t portDdr = 0x2F, portData = 0x37;
    uint8_t portHold = 0x37;         // last level driven on each port pin
    bool bit6Set = false, bit7Set = false;   // floating bits 6/7 keep their charge for a while
    uint64_t bit6Fall = 0, bit7Fall = 0, cycles = 0;
    void portWritten();
    uint8_t keyMatrix[8] = {0};      // [column] bit = row, 1 = pressed
    uint8_t joy = 0;
    int joyPort = 2;
    bool cia2NmiLast = false;

    // memory map helpers
    uint8_t memRead(uint16_t a);
    void memWrite(uint16_t a, uint8_t v);
    uint8_t portBits() const { return (portData | ~portDdr) & 0x3F; }
    uint8_t ioRead(uint16_t a);
    void ioWrite(uint16_t a, uint8_t v);
    uint8_t vicRead(uint16_t a14);
    uint8_t keyRows(uint8_t colsLow) const;
    uint8_t keyCols(uint8_t rowsLow) const;
    uint8_t joyBits() const;

    // VIC-II
    uint8_t vic[0x40] = {0};
    int raster = 0, lineCycle = 0;
    uint8_t irqLatch = 0, irqMask = 0;
    uint16_t rasterCompare = 0;
    uint8_t collSS = 0, collSB = 0;
    bool denSeen = false;
    bool displayState = false, badline = false, stallDone = false;
    bool ba = false;                 // VIC wants the bus: the CPU waits on reads
    uint8_t spriteBa[72] = {0};      // cycles of this line taken by sprite DMA
    // Sprite sequencers (per the VIC-II's real rules, so multiplexed sprites
    // that change Y while being drawn behave as on the real chip).
    uint8_t sprDma = 0, sprDisplay = 0, sprExpFF = 0xFF;
    uint8_t sprMcBase[8] = {0}, sprMc[8] = {0};
    uint32_t sprData[8] = {0};       // the 24 bits fetched for the line being drawn
    void spriteLineEnd();
    void spriteCounters();
    void spriteFetch(int n);
    void fetchRow();
    int vcBase = 0, vc = 0, rc = 0;
    uint8_t lineChars[40], lineColors[40];
    bool vBorder = true;
    uint32_t fb[W * H];
    uint8_t fgMask[W];
    void startLine();
    void endLine();
    void renderLine();
    bool badlineCondition() const;
    void checkRasterIrq();
    void updateIrq();

    // timing
    int frameCycle = 0;
    bool frameDone = false;
    uint32_t frameCount = 0;
    void clock();

    // audio
    double tPerSample = double(CLOCK) / SAMPLE_RATE, audioPos = 0;
    int audioLastCycle = 0;
    int16_t audioBuf[2048];
    int audioCount = 0;
    float dcPrevIn = 0, dcPrevOut = 0;
    void audioAdvance(int cycle);

    // tape (.TAP): pulse lengths in cycles
    std::vector<uint32_t> tapePulses;
    size_t tapePos = 0;
    int64_t tapeRemain = 0;
    bool tapeDeckPlay = false;
    // Saving to tape: the cassette write line (port bit 3) while the motor runs,
    // added to the loaded .TAP (or a new one).
    TapeRecorder rec;
    std::vector<uint8_t> tapRaw;
    bool tapDirty = false;
    void flushRecording();
    bool motorOn() const { return (portDdr & 0x20) && !(portData & 0x20); }

    // virtual disk drive / tape files
    struct VFile { std::string name; uint8_t type; std::vector<uint8_t> data; };   // data starts with load address
    std::vector<uint8_t> d64;
    std::vector<VFile> vfiles;       // from .T64 / .PRG (device 1 and 8)
    bool trapLoad();
    CbmPrinter prn64, prn128;            // the printer as device 4 (see cbmprinter.h)
    bool trapSave();
    bool d64Dirty = false, d64Writable = false;    // SAVEd to; loaded as a .D64 (so it can go back)
    bool findFile(int device, const std::vector<uint8_t>& pattern, std::vector<uint8_t>& out);
    std::vector<VFile> d64Files() const;
    std::vector<uint8_t> d64Directory() const;
    bool d64Read(const uint8_t* entry, std::vector<uint8_t>& out) const;
    int d64Offset(int track, int sector) const;

    // autostart: text to type when BASIC is ready, and a program to inject
    std::string typeQueue;
    std::vector<uint8_t> injectPrg;
    bool runAfterLoad = false, runAfterTape = false, tapeWasOn = false, go64Sent = false;
    uint32_t typeAtFrame = 0;        // don't type before this frame
    uint32_t motorOffFrames = 0;
    bool tapeAutoMotor = false, lastMotor = false;   // re-press PLAY when a loader starts the motor
    void autostartStep();
    bool basicReady() const;
};
