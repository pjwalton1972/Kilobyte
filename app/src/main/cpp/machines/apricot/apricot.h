// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// ACT Apricot PC / Xi (1983): 8086 at 5 MHz with an 8089 I/O processor doing
// the floppy DMA, 768K (256K and a 512K card), an HD6845 drawing 80 x 25 characters whose 10 x 16
// bitmaps live in RAM (800 x 400, green, with highlight, reverse, underline
// and strike-through) or 16-pixel graphics cells, an 8259, an 8253, an 8255,
// a Z80 SIO (keyboard on channel B), an SN76489 and a WD2797 with two 3.5-inch
// Sony drives. Disks are APRIDISK (.DSK) images or raw sector images.
#pragma once
#include "../../core/machine.h"
#include "../../core/i8088.h"
#include "../../core/i8089.h"
#include <string>
#include <vector>

class Apricot : public Machine, public Bus8088, public Bus8089 {
public:
    // SIO channel A (the RS-232 port) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // rom: the 16K boot ROM (even/odd chips interleaved)
    Apricot(const uint8_t* rom, size_t romLen);

    static constexpr int W = 800, H = 400, SCREEN_H = 400;
    static constexpr int CLOCK = 5000000;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    double pixelAspect() const override { return 0.667; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: the keyboard's make codes (row * 8 + column, 1-0x60).
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    void setMouse(int dx, int dy, int buttons) override { mouseDx += dx; mouseDy += dy; mouseButtons = buttons; }
    bool hasMouse() const override { return true; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override;
    void diskEject() override;
    std::vector<uint8_t> takeHardDisk() override { hdDirty = false; return hd; }
    void removeHardDisk() override { hd.clear(); hdDirty = false; }
    std::string keyboardDisplay() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int, int) override {}
    int getOption(int id) const override;

    // Bus8088
    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    bool intr() override;
    uint8_t inta() override;
    // Bus8089: the IOP sees the same memory and I/O
    uint8_t iopRead(uint32_t a) override { return read(a); }
    void iopWrite(uint32_t a, uint8_t v) override { write(a, v); }
    uint8_t iopIn(uint16_t p) override { return ioRead(p, false); }
    void iopOut(uint16_t p, uint8_t v) override { out(p, v); }
    void iopSintr(int ch, bool level) override { pic.setIr(ch, level); }

    // test access
    I8088& cpuForTest() { return cpu; }
    uint8_t peek(uint32_t a) { return read(a); }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string screenText();
    bool loadDrive(int d, const uint8_t* data, size_t len, std::string& err);

private:
    I8088 cpu;
    I8089 iop;
    static constexpr uint32_t RAM_SIZE = 0xC0000;            // 768K: 256K on the board, a 512K card at 40000h
    std::vector<uint8_t> ram = std::vector<uint8_t>(RAM_SIZE);
    uint8_t screen[0x1000] = {};
    uint8_t rom[0x4000];
    uint32_t fb[W * H];
    int64_t cycles = 0;
    int frames = 0;
    uint8_t ioRead(uint16_t port, bool cpuSide);

    // ---- 8259
    struct Pic {
        uint8_t irr = 0, isr = 0, imr = 0xFF, icw1 = 0, vec = 0, icwStep = 0, lines = 0;
        bool readIsr = false, aeoi = false;
        void write(int a, uint8_t v);
        uint8_t read(int a) const { return a ? imr : (readIsr ? isr : irr); }
        void setIr(int n, bool level);
        int pending() const;
        uint8_t ack();
    } pic;

    // ---- 8253: channel 0 at 250 kHz is the tick (IR6); 1 and 2 clock the SIO
    struct PitCh {
        uint16_t count = 0, reload = 0, latch = 0;
        uint8_t mode = 0, rw = 3;
        bool lowNext = true, readLow = true, latched = false, out = false, loaded = false;
    } pit[3];
    void pitWrite(int a, uint8_t v);
    uint8_t pitRead(int a);
    void pitTick(int ch, int n);
    int pitAcc = 0;

    // ---- 8255
    uint8_t ppiA = 0, ppiB = 0, ppiC = 0, ppiCtrl = 0x9B;
    bool videoMode() const { return ppiB & 0x10; }
    bool displayOn() const { return !(ppiB & 0x08); }

    // ---- Z80 SIO: channel A (RS-232: the WiFi modem), channel B (keyboard)
    struct SioCh {
        uint8_t wr[8] = {};
        uint8_t ptr = 0;
        uint8_t rx[3] = {}; int rxN = 0;
        bool txEmpty = true, txIp = false, rxFirst = true, extIp = false;
        int txBusy = 0; int txByte = -1;
    } sio[2];
    uint8_t sioIus = 0;      // in-service sources (bit per priority level)
    int sioPending() const;  // the highest pending source (0 = A rx ... 5 = B ext), or -1
    uint8_t sioVector(int src) const;
    void sioWrite(int ch, bool ctrl, uint8_t v);
    uint8_t sioRead(int ch, bool ctrl);
    void sioUpdate();
    uint8_t sioAck();

    // ---- keyboard (high level): make/break codes over the serial line at 7800 baud
    std::vector<uint8_t> kbOut;     // bytes waiting to go to the SIO
    bool mouseOn = false;
    int mouseDx = 0, mouseDy = 0, mouseButtons = 0, mouseLastB = 0;
    void mouseStep();
    int kbTimer = 0, rsTimer = 0;
    bool keys[0x80] = {};
    void kbCommand(uint8_t b);
    std::string typeQueue;
    int typeTimer = 0, typeKey = -1, typeShift = 0;
    void typeStep();
    bool charKey(char ch, int& key, bool& shift);

    // ---- SN76489
    struct Psg {
        uint8_t latch = 0, vol[4] = {15, 15, 15, 15};
        uint16_t period[4] = {}, lfsr = 0x4000;
        double phase[4] = {};
        bool out[4] = {};
    } psg;
    void psgWrite(uint8_t v);
    double psgSample();

    // ---- HD6845
    uint8_t crtcSel = 0, crtc[18] = {};
    void render();
    bool displayEnable();

    // ---- WD2797 and two drives
    struct Disk {
        bool loaded = false, changed = false, raw = false;
        int cyls = 0, heads = 0, spt = 0;
        std::vector<uint8_t> data;     // cyl, head, sector order, 512 bytes each
        std::vector<uint8_t> comment;
    } disks[2];
    static bool parseDisk(Disk& d, const uint8_t* b, size_t n);
    static std::vector<uint8_t> writeApridisk(const Disk& d);
    struct Fdc {
        uint8_t status = 0, track = 0, sector = 1, data = 0, cmd = 0;
        int drive = 0, side = 0, pos[2] = {0, 0}, dir = 1;
        bool busy = false, drq = false, intrq = false, type1 = true, sel = false;
        int phase = 0;                 // 0 idle, 1 waiting to start, 2 transferring
        int64_t when = 0;              // next event (cycle)
        int idx = 0, len = 0;
        bool writing = false, multi = false;
        std::vector<uint8_t> buf;
        int bufSector = -1;
    } fdc;
    void fdcCommand(uint8_t v);
    void fdcTick();
    void fdcDone(uint8_t st);
    uint8_t fdcRead(int reg);
    void fdcWrite(int reg, uint8_t v);
    void setIntrq(bool v);
    void setDrq(bool v);
    Disk* curDisk() { return fdc.sel && disks[fdc.drive].loaded ? &disks[fdc.drive] : nullptr; }
    int sectorOffset(const Disk& d, int cyl, int head, int sec) const;
    int byteT() const { return 64; }

    // ---- the keyboard's MicroScreen: 2 lines of 40 characters
    uint8_t lcd[80] = {};
    int lcdPos = 0;
    bool lcdOn = true, lcdCursor = false, lcdClock = false;
    void lcdByte(uint8_t b);
    std::string lcdText() const;

    // ---- Winchester controller (Xi): WD1010, 8K buffer, LS259 latch; drive 0 from the image
    std::vector<uint8_t> hd;           // raw, 512-byte sectors, 16 a track
    bool hdDirty = false;
    int hdHeads = 4;
    bool hdPresent() const { return !hd.empty(); }
    int hdCyls() const { return int(hd.size() / (size_t(hdHeads) * 16 * 512)); }
    struct Wd {
        uint8_t error = 0, precomp = 0, count = 0, sector = 0, sdh = 0, status = 0, cmd = 0;
        uint16_t cyl = 0;
        int drivePos = 0, lastHead = 0, lastSector = 0;
        bool intrq = false;
        int phase = 0;                 // 0 idle, 1 seeking, 2 waiting for the buffer (read), 3 waiting for the buffer (write)
        int64_t when = 0;
        uint8_t latch = 0;
        uint8_t buf[0x2000] = {};
        int ptr = 0;
    } wd;
    uint8_t hdRead(uint16_t port);
    void hdWrite(uint16_t port, uint8_t v);
    void wdTick();
    void wdEnd();
    void wdSetIntrq(bool v);
    bool wdReady() const { return hdPresent() && ((wd.latch >> 3) & 1) && !((wd.latch >> 7) & 1); }
    int wdHead() const { return wd.latch & 7; }
    int wdLba(int sector) const;
    void wdLatch(int bit, bool v);

    double sampleAcc = 0, dcIn = 0, dcOut = 0;
    void powerOn();
};
