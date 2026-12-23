// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Torch Triple X (1985): a UNIX workstation. A 68010 at 8 MHz with a 68451
// memory manager, 2 MB of RAM, a 68450 DMA controller, SCSI (a 5380, to
// Torch's Manta board), an 8530 with two serial ports and a LANCE for
// Ethernet; and an HD6303 "service processor" at 1 MHz that runs the
// Caretaker ROM, starts the 68010, and looks after the 6845 screen (720 x 256
// in four colours or 1440 in two), the keyboard, the mouse, the sound and the
// clock. The two share the 64K of video memory, where the 68010 leaves the
// service processor its orders.
//
// Hardware details follow MAME's triplex driver (Nigel Barnes, BSD-3-Clause),
// and Kokoboi and Crashedfiesta's Torch Triple X emulator, read for reference;
// the code is new.
#pragma once
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "../../core/hd6303.h"
#include "../../core/m68000.h"
#include "../../core/machine.h"
#include "../../core/ncr5380.h"
#include "../../core/stateio.h"
#include "../../core/z8530.h"
#include "lance.h"
#include "manta.h"

class Triplex : public Machine, public Hd6303Bus {
public:
    Triplex(const uint8_t* rom, size_t len);
    static constexpr size_t ROM_LEN = 0x4000;

    static constexpr int W = 1440, H = 256;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 1000000.0 / 19968; }          // 312 lines of 64 us
    double pixelAspect() const override { return 4.0 / 3.0 * H / W; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: the keyboard's own codes, 1 to 90.
    enum : int { KEY_ESC = 1, KEY_BACKSPACE = 14, KEY_TAB = 15, KEY_RETURN = 28, KEY_CTRL = 29, KEY_LSHIFT = 42, KEY_RSHIFT = 54, KEY_HELP = 55,
                 KEY_SPACE = 57, KEY_CAPS = 58, KEY_F1 = 59, KEY_DIAMOND = 70, KEY_UP = 87, KEY_DOWN = 88, KEY_LEFT = 89, KEY_RIGHT = 90 };
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool hasMouse() const override { return true; }
    void setMouse(int dx, int dy, int buttons) override;
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}

    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override { return d ? std::vector<uint8_t>() : manta.floppy; }
    bool driveLoaded(int d) const override { return !d && manta.floppyIn; }
    bool driveModified(int d) const override { return !d && manta.floppyChanged; }
    void driveEject(int d) override { if (!d) manta.ejectFloppy(); }
    std::vector<uint8_t> diskImage() override { return manta.floppy; }
    void diskEject() override { manta.ejectFloppy(); }
    std::vector<uint8_t> takeHardDisk() override;
    void removeHardDisk() override { manta.removeHard(); reset(); }
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override { return manta.hard.flush(path); }
    // The clock's battery-backed memory: the serial number and the settings.
    std::vector<uint8_t> nonVolatile() const override { return std::vector<uint8_t>(cmos + 14, cmos + 64); }
    void setNonVolatile(const uint8_t* data, size_t len) override;

    bool hasSerialPort() const override { return true; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int, int) override {}
    int getOption(int id) const override;

    // the service processor's side
    uint8_t spRead(uint16_t a) override;
    void spWrite(uint16_t a, uint8_t v) override;
    uint8_t spPort1() override { return 0x00; }
    void spPort1Out(uint8_t v) override;

    // test access
    M68000& cpuForTest() { return cpu; }
    Hd6303& spForTest() { return sp; }
    uint8_t vramForTest(int a) const { return vram[a & 0xFFFF]; }
    void mouseForTest() const { printf("mouse port %02X full %d waiting %zu\n", aciaCr, aciaFull, mouseBytes.size()); }
    bool traceIo = false, traceMmu = false;
    uint64_t clockForTest() const { return clocks; }
    uint32_t physical(uint32_t a, int fc) { bool wp; return translate(a, uint8_t(fc), false, wp); }
    uint16_t peek16(uint32_t p) { return p >= RAM_AT && p + 1 < RAM_AT + RAM_SIZE ? uint16_t(ram[p - RAM_AT] << 8 | ram[p - RAM_AT + 1]) : 0; }
    std::vector<uint8_t>& ramForTest() { return ram; }

