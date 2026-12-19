// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore VIC-20 (PAL): 6502, VIC 6561 video and sound, two 6522 VIAs,
// RAM expansions, cartridges, tape, and the 1541 disk drive on the serial bus.
#pragma once
#include "../../core/cbmprinter.h"
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/taperecorder.h"
#include "../../core/via6522.h"
#include "../c64/drive1541.h"
#include <memory>
#include <string>
#include <vector>
#include <algorithm>

class Vic20 : public Machine, public Bus6502 {
public:
    // The user port's RS-232 (a VIC-1011A): the KERNAL bit-bangs it on VIA 1,
    // TxD on CB2, RxD on PB0 and CB1. OPEN 2,2,0,CHR$(8) is 1200 baud.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: BASIC (8K), KERNAL (8K), CHARACTERS (4K), optionally the 1541 DOS ROM
    // (16K), then optionally the NTSC KERNAL (8K)
    Vic20(const uint8_t* roms, size_t romLen);

    static constexpr int W = 240, H = 272;
    // PAL (6561) or NTSC (6560) timing; see setOption(OPT_VIDEO).
    int CLOCK = 1108405;
    int CYCLES_PER_LINE = 71, LINES = 312;
    int X0 = 8, Y0 = 32;                           // first pixel / line shown
    // Wherever the program has put the screen (its position and size are set by the VIC chip).
    void displayArea(int* r) const override {
        int cols = vic[2] & 0x7F, rows = (vic[3] >> 1) & 0x3F, ch = (vic[3] & 1) ? 16 : 8;
        int x = (vic[0] & 0x7F) * 4 - X0, y = vic[1] * 2 - Y0, w = cols * 8, h = rows * ch;
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        w = std::min(w, W - x); h = std::min(h, H - y);
        if (cols == 0 || rows == 0 || w < 16 || h < 16) { r[0] = 0; r[1] = 0; r[2] = W; r[3] = H; return; }
        r[0] = x; r[1] = y; r[2] = w; r[3] = h;
    }
    bool ntsc = false;
    static constexpr int KEY_RESTORE = 64;

