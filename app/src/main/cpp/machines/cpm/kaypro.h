// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Kaypro II (1982): Non-Linear Systems' answer to the Osborne. A Z80 at
// 2.5 MHz with 64K of RAM; the boot ROM and a 4K video RAM switch in over the
// bottom 16K (bit 7 of the system PIO); an 80 x 24 green screen from that
// video RAM (128 bytes a row, bit 7 blinking) with a 2K character ROM; an
// FD1793 with two single-sided double-density drives (40 tracks of ten
// 512-byte sectors numbered from 0), the CPU halting until each byte comes
// and the controller's requests waking it with an NMI; a Z80 SIO whose
// channel B talks to the keyboard (its own processor, sending a code per
// key and beeping when sent a byte) and channel A to the serial port; and a
// second PIO for the parallel printer.
//
// Hardware details follow MAME's kaypro driver (Robbbert; BSD-3-Clause),
// read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/z80peri.h"
#include "../../core/wd177x.h"
#include <string>
#include <vector>

// The little of the Z80 PIO the Kaypro needs: modes 0, 1 and 3 on each port,
// its control words, and the port's output and input bits.
struct Z80PioPort {
    uint8_t mode = 1, out = 0, mask = 0xFF, vector = 0, intCtl = 0;
    bool wantMask = false, wantIntMask = false;
    void control(uint8_t v) {
        if (wantMask) { mask = v; wantMask = false; return; }
        if (wantIntMask) { wantIntMask = false; return; }
        if (!(v & 1)) { vector = v; return; }
        if ((v & 0x0F) == 0x0F) { mode = v >> 6; wantMask = mode == 3; return; }
        if ((v & 0x0F) == 0x07) { intCtl = v; wantIntMask = v & 0x10; return; }
    }
    // in: the pins as the outside world drives them
    uint8_t read(uint8_t in) const {
        switch (mode) {
            case 0: return out;
            case 3: return uint8_t((in & mask) | (out & ~mask));
            default: return in;
        }
    }
    // the pins as the PIO drives them (inputs read high)
    uint8_t pins() const { return mode == 0 ? out : mode == 3 ? uint8_t(out | mask) : 0xFF; }
};

class KayproII : public Machine, public Z80Bus {
public:
    // rom: the boot ROM in a 4K slot (2K ROMs such as 81-149 padded), then
    // the 2K character generator.
    KayproII(const uint8_t* rom, size_t romLen);

    static constexpr int W = 560, H = 240;
    static constexpr int CLOCK = 2500000;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 60.0; }
    bool hasPrinter() const override { return true; }
    double pixelAspect() const override { return 0.57; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: ASCII (letters as capitals; SHIFT, CTRL and CAPS LOCK are applied
    // here), the KEY_ codes below, or a raw keyboard code (0x100 + code) for
    // the keypad.
    enum : int {
        KEY_SHIFT = 0x200, KEY_CTRL, KEY_CAPS,
        KEY_UP = 0x210, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
        KEY_RAW = 0x100,
    };
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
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
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Z80Bus
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    void reti() override { sio.reti(); }

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string screenText() const;

private:
    Z80 cpu;
    uint8_t rom[0x3000] = {}, chargen[0x800] = {};
    uint8_t ram[0x10000] = {};
    uint8_t vram[0x1000] = {};
    uint32_t fb[W * H];
    uint32_t frames = 0;

    Z80PioPort sysA, sysB, genA, genB;
    Z80Sio sio;
    uint8_t sysPort = 0x80;
    bool romIn() const { return sysPort & 0x80; }
    void sysChanged();
    void render();

    // floppy
    Wd177x fdc;
    WdDisk disks[2];
    int imdMode[2] = {-1, -1};
    int selected = -1;

    // keyboard beeper (the keyboard sounds it when the computer sends a byte)
    int beepSamples = 0;
    double beepPhase = 0;

    // keyboard
    bool shift = false, ctrl = false, caps = true;
    std::string typeQueue;
    int typeWait = 0;
    void keyIn(uint8_t c);
    void typeStep();
};
