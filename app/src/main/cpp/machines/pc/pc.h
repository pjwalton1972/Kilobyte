// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// IBM PC/XT (5160, CGA) and Tandy 1000: 8088 at 4.77 MHz, 8259 PIC, 8253 PIT,
// 8255 PPI with the XT keyboard, 8237 DMA, NEC 765 floppy controller with two
// drives (raw .IMG images), PC speaker. The Tandy adds its video gate array
// (160x200 and 320x200 in 16 colours, 640x200 in 4, video memory taken from
// system RAM) and the SN76496 three-voice sound chip. Hard disk images go in
// as drive C: through a small option ROM whose INT 13h calls the emulator.
//
// The Amstrad PC1512 is built from the same parts with Amstrad's own: an 8086
// at 8 MHz with 512K, a 16K BIOS that keeps its settings in the MC146818
// clock's battery-backed RAM, the AMS40041 video (CGA plus 640x200 in 16
// colours from four planes), the Amstrad keyboard (which also sends the
// joystick and mouse buttons), the mouse's counters at 78h and 7Ah, and the
// language and character-set links read through the printer port. Its
// hardware details follow MAME's pc1512 and ams40041 drivers (Curt Coder;
// BSD-3-Clause), read for reference.
#pragma once
#include "../../core/machine.h"
#include "../../core/i8088.h"
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <algorithm>

#include "../../core/uart16450.h"
#include "../pc486/vga.h"
#include <memory>

class Pc : public Machine, public Bus8088 {
public:
    // COM2 ($2F8, IRQ 3) goes to the WiFi modem (COM1 has the mouse).
    bool hasSerialPort() const override { return true; }
    // roms: IBM XT BIOS (64K, F0000-FFFFF), Tandy 1000 SX BIOS (64K), CGA font (2K),
    // then a FreeDOS boot floppy (used to start DOS for disks that aren't bootable).
    // For the PC1512 (amstrad): its 16K BIOS (the two 8K ROMs interleaved), its
    // 8K character ROM, then the FreeDOS floppy.
    // For the PC1640 (model 1640): its 16K BIOS, the IGA's 32K EGA BIOS, then FreeDOS.
    Pc(const uint8_t* roms, size_t romLen, int amstradModel = 0);
    bool isAmstrad() const { return amstrad; }

    static constexpr int MODEL_XT = 1, MODEL_TANDY = 2;
    static constexpr int CLOCK_1512 = 8000000;
    static constexpr int W = 704, H = 240;
    static constexpr int BORDER_X = 32, BORDER_Y = 20;
    void displayArea(int* r) const override {
        if (vga) { r[0] = 0; r[1] = 0; r[2] = curW; r[3] = curH; return; }
        r[0] = BORDER_X; r[1] = BORDER_Y; r[2] = 640; r[3] = 200;
    }

