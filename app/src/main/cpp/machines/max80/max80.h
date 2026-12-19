// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// LOBO MAX-80 (1982): Z80 at 5.07 MHz, 128K of RAM banked in 32K chunks by
// a Z80 PIO, a 4K I/O block that can sit at any 4K boundary (boot ROM,
// keyboard matrix, devices, 2K of video RAM and 2K of programmable font RAM),
// an HD46505 CRTC giving 80 x 24 text in 8 x 9 cells, an MB8876 floppy
// controller with 5.25- and 8-inch drive connectors (disks as .IMD images),
// a 61 Hz tick interrupt, an MSM5832 clock chip, a beeper and a Centronics
// printer port.
//
// The device logic follows Fletto's MIT-licensed lobo_max80 emulator
// (github.com/fletto2/lobo_max80), read from Lobo's boot ROM source, BIOS,
// Technical Reference Manual and schematics.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include <string>
#include <vector>

class Max80 : public Machine, public Z80Bus {
public:
    // The SIO's channel A (serial port A) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // rom: the 512-byte boot ROM (E12).
    Max80(const uint8_t* rom, size_t romLen);

    static constexpr int W = 672, H = 240;
    static constexpr int CLOCK = 5066667;           // 15.2 MHz / 3
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 60.0; }
    double pixelAspect() const override { return 0.5; }
    void displayArea(int* r) const override { r[0] = 16; r[1] = 6; r[2] = 640; r[3] = 228; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: row * 8 + bit of the matrix at block+800h. Row 6: ENTER 48, BKSP 49,
    // BREAK 50, UP 51, DOWN 52, LEFT 53, RIGHT 54, SPACE 55. Row 7: SHIFT 56,
    // F1-F4 57-60, ESC 61, CTRL 63.
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override;
    void diskEject() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override { (void)id; (void)value; }
    int getOption(int id) const override;

    // Z80Bus
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t) override { return 0xFF; }
    void out(uint16_t, uint8_t) override {}

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string screenText() const;
    bool loadDrive(int d, const uint8_t* data, size_t len, std::string& err);
    // An empty .IMD: an unformatted disk that FORMAT prepares.
    static std::vector<uint8_t> blankImd();

    // Drive B (drive 0 is A, the one load() and diskImage() use)
    int floppyDrives() const override { return 2; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override;
    bool driveLoaded(int d) const override { return d >= 0 && d < 2 && disks[d].loaded; }
    bool driveModified(int d) const override { return d >= 0 && d < 2 && disks[d].changed; }
    void driveEject(int d) override;

private:
    Z80 cpu;
    uint8_t rom[512];
    uint8_t ram[4][0x8000];
    uint8_t video[2048], font1[1024], font2[1024];
    uint32_t fb[W * H];
    uint64_t base = 0;         // T-states before this frame's cpu.t
    uint64_t now() const { return base + uint64_t(cpu.t); }
    uint64_t ticks = 0;        // tick interrupts so far
    int frames = 0;

    uint8_t vlatch = 0, pioA = 0, pioB = 0, pioMask[2] = {}, pioMpend[2] = {};
    uint8_t crtc[18] = {}, crtcIdx = 0;
    bool tickFlag = false;
    uint8_t dipsw = 1;
    uint8_t keys[8] = {}, typed[8] = {};

    uint8_t* ramAt(uint16_t a) { return &ram[(a & 0x8000) ? (pioA >> 6) & 3 : (pioA >> 4) & 3][a & 0x7FFF]; }
    uint8_t* window(int off);
    uint8_t ioRead(int off);
    void ioWrite(int off, uint8_t v);
    uint8_t glyphRow(uint8_t b, int r) const;
    void render();

    // ---- MB8876 floppy controller and the drives
    struct Sector { uint8_t id = 0, deleted = 0, missing = 0, bad = 0; std::vector<uint8_t> data; };
    struct Track { bool present = false, mfm = false, fast = false; int cylId = 0, headId = 0, rot = 0; std::vector<Sector> sec; };
    static constexpr int MAXCYL = 84;
    struct Disk {
        bool loaded = false, wprot = false, one = false, changed = false;
        Track trk[MAXCYL][2];
    } disks[2];
    static bool parseImd(Disk& d, const uint8_t* b, size_t n);
    static bool parseDmk(Disk& d, const uint8_t* b, size_t n);
    static std::vector<uint8_t> writeImd(const Disk& d);

    struct Fdc {
        uint8_t status = 0, track = 0, sector = 0, data = 0;
        int drive = -1, side = 0, dd = 0, eight = 0;
        int pos[4] = {};
        int dir = 1;
        bool busy = false, drq = false, intrq = false, type1 = false, headLoaded = false;
        uint8_t* buf = nullptr;
        int len = 0, idx = 0, writing = 0, multi = 0, lost = 0;
        int wtrack = 0, wtDrive = -1, wdel = 0;
        uint64_t deadline = 0, drqAt = 0;
        int raPend = 0; uint8_t raVal = 0;
        int fi = 0, d8 = 0; uint8_t t1err = 0;
        int sideCmp = -1;
        Sector* cur = nullptr;
        uint64_t fiIndex = 0;
        uint8_t idbuf[6] = {};
    } fdc;
    uint64_t motorUntil = 0;
    int trkPend = -1, secPend = -1;
    uint64_t trkAt = 0, secAt = 0;
    std::vector<uint8_t> trackbuf = std::vector<uint8_t>(12500);

    int byteT() const { return (fdc.dd ? CLOCK / 62500 : CLOCK / 31250) * (fdc.eight ? 1 : 2); }
    int revT() const { return fdc.eight ? CLOCK / 6 : CLOCK / 5; }
    uint64_t regCommitT() const { return uint64_t(fdc.dd ? 4 : 8) * CLOCK / (fdc.eight ? 2000000 : 1000000); }
    void regCommit(bool all);
    Disk* curDisk() { return fdc.drive >= 0 && fdc.drive < 2 && disks[fdc.drive].loaded ? &disks[fdc.drive] : nullptr; }
    Track* curTrack();
    int trackBytes() const;
    void trackFromStream(Track& t, const uint8_t* b, int n);
    int streamFromTrack(const Track* t, uint8_t* b, int max);
    void fdcDone(uint8_t status);
    bool onConnector();
    bool turning();
    bool fdcReady();
    void type1Status();
    Sector* findSector();
    void startSector();
    void fdcCommand(uint8_t cmd);
    void byteDone(bool lost);
    void fdcTick();
    uint8_t fdcRead(int reg);
    void fdcWrite(int reg, uint8_t v);
    void mlatchWrite(uint8_t v);

    // ---- MSM5832 clock chip on the PIO
    uint8_t rtcReg[13] = {};
    bool rtcSet = false;
    uint64_t rtcSec = 0;
    void rtcTick();
    int rtcDays() const;
    void rtcSync();
    uint8_t rtcRead();
    void pioWrite(int reg, uint8_t v);
    uint8_t pioRead(int reg);

    // ---- Z80 SIO (registers only, nothing plugged in)
    uint8_t sioPtr[2] = {}, sioWr2 = 0, sioWr3A = 0, sioRx = 0;
    bool sioRxAvail = false;

    // ---- beeper: about 1953 Hz for 3-4 ticks after any write to block+7F8h
    uint64_t beepEnd = 0;
    double sampleAcc = 0, phase = 0;

    // ---- typing
    std::string typeQueue;
    int typePhase = 0;
    bool typeDown = false;
    bool keyFor(int ch, int& row, int& bit, bool& shift, bool& ctrl) const;
    void typeStep();
    void powerOn();
};
