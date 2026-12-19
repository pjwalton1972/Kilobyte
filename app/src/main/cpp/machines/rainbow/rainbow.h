// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// DEC Rainbow 100-B: an 8088 (MS-DOS, CP/M-86) and a Z80 (CP/M-80, and the
// floppy disks for both) sharing 64K of RAM; the DC011/DC012 VT100-style text
// display (80 or 132 columns, line attributes, smooth scrolling); the LK201
// keyboard on an 8251; the RX50 drive on an FD1793 (high level).
#pragma once
#include "../../core/machine.h"
#include "../../core/i8088.h"
#include "../../core/z80.h"
#include "sectordisk.h"
#include <deque>
#include <string>
#include <vector>

class Rainbow : public Machine, public Bus8088 {
public:
    // The communications port (7201 channel A) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: boot ROM 23-022E5 (16K), language ROM 23-020E5 (16K), characters 23-037E3 (4K),
    // then the Set-Up settings (256 nibbles of NVRAM) for 256K and for 896K
    Rainbow(const uint8_t* roms, size_t len);

    static constexpr int W = 1188, H = 480;
    static constexpr int CPU_CLOCK = 4814680;      // 24.0734 MHz / 5
    static constexpr int Z80_CLOCK = 4012233;      // 24.0734 MHz / 6

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return is50 ? 50.0 : 60.0; }
    double pixelAspect() const override { return 4.0 * shownH / (3.0 * shownW); }
    void displayArea(int* r) const override { r[0] = 0; r[1] = 0; r[2] = shownW; r[3] = shownH; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override { return drive[0].data; }
    void diskEject() override { drive[0].clear(); }
    std::string keyboardDisplay() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Bus8088
    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    uint8_t inImpl(uint16_t port);
    void out(uint16_t port, uint8_t v) override;
    bool intr() override { return irqMask != 0; }
    uint8_t inta() override;

    // test access
    uint32_t pcForTest() const { return cpu.linear(I8088::CS, cpu.ip); }
    uint16_t z80PcForTest() const { return z80.PC; }
    bool z80Running() const { return !z80Halted; }
    std::string screenText() const;
    const uint8_t* nvramForTest() const { return nvram; }
    void runCyclesForTest(int n) { runCycles(n); }
    uint16_t regForTest(int i) const { return cpu.r[i]; }
    uint16_t stackForTest(int k) { uint32_t a = cpu.linear(I8088::SS, uint16_t(cpu.r[I8088::SP] + 2 * k)); return uint16_t(read(a) | (read(a + 1) << 8)); }

    // LK201 key codes used by the controls
    enum { LK_RETURN = 0xBD, LK_SPACE = 0xD4, LK_SHIFT = 0xAE, LK_CTRL = 0xAF, LK_UP = 0xAA, LK_DOWN = 0xA9,
           LK_LEFT = 0xA7, LK_RIGHT = 0xA8, LK_SETUP = 0x58, LK_DELETE = 0xBC };

private:
    friend struct RbZ80Bus;
    I8088 cpu;
    struct RbZ80Bus : Z80Bus {
        Rainbow* m = nullptr;
        uint8_t read(uint16_t a) override;
        void write(uint16_t a, uint8_t v) override;
        uint8_t in(uint16_t port) override;
        void out(uint16_t port, uint8_t v) override;
    } zbus;
    Z80 z80;

    uint8_t rom[0x10000];                // F0000-FFFFF
    uint8_t charRom[0x1000];
    std::vector<uint8_t> ram;            // 00000-DFFFF (as much as is fitted)
    uint8_t volRam[256], nvram[256], nvramDefault[256], nvram896[256];
    uint8_t pram[0x2000];                // EE000-EFFFF: screen and attributes
    uint8_t zPrivate[0x800];             // the Z80's own 2K

    // CPU coupling
    uint8_t z80Mailbox = 0, i88Mailbox = 0;
    bool intz80 = false, int88 = false, zflip = true, z80Halted = true;
    uint8_t diagnostic = 0;
    bool mhfu = false;                   // the DC012's "maintenance hold" watchdog is armed
    uint8_t irqMask = 0, irqHigh = 0x80;
    enum { IRQ_MAILBOX = 0, IRQ_KBD = 1, IRQ_COMM = 3, IRQ_VBL = 7 };
    void raiseIrq(int i) { irqMask = uint8_t(irqMask | (1 << i)); }
    void lowerIrq(int i) { irqMask = uint8_t(irqMask & ~(1 << i)); }
    uint8_t zread(uint16_t a);
    void zwrite(uint16_t a, uint8_t v);
    uint8_t zin(uint8_t port);
    void zout(uint8_t port, uint8_t v);
    void diagWrite(uint8_t v);

    // 8251 (keyboard)
    bool usartModeNext = true;
    uint8_t usartCmd = 0;
    uint8_t rxData = 0;
    bool rxReady = false;
    int rxGap = 0;                       // 8088 cycles until the keyboard may send its next byte
    int txShift = 0;                     // 8088 cycles left on the byte being sent
    bool txBufFull = false;
    uint8_t txBuf = 0, txShiftByte = 0;
    void usartTick(int cycles);
    void updateKbdIrq();
    bool txRdyPin() const { return !txBufFull && (usartCmd & 1); }

    // LK201 keyboard
    std::deque<uint8_t> kbOut;
    uint8_t divMode[16];                 // 0 down only, 1 autorepeat, 3 down/up
    std::vector<int> keysDown;
    int repeatKey = -1, repeatTimer = 0;
    std::vector<uint8_t> kbParams;
    int kbPendingCmd = -1;
    uint8_t leds = 0;
    bool clickOn = true, bellOn = true, ctrlClick = false, kbInhibit = false, repeatOn = true;
    int clickVol = 2, bellVol = 2;
    int powerUpDelay = 0;                // 8088 cycles until the self-test answer
    void kbCommand(uint8_t b);
    void kbDefaults();
    static int division(int code);
    void kbTick(int cycles);

    // video: DC011 / DC012
    int columns = 80, rows = 24;
    bool interlaced = true, is50 = false;
    bool reverseField = false, basicAttr = false, blinkFF = false;
    uint8_t scrollLatch = 0, lastScroll = 0;
    bool scrollValid = false, screenOn = true;
    int shownW = 800, shownH = 240;
    uint32_t fb[W * H];
    int blinkCount = 0;
    void dc012(uint8_t v);
    void render();
    void drawChar(uint8_t code, int x, int y, bool scrollRegion, int lineType, bool reverse, bool bold, bool blink, bool underline, bool blank);

    // FD1793 (high level) and the RX50 drives
    SectorDisk drive[4];
    uint8_t diskControl = 0;
    bool forceReady = false;
    struct Fdc {
        uint8_t status = 0, track = 0, sector = 1, data = 0, cmd = 0;
        int headTrack[4] = {0, 0, 0, 0};
        int stepDir = 1;
        int mode = 0;                    // 0 idle, 1 type I delay, 2 read, 3 write, 4 read address, 5 write track, 6 type II/III start delay
        int delay = 0;
        bool drq = false, intrq = false, indexIrq = false;
        int idx = 0, len = 0;
        uint8_t buf[1024];
        int wtCount = 0, wtState = 0, wtSector = 0, wtSize = 512, wtLast = 0;
        bool stepping = false;           // a type I command is moving the head
    } fdc;
    uint32_t indexClock = 0;
    int sel() const { return diskControl & 3; }
    bool diskReady() const { return drive[sel()].loaded() || forceReady; }
    void fdcCommand(uint8_t c);
    uint8_t fdcRead(int r);
    void fdcWrite(int r, uint8_t v);
    void fdcTick(int zcycles);
    void fdcDone(uint8_t extraStatus);
    bool fdcFindSector(int& off);
    void fdcNextRead();
    uint8_t generalStatus();

    // 7201 MPSC: A = communications, B = printer. Nothing is attached, but the
    // power-up test loops the ports back to each other (and to the keyboard).
    struct MpscCh {
        uint8_t wr[8] = {0};
        int ptr = 0;
        std::deque<uint8_t> rx;
        bool txBusy = false, txIntPending = false;
        uint8_t txByte = 0;
        int txTime = 0;
    } mpsc[2];
    uint8_t commRate = 0x0E, printerRate = 7;
    std::deque<uint8_t> kbLoop;          // printer output looped back to the keyboard input
    bool loopback() const { return diagnostic & 0x20; }
    int charTime(int ch) const;
    int commRxTime = 0;
    void mpscTick(int cycles);
    void updateCommIrq();

    // sound: the LK201's bell and keyclick
    int beepSamples = 0, beepHalf = 11;
    float beepAmp = 0;
    int beepPhase = 0;
    void beep(int ms, int hz, int vol);

    int64_t zDebt = 0;
    int frameCyc = 0;
    uint64_t totalCycles = 0;
    int mhfuCycles = 0;
public:
    uint64_t cyclesForTest() const { return totalCycles; }
private:
    bool frameEnded = false;
    uint32_t frameCount = 0;
    int autoBoot = 0;                    // 1: waiting for the boot menu, 2: releasing A
    void runCycles(int cycles);
};