    int width() const override { return vga ? curW : W; }
    int height() const override { return vga ? curH : H; }
    double frameRate() const override { return double(CLOCK) / FRAME; }
    double pixelAspect() const override { return vga ? curAspect : 5.0 / 12.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys are XT scan codes (1-0x58); 0x100+ are extra Tandy keys.
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    // The PC1512's NVR (the clock chip's battery-backed RAM), kept between runs.
    std::vector<uint8_t> nvram() const { return std::vector<uint8_t>(rtcRam, rtcRam + 64); }
    std::vector<uint8_t> nonVolatile() const override { return amstrad ? nvram() : std::vector<uint8_t>(); }
    void setNonVolatile(const uint8_t* d, size_t n) override {
        // the settings (from register A on); the time comes from the host
        if (amstrad && n == 64) memcpy(rtcRam + 10, d + 10, 54);
    }
    // A Microsoft serial mouse on COM1.
    void setMouse(int dx, int dy, int buttons) override;
    bool hasMouse() const override { return true; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    // The floppy holding the game (A:, or B: when FreeDOS was started from A: for it).
    std::vector<uint8_t> diskImage() override { return drives[gameDrive].data; }
    void diskEject() override { drives[0] = Drive(); drives[1] = Drive(); gameDrive = 0; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // The PC1512's two drives, through the menus' drive slots.
    int floppyDrives() const override { return amstrad ? 2 : Machine::floppyDrives(); }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override {
        if (!amstrad) return Machine::driveLoad(d, data, len, ext, err);
        if (d < 0 || d > 1) { err = "The PC1512 has two drives"; return false; }
        return insertDisk(d, data, len, err);
    }
    std::vector<uint8_t> driveImage(int d) override { return amstrad && d >= 0 && d < 2 ? drives[d].data : Machine::driveImage(d); }
    bool driveLoaded(int d) const override { return amstrad ? d >= 0 && d < 2 && !drives[d].data.empty() : Machine::driveLoaded(d); }
    bool driveModified(int d) const override { return amstrad ? d >= 0 && d < 2 && drives[d].dirty : Machine::driveModified(d); }
    void driveEject(int d) override { if (!amstrad) Machine::driveEject(d); else if (d >= 0 && d < 2) drives[d] = Drive(); }
    // Second floppy drive and the hard disk.
    bool insertDisk(int drive, const uint8_t* data, size_t len, std::string& err);
    bool attachHardDisk(const uint8_t* data, size_t len, std::string& err);
    // The hard disk's contents, marking it saved.
    std::vector<uint8_t> takeHardDisk() override { hdDirty = false; return hd; }
    bool hardDiskModified() const { return hdDirty; }
    void removeHardDisk() override { hd.clear(); hdDirty = false; }
    // Is this floppy image bootable (a booter or a system disk), or a DOS data disk?
    static bool bootableFloppy(const std::vector<uint8_t>& img);

    // Bus8088
    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    bool intr() override;
    uint8_t inta() override;

    // test access
    uint8_t peek(uint32_t a) { return read(a); }
    void typeForTest(const std::string& s) { typeText(s); }
    I8088& cpuForTest() { return cpu; }
    void typeText(const std::string& s);

    static constexpr int CLOCK = 4772727;            // 14.31818 MHz / 3
    static constexpr int LINE = 304, LINES = 262, FRAME = LINE * LINES;

private:
    bool tandy = false;
    const bool amstrad;
    const bool pc1640;
    // ---- Amstrad PC1640: the IGA (a Paradise EGA chip) and its BIOS at C0000h
    std::unique_ptr<Vga> vga;
    uint8_t egaRom[0x8000];
    int curW = 640, curH = 350;
    double curAspect = 1.0;
    int vgaLine = 0;                     // the EGA's next scanline this frame
    uint16_t sw1640 = 0x300;             // SW5-10: foreign fonts off, the internal adapter on
    bool opt = true;                     // the OPT bit (37Ah bit 5), set by the last I/O read
    // ---- Amstrad PC1512
    uint8_t bios1512[0x4000], font1512[0x2000];
    uint8_t amsVram[0x10000];            // the AMS40041's 64K: four planes interleaved
    uint8_t amsPlane = 0x0F, amsRdsel = 0, amsBorder = 0;
    bool amsToggle = false;
    uint8_t status1 = 0, status2 = 0;    // the BIOS's copies of the settings, read back at 60h and 62h
    uint8_t links = 0x67;                // LK1-3 language (7: English), LK6-7 character set (3: default)
    uint8_t amsMouseX = 0, amsMouseY = 0;
    int amsButtons = 0;
    uint8_t amsJoy = 0;
    uint8_t rtcIndex = 0, rtcRam[64] = {};
    int64_t rtcCycles = 0;               // bus cycles into the current second
    int rtcPeriodic = 0;                 // bus cycles to the next periodic flag
    time_t rtcTime = 0;                  // the clock's time
    void rtcTick(int cycles);
    uint8_t rtcRead(int reg);
    void rtcWrite(int reg, uint8_t v);
    uint8_t amsIn(uint16_t port, bool& handled);
    bool amsOut(uint16_t port, uint8_t v);
    int amsMode() const;                 // 0 alpha 40, 1 alpha 80, 2 graphics 1, 3 graphics 2
    void amsRenderLine(int y);
    I8088 cpu;
    uint8_t biosXt[0x10000], biosTandy[0x10000];
    const uint8_t* bios = biosXt;
    uint8_t font[0x800];
    uint8_t hdRom[0x800];
    bool hdRomMapped = false;
    static constexpr uint32_t RAM_SIZE = 0xA0000;    // 640K
    uint8_t ram[RAM_SIZE];
    uint8_t cgaRam[0x4000];                          // XT: the CGA card's 16K
    uint32_t fb[W * H];
    uint32_t palette[16];

    // ---- 8259 PIC
    struct Pic {
        uint8_t irr, isr, imr, icw[4], icwStep, vector, readIsr, autoEoi, lines;
    } pic{};
    void irq(int n, bool level);
    void picWrite(int port, uint8_t v);
    uint8_t picRead(int port);

    // ---- 8253 PIT
    struct PitCh {
        uint16_t reload, count, latch;
        uint8_t mode, rw, lowByte;
        bool writeHigh, readHigh, latched, gate, out, counting, loaded;
    } pit[3]{};
    int pitFrac = 0;
    // Turbo: the 8088 runs at cpuHz while the timer, sound and video keep the
    // bus's 4.77 MHz; CPU cycles are turned into bus time through busFrac.
    int64_t cpuHz = CLOCK;
    int64_t busFrac = 0;
    void pitWrite(int port, uint8_t v);
    uint8_t pitRead(int port);
    void pitRun(int clocks);
    void pitTick(int ch, int clocks);
    void pitSetOut(int ch, bool v);

    // ---- 8255 PPI, keyboard, speaker
    uint8_t portB = 0;
    uint8_t switches = 0;
    uint8_t kbLatch = 0;
    bool kbFull = false;
    int kbDelay = 0;
    int kbResetTimer = 0;
    int kbFullCycles = 0;
    std::vector<uint8_t> kbQueue;
    void kbPoll(int cycles);

    // ---- 8237 DMA
    struct DmaCh { uint16_t baseAddr, baseCount, addr, count; uint8_t mode, page; };
    DmaCh dma[4]{};
    bool dmaFlip = false;
    uint8_t dmaMask = 0x0F, dmaStatus = 0, dmaCmd = 0;
    int dmaTransfer(int ch, uint8_t* buf, int len, bool toMemory);

    // ---- NEC 765 floppy controller
    struct Drive {
        std::vector<uint8_t> data;
        int cyls = 40, heads = 2, spt = 9;
        int cyl = 0;                     // where the head really is
        int pcn = 0;                     // where the controller thinks it is
        bool dirty = false;
        int maxCyl() const { return cyls > 42 ? 83 : 41; }   // a 40 or 80 track drive
    };
    Drive drives[2];
    uint8_t dor = 0;
    uint8_t fdcCmd[9] = {}, fdcRes[7] = {};
    int fdcCmdLen = 0, fdcCmdPos = 0, fdcResLen = 0, fdcResPos = 0;
    bool fdcBusy = false;
    int fdcIrqDelay = 0;
    int fdcSenses = 0;                   // after reset: four SENSE INTERRUPTs
    uint8_t fdcSt0 = 0;
    bool fdcIntPending = false;
    void fdcWriteData(uint8_t v);
    uint8_t fdcReadData();
    uint8_t fdcStatus() const;
    void fdcExecute();
    void fdcRaise() { fdcIrqDelay = 200; }
    bool fdcGeometry(Drive& d);
    long sectorOffset(const Drive& d, int c, int h, int s) const;

    std::vector<uint8_t> freedos;        // the FreeDOS boot floppy
    int gameDrive = 0;                   // which drive holds the loaded game disk
    std::string pendingType;             // typed once the computer has booted
    bool hdOnly = false;                 // boot from C: even with a disk in A:

    // ---- 8250 UART (COM1, 3F8h, IRQ 4) with a Microsoft serial mouse
    struct Uart {
        uint8_t rbr, ier, lcr, mcr, lsr, msr, scr, dll, dlm;
        bool thrPending;
    } uart{};
    Uart16450 com2;
    bool com2Irq = false;
    std::vector<uint8_t> mouseQueue;     // bytes the mouse is sending
    int uartRxTimer = 0;
    int mouseResetTimer = 0;             // the mouse answers 'M' a moment after power-up
    int mouseDx = 0, mouseDy = 0, mouseButtons = 0, mouseSentButtons = 0;
    uint8_t uartRead(int reg);
    void updateCom2();
    void uartWrite(int reg, uint8_t v);
    void uartTick(int cycles);
    void uartIrq();

    // ---- hard disk (raw image with a partition table)
    std::vector<uint8_t> hd;
    int hdCyls = 0, hdHeads = 0, hdSpt = 0;
    bool hdDirty = false;
    uint8_t hdStatus = 0;
    void hdInt13();
    void clockInt1a();
    bool bootFrom(int drive);

    // ---- CGA / Tandy video
    uint8_t crtcIndex = 0, crtc[18] = {};
    uint8_t cgaMode = 0, cgaColor = 0;
    int frameCyc = 0;                    // CPU cycles into the frame
    int lineDone = 0;
    int frames = 0;
    // Tandy video gate array
    uint8_t vaIndex = 0, vaPaletteMask = 0x0F, vaBorder = 0, vaMode = 0;
    uint8_t vaPalette[16] = {};
    uint8_t pageReg = 0;
    uint8_t tandyA0 = 0;                 // Tandy: RAM bank and video window disable (bit 0)
    uint32_t videoBase() const;          // where the displayed memory starts
    const uint8_t* vram(uint32_t off) const;
    void renderLine(int y);
    uint32_t borderColour() const;

    // ---- Tandy SN76496
    struct Psg { uint16_t period[4]; uint8_t vol[4]; uint16_t lfsr; uint8_t latch; double phase[4]; bool out[4]; } psg{};
    void psgWrite(uint8_t v);

    // ---- sound
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    double sampleAcc = 0, levelAcc = 0, dcIn = 0, dcOut = 0;
    int cyclesInSample = 0;
    void soundRun(int cycles);
    double psgSample();

    // ---- joystick (game port)
    uint8_t joy = 0;
    uint8_t lptData = 0, lptCtrl = 0;     // the printer port (LPT1 at 378h)
    // the strobe (control bit 0, inverted) prints the data as it's set
    void lptControl(uint8_t v) { if ((v & 1) && !(lptCtrl & 1)) printer.put(lptData); lptCtrl = v & 0x1F; }
public:
    bool hasPrinter() const override { return true; }
private:
    int joyTimer[4] = {};

    // ---- typing
    std::string typeQueue;
    int typeWait = 0;
    void typeStep();

    bool dbgTrace = getenv("PCTRACE") != nullptr, dbgDumped = false;
    uint32_t dbgRing[4096] = {};
    int dbgPos = 0;
    uint32_t dbgWatch = getenv("PCWATCH") ? uint32_t(strtoul(getenv("PCWATCH"), nullptr, 16)) : 0;
    uint32_t dbgBreak = getenv("PCBREAK") ? uint32_t(strtoul(getenv("PCBREAK"), nullptr, 16)) : 0;
    bool fastBoot = true;
    bool fastDisk = true;                // run flat out while the floppy drive is busy
    int lastDiskFrame = -1000;
    bool booting = true;
    int keyWaits = 0;
    bool keyPolled = false;                 // power-on self test: also run flat out
    bool turbo() const { return fastDisk && (booting || (frames - lastDiskFrame < 150 && (dor & 0x30))); }
    void runOneFrame();
    void powerOn();
    void runCycles(int c);
};