private:
    // ---- the 68010
    struct Bus : Bus68k {
        Triplex* m = nullptr;
        uint8_t read8(uint32_t a) override { return m->hostRead8(a); }
        uint16_t read16(uint32_t a) override { return m->hostRead16(a); }
        void write8(uint32_t a, uint8_t v) override { m->hostWrite8(a, v); }
        void write16(uint32_t a, uint16_t v) override { m->hostWrite16(a, v); }
        int iack(int level) override { return m->iack(level); }
        void resetDevices() override { m->resetHostDevices(); }
    } bus;
    M68000 cpu;
    static constexpr uint32_t RAM_AT = 0x100000, RAM_SIZE = 0x200000;
    std::vector<uint8_t> ram = std::vector<uint8_t>(RAM_SIZE);
    uint8_t vram[0x10000] = {};
    bool off = false;                           // it has switched itself off
    bool held = true;                           // the service processor holds the 68010 in reset
    uint8_t hostRead8(uint32_t a);
    uint16_t hostRead16(uint32_t a);
    void hostWrite8(uint32_t a, uint8_t v);
    void hostWrite16(uint32_t a, uint16_t v);
    uint8_t deviceRead(uint32_t p);
    void deviceWrite(uint32_t p, uint8_t v);
    int iack(int level);
    void updateIpl();
    void resetHostDevices();
    bool vsyncIrq = false;

    // ---- the 68451: 32 segments, matched on the address's top 16 bits and the address space number
    struct Segment { uint16_t base, mask, phys; uint8_t space, spaceMask, status; } seg[32] = {};
    uint8_t ast[16] = {}, acc[9] = {}, dp = 0, gsr = 0, lsr = 0, ivr = 0, idp = 0, rdp = 0;
    struct Tlb { uint32_t tag; uint16_t page; bool writable; } tlb[2048];
    void flushTlb() { for (auto& t : tlb) t.tag = 0xFFFFFFFF; }
    static constexpr uint32_t FAULT = 0xFFFFFFFF;
    uint32_t translate(uint32_t a, uint8_t fc, bool write, bool& protectedPage);
    uint32_t mapped(uint32_t a, bool write);    // for the access in progress: FAULT (and the bus error raised) if it isn't allowed
    int findSegment(uint16_t page, uint8_t space) const;
    uint8_t mmuRead(int r);
    void mmuWrite(int r, uint8_t v);

    // ---- the 68450 DMA controller: channel 0 is the SCSI chip's, and its PCL input the service processor's bell
    struct Channel { uint8_t csr = 0, cer = 0, dcr = 0, ocr = 0, scr = 0, ccr = 0, niv = 0x0F, eiv = 0x0F, mfc = 0, cpr = 0, dfc = 0, bfc = 0;
                     uint16_t mtc = 0, btc = 0; uint32_t mar = 0, dar = 0, bar = 0; } dma[4];
    uint8_t dmaGcr = 0;
    int dmaCredit = 0;
    uint8_t dmaRead(int r);
    void dmaWrite(int r, uint8_t v);
    void dmaDone(Channel& c);
    void dmaRun(int cycles);
    bool serialDrq(int ch) const;
    bool dmaIrq(const Channel& c) const { return (c.ccr & 0x08) && ((c.csr & 0xF0) || ((c.csr & 0x02) && (c.dcr & 7) == 1)); }
    void bell(bool level);
    // memory as the DMA controller and the LANCE see it: physical addresses
    struct Phys { Triplex* m; uint16_t read16(uint32_t a) { return m->physRead16(a); } void write16(uint32_t a, uint16_t v) { m->physWrite16(a, v); } } phys{this};
    uint16_t physRead16(uint32_t a);
    void physWrite16(uint32_t a, uint16_t v);

    Ncr5380Of<Manta> scsi;
    Manta manta;
    Z8530 scc;
    Lance lance;
    std::unique_ptr<NetStack> net;
    int lancePoll = 0;

    // ---- the service processor
    Hd6303 sp;
    uint8_t rom[ROM_LEN] = {};
    uint8_t port1 = 0xFF;
    uint8_t crtc[32] = {}, crtcReg = 0, palette[16] = {};
    // 6840 timer
    struct Timer { uint8_t cr = 0; uint16_t latch = 0xFFFF, count = 0xFFFF; int part = 0; bool flag = false; } ptm[3];
    uint8_t ptmMsb = 0, ptmLsb = 0;
    void ptmTick(int cycles);
    // 6850 serial port: the mouse
    uint8_t aciaCr = 0, aciaRx = 0;
    bool aciaFull = false;
    int aciaWait = 0;
    std::deque<uint8_t> mouseBytes;
    int mouseX = 0, mouseY = 0, mouseButtons = 0, mouseSent = 0;
    // MC146818 clock
    uint8_t cmos[64] = {};
    int rtcCycles = 0, rtcPeriodic = 0;
    long long rtcSeconds = 0;                   // since 1970, as the computer has it
    void setSerial(uint32_t n);
    void rtcSet();
    void rtcShow();
    void rtcTick(int cycles);
    uint8_t rtcRead(int r);
    void rtcWrite(int r, uint8_t v);
    void spIrq();

    int frameSp = 0;                            // E cycles into the frame
    double hostBudget = 0, sampleAt = 0, dcIn = 0, dcOut = 0;
    uint64_t clocks = 0;
    void draw(uint32_t* pixels) const;
    void io(StateIO& s);
};
