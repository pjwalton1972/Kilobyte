// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Apple IIGS (ROM 03, 1989): a 65C816 at 2.8 MHz with the Mega II (the Apple
// IIe on a chip) for the classic video modes and slow I/O, the FPI memory
// controller with its shadowing of video memory into banks $E0/$E1, the VGC's
// super hi-res modes, the Ensoniq DOC 5503 wavetable synthesiser with 64K of
// sound RAM, the ADB microcontroller for keyboard and mouse (emulated at the
// command level) and the clock chip with its battery RAM.
// 4 MB of fast RAM in banks $00-$3F plus the 128K of slow RAM in $E0/$E1.
// Disks: an emulator SmartPort card in slot 7 (trapped through WDM) serves
// ProDOS-order images of any size (.po, .2mg, .hdv, ProDOS .dsk): unit 1 is the
// disk image, unit 2 the hard disk. 5.25-inch disks also go in a Disk II
// interface on slot 6 (DOS 3.3 and copy-protected .dsk/.nib/.woz).
#pragma once
#include "../../core/machine.h"
#include "../../core/w65c816.h"
#include "../../core/z8530.h"
#include <string>
#include <vector>

class AppleIIgs : public Machine, public Bus65816 {
public:
    // The modem port (port 2, SCC channel B) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    // roms: the 256K ROM 03 (banks $FC-$FF), then the 4K character generator.
    AppleIIgs(const uint8_t* roms, size_t len);

