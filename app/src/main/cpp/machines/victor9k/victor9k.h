// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Victor 9000 / ACT Sirius 1: 8088 at 5 MHz, an HD6845 drawing 80 x 25
// characters whose 10 x 16 cell bitmaps live in RAM (800 x 400 on the green
// screen), an 8259, an 8253, three 6522s, and the keyboard's own 8021 MCU
// (run from its ROM). The floppy controller is the real design: three more
// 6522s, the 8048 speed control processor (SCP, from its ROM) and the GCR
// read/write logic with its decode ROM, reading variable-speed GCR tracks
// built from .IMG sector images; byte-ready reaches the 8088's TEST pin.
#pragma once
#include "../../core/machine.h"
#include "../../core/i8088.h"
#include "../../core/via6522.h"
#include "../../core/mcs48.h"
#include <memory>
#include <string>
#include <vector>

class Victor9k : public Machine, public Bus8088 {
public:
    // The 7201's channel A (serial port A) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: BIOS (8K), floppy GCR ROM (2K), SCP 8048 ROM (1K), keyboard 8021 ROM (1K)
    Victor9k(const uint8_t* roms, size_t romLen);

    static constexpr int W = 800, H = 400;
    static constexpr int CLOCK = 5000000;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 72.0; }
    double pixelAspect() const override { return 0.667; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: row * 8 + bit of the keyboard matrix (rows Y0-Y12).
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override;
    void diskEject() override { if (!disk.empty()) { disk.clear(); tracks.clear(); } else hdd.clear(); }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override { (void)id; (void)value; }
    int getOption(int id) const override;

    // Bus8088
    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    uint8_t in(uint16_t) override { return 0xFF; }
    void out(uint16_t, uint8_t) override {}
    bool intr() override;
    uint8_t inta() override;

    // test access
    I8088& cpuForTest() { return cpu; }
    uint8_t peek(uint32_t a) { return read(a); }

private:
    I8088 cpu;
    static constexpr uint32_t RAM_SIZE = 0x80000;                 // 512K
    std::vector<uint8_t> ram = std::vector<uint8_t>(RAM_SIZE);
    uint8_t vram[0x1000] = {};
    uint8_t rom[0x2000], gcrRom[0x800], scpRom[0x400], kbRom[0x400];
    uint32_t fb[W * H];
    int frames = 0;
    int64_t cycles = 0;

    // ---- 8259 PIC
    struct Pic {
        uint8_t irr = 0, isr = 0, imr = 0xFF, icw1 = 0, vec = 0, icwStep = 0, lastIr = 0;
        bool readIsr = false;
        void write(int a, uint8_t v);
        uint8_t read(int a) const;
        void setIr(int n, bool level);
        int pending() const;
        uint8_t ack();
    } pic;

    // ---- 8253 PIT (channel 2 drives the timer interrupt)
    struct PitCh {
        uint16_t count = 0, reload = 0, latch = 0;
        uint8_t mode = 0, rw = 3;
        bool lowNext = true, readLow = true, latched = false, out = false, loaded = false;
    } pit[3];
    void pitWrite(int a, uint8_t v);
    uint8_t pitRead(int a);
    int pitAcc = 0;
    void pitTick(int ch, int n);

    // ---- 6845 CRTC
    uint8_t crtcSel = 0, crtc[18] = {};
    void render();

    // ---- VIAs: 1 (IEEE / printer), 2 (keyboard, brightness), 3 (user), 4-6 (floppy)
    Via6522 via1, via2, via3, via4, via5, via6;
    int viaAcc = 0;
    bool vsync = false;
    void updateIrqs();

    // ---- keyboard (8021)
    std::unique_ptr<Mcs48> kbCpu;
    double kbAcc = 0;
    uint8_t kbP1 = 0xFF, keyLatch = 0;
    bool y12 = true, kbrdy = true, kbdata = true;
    bool keys[13 * 8] = {};
    bool kbackctl = false;
    bool kbT1();

    // ---- floppy: SCP (8048), drives, GCR logic
    std::unique_ptr<Mcs48> scp;
    double scpAcc = 0;
    bool scpReset = true;
    uint8_t scpP1 = 0, scpP2 = 0xFF, da[2] = {0, 0};
    double tachPhase[2] = {0, 0};
    bool tach[2] = {false, false};
    bool motor[2] = {false, false};
    int cyl[2] = {0, 0};
    uint8_t stPhase[2] = {0, 0};
    int side = 0, drive = 0;
    std::vector<uint8_t> disk;                     // the .IMG sector image (drive A)
    bool diskDirty = false;
    struct Track { std::vector<uint8_t> bits; bool dirty = false; };
    std::vector<Track> tracks;                     // [side * 80 + cyl], built on demand
    Track& track(int s, int c);
    void flushTracks();
    uint32_t bitPos = 0;                           // position on the current track (cells)
    int bitAcc = 0;
    uint16_t shift = 0, shiftWrite = 0;
    int bitCounter = 0, syncBitCounter = 0, syncByteCounter = 0;
    uint8_t gcrE = 0;
    uint16_t gcrI = 0;
    bool brdy = true, syncLine = true, synLine = true, lbrdy = true;
    void fdcBits(int n);
    void fdcViaInputs();
    void stepper(int d, uint8_t phases);

    // ---- hard disk: DMA interface board + Xebec S1410 (SASI), target 0
    std::vector<uint8_t> hdd;
    bool hddDirty = false;
    enum HdPhase { HD_FREE, HD_SELECTED, HD_COMMAND, HD_DATA_IN, HD_DATA_OUT, HD_STATUS, HD_MESSAGE } hdPhase = HD_FREE;
    uint8_t hdCtrl = 0, hdData = 0, hdBus = 0, hdStatus = 0;
    uint32_t hdDma = 0;
    bool hdIrq = false;
    uint8_t hdCmd[10] = {};
    int hdCmdLen = 0, hdCmdPos = 0;
    std::vector<uint8_t> hdBuf;
    size_t hdPos = 0;
    uint32_t hdLba = 0;
    uint8_t hdSense = 0;
    uint8_t hdRead(uint32_t off);
    void hdWrite(uint32_t off, uint8_t v);
    void hdEnter(HdPhase p);
    void hdExecute();
    void hdDataDone();

    // ---- sound (the CVSD codec isn't emulated; silence)
    // uPD7201 at E0040 (A0: channel B, A1: control), polled
    uint8_t mpscWr[2][8] = {}, mpscPtr[2] = {}, mpscRx = 0;
    bool mpscRxAvail = false;
    int mpscRxTimer = 0;
    uint8_t mpscRead(int r);
    void mpscWrite(int r, uint8_t v);
};
