// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Research Machines Nimbus PC-186 (1985): an 80186 at 8 MHz with its own
// timers, DMA and interrupt controller, up to 1 MB of RAM banked by the
// memory control port, the BIOS in two 32K ROMs, the Fujitsu video chip
// (its own 640 x 250 picture memory, drawn into through I/O ports; 320 or
// 640 pixels wide in 16 or 4 of 16 colours), a WD2793 floppy controller with
// two 3.5-inch 720K drives (data by the 80186's DMA), a Z80 SIO (channel A:
// the keyboard, sending scan codes at 9600 baud), an 8031 peripheral
// controller with its configuration EEPROM, an AY-3-8910 for sound and a
// 6522 for the printer and user port. The SCSI hard disc and the mouse aren't
// emulated.
//
// Hardware details follow MAME's rmnimbus driver (Phill Harvey-Smith, Carl,
// Robin Sergeant; BSD-3-Clause), read for reference.
#pragma once
#include "../../core/machine.h"
#include "../../core/i8088.h"
#include "../../core/i186per.h"
#include "../../core/mcs51.h"
#include "../../core/z80peri.h"
#include "../../core/wd177x.h"
#include "../../core/ay8912.h"
#include "../../core/via6522.h"
#include <deque>
#include <memory>
#include <string>
#include <vector>

class Nimbus : public Machine, public Bus8088, public Mcs51Bus {
public:
    // rom: the BIOS's two 32K ROMs (SYS1, the odd bytes, then SYS2, the
    // even bytes), the 8031's 4K HEXEC ROM, then the EEPROM's default
    // 32 bytes (optional).
    Nimbus(const uint8_t* rom, size_t romLen);

    static constexpr int W = 640, H = 250;
    static constexpr int CLOCK = 8000000;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    bool hasPrinter() const override { return true; }
    double pixelAspect() const override { return (4.0 / 3.0) / (double(W) / H); }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: the keyboard's scan code, row * 8 + column (0x01 ESC ... 0x53 keypad '.').
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }
    int floppyDrives() const override { return 2; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override;
    bool driveLoaded(int d) const override { return d >= 0 && d < 2 && disks[d].present(); }
    bool driveModified(int d) const override { return d >= 0 && d < 2 && disks[d].dirty; }
    void driveEject(int d) override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override { (void)id; (void)value; }
    int getOption(int id) const override;

    // Bus8088
    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    bool in16(uint16_t port, uint16_t& v) override;
    bool out16(uint16_t port, uint16_t v) override;
    bool intr() override { return per.intr(); }
    uint8_t inta() override { return per.inta(); }

    // Mcs51Bus (the 8031)
    uint8_t code(uint16_t a) override { return hexec[a & 0xFFF]; }
    uint8_t xread(uint16_t a) override;
    void xwrite(uint16_t a, uint8_t v) override;
    uint8_t portIn(int p) override;
    void portOut(int p, uint8_t v) override;

    // test access
    uint32_t pcForTest() const { return (uint32_t(cpu.sr[I8088::CS]) << 4) + cpu.ip; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string vectorsForTest() const;

private:
    I8088 cpu;
    I186Per per;
    Mcs51 iocpu;
    Z80Sio sio;
    Wd177x fdc;
    WdDisk disks[2];
    int imdMode[2] = {-1, -1};
    AY8912 ay;
    Via6522 via;

    uint8_t bios[0x10000] = {};
    uint8_t hexec[0x1000] = {};
    std::vector<uint8_t> ram = std::vector<uint8_t>(1024 * 1024);
    int region[8] = {};                     // each 128K of 00000-EFFFF: RAM offset, or -1
    uint8_t mcu80 = 0x07;
    void bankMemory();

    // video chip
    uint8_t vmem[250][640] = {};
    uint32_t pal[16] = {};
    uint16_t vx = 0, vy = 0, yline = 0, upmode = 0, colours = 0, mode = 0;
    uint16_t videoRead(int off);
    void videoWrite(int off, uint16_t data);
    uint8_t getPixel(int x, int y) const;
    void setPixel(int x, int y, uint8_t c);
    void setPixel40(int x, int y, uint8_t c) { setPixel(x * 2, y, c); setPixel(x * 2 + 1, y, c); }
    uint16_t readPixelLine(int x, int y, int pixels, int bpp);
    void writePixelLine(int x, int y, uint16_t data, int pixels, int bpp);
    void movePixelLine(int x, int y, int pixels);
    uint16_t readPixelData(int x, int y);
    void writePixelData(int x, int y, uint16_t data);
    uint8_t selectCol(int x, uint8_t c) const { return (mode & 0x10) ? uint8_t(((x & 1) ? (c << 2) : c) & 0x0C) : c; }
    void changePalette(int bank, uint16_t c);
    uint32_t fb[W * H];

    // interrupts on INT0: the external sources share it with a vector each
    uint8_t extVector = 0;
    bool sioLine = false;
    void externalInt(uint8_t vector, bool on);
    uint8_t cascadeAck();

    // I/O unit, FDC control, 8031 link
    uint8_t iou92 = 0, reg400 = 0;
    struct Ipc { uint8_t in = 0, out = 0, statusIn = 0, statusOut = 0; } ipc;
    bool fdcIntLast = false;
    int fdcDrive() const;

    // 93C06 EEPROM on the 8031's port 1
    uint16_t eeprom[16] = {};
    uint8_t p1bits = 0xFF;
    int eeState = 0;
    struct Ee { bool cs = false, clk = false, di = false, dout = true, enabled = false; int phase = 0, bits = 0; uint32_t shift = 0; int addr = 0, outBit = -1, cmd = 0; } ee;
    void eeLines(bool cs, bool clk, bool di);

    // keyboard (SIO channel A at 9600 baud)
    std::deque<uint8_t> kbdOut;
    double kbdTimer = 0;
    std::string typeQueue;
    int typeWait = 0;
    void typeStep();

    uint8_t joy = 0;
    uint64_t base = 0;
    int64_t cycles = 0;                     // CPU cycles into the frame
    double ioAcc = 0, sampleAcc = 0;
};
