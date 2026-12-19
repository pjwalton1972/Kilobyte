// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Atari 800XL (PAL): 6502C at 1.77 MHz, 64K RAM with the OS, BASIC and
// self-test ROMs banked in through PIA port B, ANTIC (display lists, character
// and bitmap modes, scrolling, DMA cycle stealing, display list and vertical
// blank interrupts), GTIA (colours, players and missiles, priorities,
// collisions, the GTIA 16-colour modes), POKEY (four sound channels with
// polynomial distortion, timers, keyboard) and the PIA (joysticks, memory).
//
// The disk drive, cassette and program loading are handled at the OS's SIO
// entry point: ATR disks, XEX programs (booted from a tiny virtual disk), CAS
// tapes and cartridges (standard 8K/16K, XEGS, Williams).
//
// Timing is per scan line: ANTIC's DMA for the line is worked out first and
// the CPU gets the cycles that are left; WSYNC holds it to the end of the line.
#pragma once
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include <string>
#include <vector>

class Atari : public Machine, public Bus6502 {
public:
    // An 850 interface's R: device (port 1) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: XL OS (16K) then Atari BASIC (8K).
    Atari(const uint8_t* roms, size_t romLen);

    static constexpr int W = 384, H = 240;           // colour clocks 32-224 (two pixels each), lines 8-247
    static constexpr int CLOCK = 1773447, LINE_CYCLES = 114, LINES = 312;
    void displayArea(int* r) const override { r[0] = 32; r[1] = 24; r[2] = 320; r[3] = 192; }

    // Key codes: POKEY keyboard codes (0-63), plus these.
    enum : int { KEY_SHIFT = 64, KEY_CTRL = 65, KEY_BREAK = 66, KEY_START = 67, KEY_SELECT = 68,
                 KEY_OPTION = 69, KEY_RESET = 70 };

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (LINE_CYCLES * LINES); }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return !cas.empty(); }
    void tapeRewind() override { casPos = 0; }
    void tapeEject() override { cas.clear(); casPos = 0; casDirty = false; }
    std::vector<uint8_t> tapeImage() override;
    std::string tapeImageExt() const override { return "cas"; }
    bool casDirty = false;
    std::vector<uint8_t> diskImage() override;
    void diskEject() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint8_t peek(uint16_t a) { return dmaRead(a); }
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s);

private:
    M6502 cpu;
    uint8_t os[0x4000], basic[0x2000];
    uint32_t palette[256];
    uint32_t fb[W * H];

    // Cartridge
    std::vector<uint8_t> cart;
    int cartType = 0;                // 0 none, 1 8K, 2 16K, 12-14 XEGS, 22 Williams, 23-25 switchable XEGS
    int cartBank = 0;
    bool cartOn = false;

    // Disk (D1:) as an ATR image, or a program booted through a virtual disk.
    std::vector<uint8_t> atr;
    bool diskDirty = false;
    std::vector<uint8_t> xex;
    size_t xexPos = 0;
    bool xexActive = false;
    std::vector<std::vector<uint8_t>> cas;   // the data records of a CAS tape
    bool casBasic = false;
    int casRunDelay = -1;
    uint16_t xexFirst = 0;
    size_t casPos = 0;

    // Everything below is saved in snapshots as one block.
    struct State {
        uint8_t ram[0x10000];
        // PIA
        uint8_t pactl, pbctl, paDdr, pbDdr, paOut, pbOut;
        // ANTIC
        uint8_t dmactl, chactl, hscrol, vscrol, pmbase, chbase, nmien, nmist;
        uint16_t dlist, msc;
        int line;
        bool dlActive;
        int modeRows, modeRow, modeStart, mode, modeIns, modeBytes, prevVs;
        uint8_t lineData[64];
        // GTIA
        uint8_t hposp[4], hposm[4], sizep[4], sizem, grafp[4], grafm;
        uint8_t colpm[4], colpf[4], colbk, prior, vdelay, gractl, consolOut;
        uint8_t mpf[4], ppf[4], mpl[4], ppl[4];
        // POKEY
        uint8_t audf[4], audc[4], audctl, irqen, irqst, skctl, kbcode;
        bool keyDown, shiftDown, ctrlDown;
        int cnt[4];
        bool out[4], hp[4];
        int baseDiv;
        uint32_t poly4, poly5, poly9, poly17;
        // console keys held (bits 0 START, 1 SELECT, 2 OPTION)
        uint8_t consoleKeys;
    } s;

    uint8_t joy = 0;
    double sampleAcc = 0;
    int levelSum = 0, levelCount = 0;
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;

    // Start-up help: console keys held, a key pressed for cassette boot.
    int holdFrames = 0;
    uint8_t holdKeys = 0;
    int casKeyFrame = -1;
    int frameNo = 0;
    int noBootFrames = 0;
    std::vector<std::pair<int, int>> typeQueue;  // (code, shifted)
    int typeTimer = 0, typeDelay = 0;
    int heldKeys = 0;
    int level = 0;
    double dcIn = 0, dcOut = 0;
    int lineMode = 0, lineRow = 0;
    int cpuDebt = 0;
    bool wsyncHit = false;
    void typeText(const std::string& s);
    void typeStep();

    bool wsync = false;

    void powerOn();
    void buildPalette();
    void updateIrq() { cpu.irqLine = (uint8_t(~s.irqst) & s.irqen) != 0; }

    uint8_t dmaRead(uint16_t a);
    bool osOn() const { return pb() & 1; }
    uint8_t pb() const { return uint8_t((s.pbOut & s.pbDdr) | ~s.pbDdr); }
    int cartMap(uint16_t a) const;
    void cartAccess(uint16_t a, uint8_t v, bool isWrite);

    uint8_t gtiaRead(uint8_t r);
    void gtiaWrite(uint8_t r, uint8_t v);
    uint8_t pokeyRead(uint8_t r);
    void pokeyWrite(uint8_t r, uint8_t v);
    uint8_t antic(uint8_t r);
    void anticWrite(uint8_t r, uint8_t v);

    int beginLine();                  // ANTIC DMA for the line; returns cycles left for the CPU
    void renderLine();
    void pokeyRun(int cycles);
    void pokeyEvent(int ch);
    int period(int ch) const;
    int pokeyLevel() const;
    void runCpu(int cycles);

    void sioTrap();
    // The 850 interface's R: device, done in the emulator: a handler table
    // in the unused $D1xx space whose entry points are traps.
    bool rConcurrent = false; uint8_t rTrans = 0;
    void rInstall();
    bool rTrap();
    void xexTrap();
    int atrSectorSize(int sector) const;
    long atrOffset(int sector) const;
    int atrSectors() const;
};