    static constexpr int BX = 32, BY = 16;
    static constexpr int W = 640 + 2 * BX, H = (200 + 2 * BY) * 2;
    static constexpr int MASTER = 14318180;                  // 14.318 MHz master clock
    static constexpr int LINE_TICKS = 910, LINES = 262, FRAME_TICKS = LINE_TICKS * LINES;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(MASTER) / FRAME_TICKS; }
    // 640 x 400 shown 4:3, as on the AppleColor RGB monitor.
    double pixelAspect() const override { return 5.0 / 6.0; }
    void displayArea(int* r) const override { r[0] = BX; r[1] = BY * 2; r[2] = 640; r[3] = 400; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys are ADB key codes (0x00 'A' ... 0x7E up); 0x7F is the Reset key.
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    void setMouse(int dx, int dy, int buttons) override;
    bool hasMouse() const override { return true; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override;
    void diskEject() override;
    std::vector<uint8_t> takeHardDisk() override;
    void removeHardDisk() override;
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override;
    // A new, empty ProDOS volume of the given size, ready to attach as the hard disk.
    static std::vector<uint8_t> makeHardDisk(int megabytes, const std::string& name);
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Bus65816
    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    void idle() override { tick(speedFast() ? FAST : SLOW); }
    bool wdm(uint8_t sig) override;

    // test access
    W65C816& cpuForTest() { return cpu; }
    uint8_t peek(uint32_t a) { return memRead(a); }
    void typeForTest(const std::string& s) { typeQueue += s; }
    int stepForTest();
    std::string debugInfo();
    bool typing() const { return !typeQueue.empty(); }

private:
    W65C816 cpu;
    static constexpr int FAST = 5, SLOW = 14;                // master ticks per cycle
    static constexpr uint32_t RAM_BANKS = 64;                // 4 MB of fast RAM

    std::vector<uint8_t> fast = std::vector<uint8_t>(RAM_BANKS << 16);
    std::vector<uint8_t> slow = std::vector<uint8_t>(0x20000);
    std::vector<uint8_t> rom = std::vector<uint8_t>(0x40000);
    uint8_t chr[4096] = {};
    uint8_t slot7rom[256] = {};

    // Mega II / FPI state
    uint16_t statereg = 0x20D;      // $C068 plus PREWRITE (0x100), WRDEFRAM (0x200), INTC8ROM (0x400)
    uint8_t shadow = 0, speed = 0x80, slotRom = 0, newVideo = 0x41, textColour = 0xF0;
    uint8_t clockCtl = 0, clockData = 0;
    bool store80 = false, col80 = false, altchar = false, textMode = true, mixed = false, hires = false;
    bool an3 = true, mono = false;
    enum : uint16_t { ST_INTCX = 1, ST_ROMBANK = 2, ST_LCBANK2 = 4, ST_RDROM = 8, ST_RAMWRT = 0x10, ST_RAMRD = 0x20,
                      ST_PAGE2 = 0x40, ST_ALTZP = 0x80, ST_PREWRITE = 0x100, ST_WRDEFRAM = 0x200, ST_INTC8ROM = 0x400 };
    bool st(uint16_t f) const { return statereg & f; }
    bool speedFast() const;
    bool ioLc() const { return !(shadow & 0x40); }

    uint8_t memRead(uint32_t a);
    void memWrite(uint32_t a, uint8_t v);
    bool slowAccess = false;
    uint32_t bank0(uint16_t off, bool write) const;
    uint8_t lcRead(int bank, uint16_t off);
    void lcWrite(int bank, uint16_t off, uint8_t v);
    void shadowWrite(uint32_t phys, uint8_t v);
    uint8_t cxRead(int bank, uint16_t off);
    uint8_t ioRead(uint8_t reg);
    void ioWrite(uint8_t reg, uint8_t v);
    void lcSwitch(uint8_t reg, bool isWrite);
    uint8_t floatingBus();

    // Timing
    uint64_t ticks = 0;                 // master clock
    int frameTick = 0;                  // position in the frame
    int vline = 0;
    uint64_t frames = 0;
    bool frameDone = false;
    void tick(int n);
    void endOfLine();
    int qsecCount = 0, secCount = 0;

    // Interrupts
    uint8_t c041 = 0, c046 = 0, c023 = 0;
    void updateIrq();

    // ADB microcontroller
    enum { ADB_IDLE, ADB_IN_CMD, ADB_SENDING };
    int adbState = ADB_IDLE;
    uint8_t adbCmd = 0, adbCmdData[16] = {}, adbData[16] = {}, adbRam[256] = {};
    int adbCmdLen = 0, adbCmdSoFar = 0, adbDataPending = 0;
    uint8_t adbIntByte = 0, adbMode = 0, c027 = 0, c025 = 0;
    int kbdDevAddr = 2, mouseDevAddr = 3, kbdCtlAddr = 2, mouseCtlAddr = 3;
    uint16_t kbdReg3 = 0x602;
    uint8_t kbdReg0[16] = {};
    int kbdReg0Pos = 0;
    uint8_t kbdBuf[8] = {};
    int kbdBuffered = 0, kbdReadNoUpdate = 0;
    bool keyDown = false, hardKeyDown = false;
    int keyCodeDown = 0;
    uint64_t repeatAt = 0;
    int repeatDelay = 30, repeatRate = 4;
    bool keyIsDown[128] = {};
    bool capsLock = false;
    void adbWriteC026(uint8_t v);
    uint8_t adbReadC026();
    void adbDoCmd();
    void adbSend(int n, const uint8_t* b);
    void adbSend1(uint8_t b) { adbSend(1, &b); }
    void adbResponse(int n, uint32_t v);
    void adbSetConfig(uint8_t a, uint8_t b, uint8_t c);
    void keyEvent(int code, bool up);
    void kbdTalkReg0();
    uint8_t readC000();
    uint8_t accessC010();
    int mouseDx = 0, mouseDy = 0, mouseButton = 0, mouseSentButton = 0;
    bool mouseCoordY = false;
    bool mouseValid() const;
    uint8_t readC024();
    void adbReset();

    // Joystick and paddles
    uint8_t joy = 0;
    uint64_t paddleStart = 0;

    // Clock chip and battery RAM
    uint8_t bram[256] = {};
    int clkMode = 0, clkReg = 0;
    bool clkRead = false;
    uint32_t clkTime = 0;
    void clockCommand();
    uint32_t nowSeconds() const;

    // Speaker and the Sound GLU / DOC 5503
    bool speaker = false;
    uint8_t docRam[0x10000] = {};
    uint8_t gluCtl = 0, gluSaved = 0;
    uint16_t gluPtr = 0;
    struct Osc {
        uint16_t freq = 0;
        uint8_t vol = 0, data = 0x80, ptr = 0, ctl = 1, size = 0;
        uint32_t acc = 0;
        bool irqPend = false, prevHalt = true;
    };
    Osc osc[32];
    int oscCount = 1;
    uint8_t docE0 = 0xFF;
    bool docIrq = false;
    Z8530 scc;                          // $C038-$C03B: the two serial ports
    uint64_t docTick = 0;               // master tick the DOC has been run to
    int32_t docOut = 0;
    int docSlot = 0;
    void docRun();
    void docRound();
    uint8_t docReadReg(uint8_t r);
    void docWriteReg(uint8_t r, uint8_t v);
    void docUpdateIrq();
    // audio
    int16_t* audioOut = nullptr;
    int audioMax = 0, audioCount = 0;
    double samplePos = 0;
    int64_t spkAcc = 0;
    int spkN = 0;
    float dcIn = 0, dcOut = 0;
    void audioTick(int n);

    // Video
    uint32_t fb[W * H];
    bool flashOn = false;
    int flashCount = 0;
    uint8_t border = 0;
    uint32_t palette16[16];
    void renderLine(int line);
    void renderClassic(int line, uint32_t* out);
    void renderShr(int line, uint32_t* out);
    uint16_t textAddr(int row, int col, bool page2) const;
    uint16_t hiresAddr(int line, int col, bool page2) const;
    uint8_t mainVid(uint16_t a) const { return slow[a]; }
    uint8_t auxVid(uint16_t a) const { return slow[0x10000 | a]; }

    // SmartPort (slot 7): unit 1 = disk image, unit 2 = hard disk
    struct Volume {
        std::vector<uint8_t> data;       // the whole file (a 2MG header is kept)
        size_t offset = 0;                // where the blocks start
        bool loaded = false, writeProtected = false, dirty = false;
        std::vector<uint8_t> chunkDirty;  // 64K chunks written since the last flush
        uint32_t blocks() const { return loaded ? uint32_t((data.size() - offset) / 512) : 0; }
    };
    Volume vols[2];
    Volume* unitVolume(int unit);
    bool smartPortCard() const { return vols[0].loaded || vols[1].loaded; }
    bool setVolume(int u, const uint8_t* data, size_t len, const std::string& ext, std::string& err);
    int blockRead(int unit, uint32_t block, uint32_t buf);
    int blockWrite(int unit, uint32_t block, uint32_t buf);
    void smartPortCall();
    void prodosCall();
    void bootCall();
    uint8_t peekBank0(uint16_t a) { return memRead(a); }

    // Disk II on slot 6 (5.25-inch images)
    struct Drive525 {
        bool loaded = false, writeProtected = false, dirty = false;
        int format = 0;
        std::vector<std::vector<uint8_t>> tracks;
        int8_t tmap[160];
        std::vector<uint8_t> original;
        int halfTrack = 0;
        uint32_t bitPos = 0;
    };
    Drive525 drv[2];
    int curDrive = 0, phases = 0;
    bool motorOn = false, q6 = false, q7 = false;
    int64_t motorOffAt = -1;
    uint64_t diskCycle = 0;               // in 1 MHz cycles
    uint8_t latch = 0, writeReg = 0, pendBits = 0;
    int holdBits = 0;
    uint32_t noise = 0x12345678;
    uint8_t iwmMode = 0, handshake = 0;
    uint8_t c031 = 0;
    uint64_t usecs() const { return ticks / SLOW; }
    uint8_t diskIo(int reg, bool isWrite, uint8_t v);
    void diskAdvance();
    void diskBit();
    void stepHead();
    const std::vector<uint8_t>* currentTrack();
    bool insert525(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err);
    std::vector<uint8_t> image525(int d);

    // Typing (tests and paste)
    std::string typeQueue;
    int typeTimer = 0, typeState = 0, typeCode = -1;
    bool typeShift = false;
    void typeStep();

    void powerOn();
};
