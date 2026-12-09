// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Texas Instruments TI-99/4A and the original TI-99/4: TMS9900 at 3 MHz,
// TMS9918A (TMS9918 on the 99/4) video, TMS9919 sound, the TMS9901 for the
// keyboard, joysticks and interrupts, GROMs, cartridges (ROM, GROM, banked),
// the 32K memory expansion and the TI disk controller (FD1771, at the level
// of its commands) with its DSR ROM.
#pragma once
#include "../../core/machine.h"
#include "../../core/tms9900.h"
#include "../../core/v9938.h"
#include "../../core/sn76489.h"
#include <string>
#include <vector>

class Ti99 : public Machine, public Tms9900Bus {
public:
    // roms: for each model, the console ROM (8K), the three console GROMs
    // (each 6K in an 8K slot) and the disk controller's DSR ROM (8K).
    Ti99(const uint8_t* roms, size_t len);

    enum { MODEL_99_4 = 1, MODEL_99_4A = 2 };
    static constexpr int CPU_CLOCK = 3000000;
    static constexpr int LINES = 262;
    static constexpr int W = V9938::W, H = V9938::H;
    // Keys are column * 8 + bit of the keyboard matrix; this one toggles Alpha Lock.
    static constexpr int KEY_ALPHA_LOCK = 64;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CPU_CLOCK) / (LINES * CYCLES_PER_LINE); }
    double pixelAspect() const override { return 0.5 * 8.0 / 7.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override { return disk; }
    void diskEject() override { disk.clear(); diskDirty = false; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;
    std::string keyboardDisplay() override { return alphaLock ? "ALPHA LOCK" : ""; }

    // Tms9900Bus
    uint16_t read16(uint16_t a) override;
    void write16(uint16_t a, uint16_t v) override;
    // The RS232 card (CRU >1300): its DSR ROM and the first TMS9902 (RS232/1)
    // go to the WiFi modem. Plugged in while the modem is on.
    bool hasSerialPort() const override { return true; }
    int cruIn(uint16_t bit) override;
    void cruOut(uint16_t bit, int v) override;

    // test access
    Tms9900& cpuForTest() { return cpu; }
    uint16_t peek16(uint16_t a);
    std::string debugInfo();
    void runCycles(int n);
    // A blank single-sided disk with a volume header (90K) or double-sided (180K).
    static std::vector<uint8_t> makeDisk(bool doubleSided, const std::string& name);

private:
    static constexpr int CYCLES_PER_LINE = 191;
    Tms9900 cpu;
    int model = MODEL_99_4A;
    std::vector<uint8_t> romAll;              // both models' ROM sets
    const uint8_t* rom = nullptr;             // 8K console ROM
    const uint8_t* grom = nullptr;            // 24K console GROM
    const uint8_t* dsr = nullptr;             // 8K disk DSR
    uint8_t scratch[256] = {};
    std::vector<uint8_t> exp32k;              // >2000-3FFF then >A000-FFFF
    V9938 vdp;
    Sn76489 snd;
    void powerOn();
    void step(int c);

    // GROMs
    uint16_t gromAddr = 0;
    uint8_t gromBuf = 0;
    bool gromLow = false;
    uint8_t gromByte(uint16_t a) const;

    // Cartridge
    std::vector<uint8_t> cartRom;             // 8K banks
    std::vector<uint8_t> cartGrom;            // from >6000
    std::vector<uint8_t> cartRam;             // MiniMemory: 4K at >7000
    int cartBank = 0;
    bool cartInverted = false;
    bool cartHasRom = false, cartHasRom2 = false, cartHasGrom = false;
    bool loadZip(const uint8_t* data, size_t len, std::string& err);
    void addCartPart(int kind, const uint8_t* d, size_t n);   // 0 ROM, 1 ROM2, 2 GROM, 3 banked, 4 banked inverted
    void clearCart();

    // TMS9901
    bool clockMode = false;
    uint16_t intMask = 0;
    uint16_t clockReg = 0, decrementer = 0, clockRead = 0;
    bool timerInt = false;
    int timerFrac = 0;
    uint16_t pOut = 0xFFFF, pDir = 0;         // P0-P15
    bool p(int n) const { return (pDir >> n) & 1 ? (pOut >> n) & 1 : true; }
    int keyColumn() const { return (p(2) ? 1 : 0) | (p(3) ? 2 : 0) | (p(4) ? 4 : 0); }
    int psiIn(int bit);
    void updateInt();

    // keyboard and joysticks: matrix[column] bits, 1 = pressed
    uint8_t matrix[8] = {};
    bool alphaLock = true;
    uint8_t joy = 0, joy2 = 0;

    // Disk controller (CRU >1100) and its FD1771
    bool dsrOn = false, waitEnable = false;
    int motorCycles = 0;
    int driveSel = 0;                         // bits 0-2: DSK1-3
    int side = 0;
    std::vector<uint8_t> disk;                // DSK1, a sector dump (V9T9)
    // RS232 card
    std::vector<uint8_t> rsDsr;               // 4K DSR ROM
    bool rsDsrOn = false;
    bool rsCard() const { return serial.enabled && !rsDsr.empty(); }
    struct Tms9902 {
        uint8_t ctrl = 0, interval = 0, xbr = 0, rbr = 0;
        uint16_t rdr = 0, xdr = 0;
        bool ldctrl = true, ldir = true, lrdr = true, lxdr = true, rts = false, brk = false;
        bool rbrl = false, rienb = false, xbienb = false, timenb = false, dscenb = false;
        int32_t rxTime = 0;
    } uart;
    int uartIn(int n) const;
    void uartOut(int n, int v);
    void uartTick(int c);
    bool diskDirty = false;
    struct Fdc {
        uint8_t status = 0, track = 0, sector = 0, data = 0, cmd = 0;
        int headTrack = 0;
        int stepDir = 1;
        int mode = 0;                         // 0 idle, 1 read, 2 write, 3 write track, 4 read address
        uint8_t buf[6400] = {};
        int idx = 0, len = 0;
        int idSector = 0;
        bool intrq = false;
    } fdc;
    uint8_t fdcRead(int reg);
    void fdcWrite(int reg, uint8_t v);
    void fdcCommand(uint8_t c);
    void fdcEnd(uint8_t status);
    long sectorIndex(int trk, int sd, int sec) const;
    int diskSides() const { return disk.size() >= 2 * 92160 ? 2 : 1; }
    void finishWriteTrack();
    bool ready() const { return !disk.empty() && (driveSel & 1); }

    // sound output
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    int sndFrac = 0, sampleFrac = 0;
    long sampleAcc = 0; int sampleCount = 0;
    int lineCycles = 0;
};
