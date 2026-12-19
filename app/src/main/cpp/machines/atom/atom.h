// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn Atom: 6502 at 1 MHz, MC6847 video (text, semigraphics, eight graphics
// modes) with its screen at #8000, an 8255 PPI (keyboard, video mode, speaker,
// cassette, field sync), a 6522 VIA at #B800, and RAM fitted throughout
// #0000-#9FFF. ROMs: BASIC (#C000), floating point (#D000), the disc pack's
// Atom DOS (#E000) and the kernel (#F000). The disc pack's 8271 controller sits
// at #0A00 with its interrupt on NMI; disks are 40-track, 10 x 256-byte sectors.
// Tapes (UEF, ATM/TAP archives) load instantly through the kernel's tape routines.
#pragma once
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/via6522.h"
#include "../../core/mc6854.h"
#include <string>
#include <vector>

class Atom : public Machine, public Bus6502 {
public:
    // roms: BASIC (4K), floating point (4K), DOS (4K), kernel (4K), then optionally
    // the Econet NFS (4K, for the utility socket at #A000).
    Atom(const uint8_t* roms, size_t romLen);
    ~Atom() override { Econet::net().detach(&adlc); }
    Mc6854 adlc;

    static constexpr int W = 320, H = 240, TOP = 24;
    static constexpr int CLOCK = 1000000;
    static constexpr int LINE = 64, LINES = 262, FRAME = LINE * LINES;
    void displayArea(int* r) const override { r[0] = 32; r[1] = TOP; r[2] = 256; r[3] = 192; }

    // Keys: row * 8 + column of the matrix (rows 0-9, columns 0-5), plus these.
    static constexpr int KEY_CTRL = 86, KEY_SHIFT = 87, KEY_REPT = 94, KEY_BREAK = 0x80;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / FRAME; }
    bool hasPrinter() const override { return true; }
    double pixelAspect() const override { return 1.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return !tape.empty(); }
    void tapeRewind() override { tapePos = 0; }
    void tapeEject() override { tape.clear(); tapePos = 0; tapeDirty = false; }
    // Saved blocks: the kernel's bytes as they go to tape (a raw .TAP of blocks)
    std::vector<uint8_t> tapeImage() override { return tapeDirty ? tape : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "tap"; }
    bool tapeDirty = false;
    std::vector<uint8_t> diskImage() override { return disk; }
    void diskEject() override { disk.clear(); diskDirty = false; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    uint8_t peek(uint16_t a) { return read(a); }

private:
    M6502 cpu;
    uint8_t rom[0x4000];                 // #C000-#FFFF
    uint8_t ram[0xA000];                 // #0000-#9FFF
    uint32_t fb[W * H];
    int frames = 0;

    // ---- 8255 PPI
    uint8_t ppiA = 0, ppiC = 0;
    bool keys[96] = {};
    bool fieldSync = true;               // PC7: low during the vertical blanking
    int64_t cycleCount = 0;              // for the 2.4 kHz tone on PC4
    uint8_t keyColumns(int row) const;

    Via6522 via;

    // ---- Econet card: the ADLC at #B400-#B403, the station links at #B404 (IRQ)
    uint8_t econetStation = 0;
    uint8_t nfsRom[0x1000];
    bool hasNfs = false;
    int econetSub = 0;

    // ---- video (MC6847)
    void renderLine(int y);
    void border(int line);

    // ---- sound (speaker on PC2)
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    double sampleAcc = 0, dcIn = 0, dcOut = 0, speakerSum = 0;
    int speakerCycles = 0;

    // ---- 8271 floppy controller (disc pack), INT on NMI
    std::vector<uint8_t> disk;           // 40 (or 80) tracks of 10 x 256 bytes
    bool diskDirty = false;
    uint8_t fdcStatus = 0, fdcResult = 0, fdcData = 0, fdcCmd = 0;
    uint8_t fdcParams[5] = {};
    int fdcParamCount = 0, fdcParamNeed = 0;
    uint8_t fdcSpecial[256] = {};
    int fdcTrack[2] = {0, 0};
    // transfer in progress
    int fdcXferLeft = 0, fdcXferTimer = 0, fdcSector = 0, fdcSectorsLeft = 0, fdcBytePos = 0, fdcSecSize = 256;
    bool fdcWriting = false, fdcFormatting = false;
    int fdcDoneTimer = 0;
    int motorFrames = 0;
    void fdcWrite(int reg, uint8_t v);
    uint8_t fdcRead(int reg);
    void fdcExecute();
    void fdcFinish(uint8_t result);
    void fdcTick(int cycles);
    void fdcInt(bool on);
    long fdcOffset(int track, int sector) const;

    // ---- tape: the bytes of the tape blocks, read through kernel traps
    std::vector<uint8_t> tape;
    size_t tapePos = 0;
    bool tapeTrap();

    // ---- autostart typing (presses the keys)
    std::string typeQueue;
    int typeDelay = 0, typeStage = 0, typeKey = -1;
    bool typeShift = false;
    void typeStep();
    static bool keyFor(char c, int& key, bool& shift);

    bool breakHeld = false;
    void powerOn();
};