    // Memory configurations (OPT_MODEL): RAM added, in K.
    enum { MEM_NONE = 0, MEM_3K = 3, MEM_8K = 8, MEM_16K = 16, MEM_24K = 24 };

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (CYCLES_PER_LINE * LINES); }
    // The 6561's pixels are wide: its dot clock is 4 x 1.108 MHz.
    double pixelAspect() const override { return 7.375 / 4.4336; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override { tapeDeckPlay = play && !tapePulses.empty(); }
    bool tapePlaying() const override { return (tapeDeckPlay && motorOn()) || (driveActive() && drive->motorOn()); }
    bool tapeLoaded() const override { return !tapePulses.empty(); }
    void tapeRewind() override { tapePos = 0; tapeRemain = 0; }
    void tapeEject() override { tapePulses.clear(); tapeDeckPlay = false; tapRaw.clear(); tapDirty = false; rec.take(); }
    std::vector<uint8_t> tapeImage() override { if (!motorOn()) flushRecording(); return tapDirty ? tapRaw : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "tap"; }
    void diskEject() override { d64.clear(); d64Dirty = d64Writable = false; if (drive) drive->eject(); }
    std::vector<uint8_t> diskImage() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint8_t peek(uint16_t a) { return memRead(a); }
    void poke(uint16_t a, uint8_t v) { memWrite(a, v); }
    uint16_t pcForTest() const { return cpu.PC; }
    Drive1541* driveForTest() { return drive.get(); }
    void stepForTest() { cpu.step(); }
    int iecForTest() { return (iec.atn ? 1 : 0) | (iec.clk ? 2 : 0) | (iec.data ? 4 : 0) |
        (drive && drive->pullsClk() ? 8 : 0) | (drive && drive->pullsData() ? 16 : 0); }
    uint64_t cyclesForTest() const { return cycles; }

private:
    M6502 cpu;
    CbmPrinter prn;                      // the printer as device 4 (see cbmprinter.h)
    Via6522 via1, via2;
    uint8_t ram[0x8000];                 // $0000-$7FFF (which parts exist depends on memConfig)
    uint8_t colorRam[0x400];
    uint8_t block5[0x2000];              // RAM at $A000 (when no cartridge is plugged in)
    uint8_t basic[0x2000], kernal[0x2000], chargen[0x1000];
    uint8_t kernalPal[0x2000], kernalNtsc[0x2000];
    bool haveNtscKernal = false;
    void setVideoStandard(bool ntsc);
    int memConfig = MEM_16K;
    std::vector<uint8_t> cartRom[4];     // cartridge ROM for blocks 1, 2, 3 ($2000-$7FFF) and 5 ($A000)
    uint8_t keyMatrix[8] = {0};          // [VIA2 PB column] bit = VIA2 PA row, 1 = pressed
    bool restoreDown = false;
    uint8_t joy = 0;
    bool nmiLast = false;
    uint64_t cycles = 0;
    // user-port RS-232: bits timed from the KERNAL's BAUDOF ($0299)
    int rsTxBit = -1; bool rsTxWait = false; uint64_t rsTxT = 0; uint16_t rsTxShift = 0;
    int rsRxBit = -1; uint64_t rsRxT = 0; uint16_t rsRxFrame = 0;
    void rsClock();

    bool ramAt(uint16_t a) const;
    int cartBlock(uint16_t a) const;     // 0-3, or -1
    uint8_t memRead(uint16_t a);
    void memWrite(uint16_t a, uint8_t v);
    void clock();
    void updateVias();
    void updateIec();

    // VIC 6561
    uint8_t vic[16] = {0};
    int raster = 0, lineCycle = 0;
    bool frameDone = false;
    uint32_t frameCount = 0;
    uint32_t fb[W * H];
    uint8_t vicMem(uint16_t a14);
    void renderLine();
    // sound
    double phase[4] = {0}, tPerSample = double(CLOCK) / SAMPLE_RATE, audioPos = 0;
    uint32_t noiseLfsr = 0x7FFFF8;
    int noiseOut = 0;
    float dcIn = 0, dcOut = 0;
    int16_t audioBuf[2048];
    int audioCount = 0;
    void audioCycle();
    int sampleAcc = 0, sampleN = 0;

    // tape (.TAP pulses, in cycles)
    std::vector<uint32_t> tapePulses;
    size_t tapePos = 0;
    int64_t tapeRemain = 0;
    bool tapeDeckPlay = false;
    // Saving to tape: the cassette write line (VIA 2 PB3) while the motor runs
    TapeRecorder rec;
    std::vector<uint8_t> tapRaw;
    bool tapDirty = false, lastMotorRec = false;
    void flushRecording();
    bool motorOn() const { return (via1.pcr & 0x0E) == 0x0C; }   // VIA1 CA2 low

    // 1541 on the serial bus
    std::unique_ptr<Drive1541> drive;
    Drive1541::Bus iec;
    bool trueDrive = true;
    double driveDebt = 0;
    bool driveActive() const { return drive && trueDrive && drive->hasDisk(); }
    std::vector<uint8_t> d64;
    std::vector<uint8_t> loosePrg;       // a .PRG to LOAD from the virtual drive
    bool trapLoad();
    bool trapSave();
    bool d64Dirty = false, d64Writable = false;

    // autostart
    std::vector<uint8_t> injectPrg;
    std::string typeQueue;
    uint32_t typeAtFrame = 0;
    int runPhase = 0;                    // 1: loading (wait for READY), 2: type RUN
    uint32_t idleFrames = 0;
    void autostartStep();
    bool basicReady();
    void setMemory(int config);
    int configFor(uint16_t loadAddr) const;
    int tapeHeaderAddress() const;
};
