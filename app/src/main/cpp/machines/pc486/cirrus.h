// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Cirrus Logic GD5446 ("Alpine") PCI graphics card with 4 MB: the standard VGA
// with packed 8 to 32-bit modes, programmable clocks, banked and linear video
// memory, a hardware cursor, the BitBLT engine, a video window and the DDC
// lines a monitor answers on. Windows 95 to 2000, OS/2 and XFree86 know it.
//
// On the bus (PCI 1013:00B8, class 0300, revision B of the chip):
//   3B0-3DF          in, out
//   A0000-BFFFF      memRead/memWrite and their 16 and 32-bit forms, bankedPage
//   BAR0 (32 MB)     lfbRead/lfbWrite, lfbPage: offsets 0-4 MB are plain, 4-8 MB
//                    have the bytes of each word swapped, 8-12 MB those of each
//                    dword, 12-16 MB is the video aperture; the upper 16 MB takes
//                    data for system-to-screen BLTs
//   BAR1 (4 KB)      mmioRead/mmioWrite: VGA ports at 0, BLT registers at 100h
//   expansion ROM    the machine's business (vgabios-cirrus.bin, 64 KB window)
//
// bankedPage and lfbPage give a host pointer to a 4K page while reads and
// writes there are plain memory. After any access to the card (port, window,
// aperture or register block) the machine looks at bankChanged: when it is set,
// the pointers it was given are stale. It clears the flag, asks again for the
// A0000-AFFFF pages and flushes the CPU's TLB.
#pragma once
#include "vga.h"

class Cirrus : public Vga {
public:
    static constexpr uint32_t VRAM = 4u << 20, VRAM_MASK = VRAM - 1;
    static constexpr uint32_t BAR0_SIZE = 32u << 20, BAR1_SIZE = 4096, ROM_SIZE = 0x10000;
    static constexpr uint16_t PCI_VENDOR = 0x1013, PCI_DEVICE = 0x00B8;

    Cirrus();
    void serialize(StateIO& s) override;
    void reset() override;

    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    uint16_t dispiRead() override { return 0xFFFF; }     // no Bochs registers here
    void dispiWrite(uint16_t) override {}

    uint8_t memRead(uint32_t addr) override;
    void memWrite(uint32_t addr, uint8_t v) override;
    uint16_t memRead16(uint32_t addr);
    uint32_t memRead32(uint32_t addr);
    void memWrite16(uint32_t addr, uint16_t v);
    void memWrite32(uint32_t addr, uint32_t v);
    uint8_t* bankedPage(uint32_t addr) override;

    uint8_t lfbRead8(uint32_t off);
    uint16_t lfbRead16(uint32_t off);
    uint32_t lfbRead32(uint32_t off);
    void lfbWrite8(uint32_t off, uint8_t v) { lfbWrite(off, v, 1); }
    void lfbWrite16(uint32_t off, uint16_t v) { lfbWrite(off, v, 2); }
    void lfbWrite32(uint32_t off, uint32_t v) { lfbWrite(off, v, 4); }
    uint8_t* lfbPage(uint32_t off, bool write);

    uint8_t mmioRead8(uint32_t off);
    uint16_t mmioRead16(uint32_t off) { return uint16_t(mmioRead8(off) | (mmioRead8(off + 1) << 8)); }
    uint32_t mmioRead32(uint32_t off) { return mmioRead16(off) | (uint32_t(mmioRead16(off + 2)) << 16); }
    void mmioWrite8(uint32_t off, uint8_t v);
    void mmioWrite16(uint32_t off, uint16_t v) { mmioWrite8(off, uint8_t(v)); mmioWrite8(off + 1, uint8_t(v >> 8)); }
    void mmioWrite32(uint32_t off, uint32_t v) { mmioWrite16(off, uint16_t(v)); mmioWrite16(off + 2, uint16_t(v >> 16)); }

    void beginFrame() override;
    void renderLine(int y) override;

    int bitsPerPixel() const { return svga() ? depthBits() : 0; }   // 0 in the VGA's own modes
    double pixelClock() const;                                      // Hz, from the VCLK registers

protected:
    uint32_t displayStart() const override;
    uint32_t displayPitch() const override { return (crtc[0x13] | ((xc[0x1B] & 0x10u) << 4)) * 2; }
    int mapOffset(uint32_t addr, uint32_t& off) const override;

private:
    // Extension registers; the VGA's own stay in seq, gc and crtc.
    uint8_t sr[32] = {}, gx[64] = {}, xc[128] = {};
    uint8_t hiddenDac = 0, hiddenReads = 0;
    uint8_t extDac[16][3] = {};
    uint32_t extPalette[16] = {};
    uint16_t cursorX = 0, cursorY = 0;
    uint8_t latch8[8] = {};

    uint8_t gcRead(int i) const;
    void gcWrite(int i, uint8_t v);
    uint8_t bltRegRead(uint32_t r) const;
    void bltRegWrite(uint32_t r, uint8_t v);
    void extDacUpdate(int i);

    // Memory
    bool svga() const { return (sr[7] & 1) != 0; }
    bool by16() const { return (gx[0x0B] & 0x14) == 0x14; }
    bool by8() const { return (gx[0x0B] & 0x02) != 0; }
    uint32_t bankBase(uint32_t windowOff) const;
    bool pipelinePlain() const;
    uint8_t packedRead(uint32_t a);
    void packedWrite(uint32_t a, uint8_t v);
    uint32_t windowRead(uint32_t addr, int size);
    void windowWrite(uint32_t addr, uint32_t v, int size);
    uint32_t lfbRead(uint32_t off, int size);
    void lfbWrite(uint32_t off, uint32_t v, int size);
    bool videoAperture(uint32_t off, uint32_t& a) const;
    // Which pages may go straight to memory, and whether anyone holds pointers.
    struct Map { bool window = false, linear = false, topRegs = false; uint32_t bank[2] = {}; } map;
    bool pagesOut = false;
    int slowAccesses = 0;
    void updateMap();
    void countSlow() { if (++slowAccesses >= 64) { slowAccesses = 0; bankChanged = true; } }

    // BitBLT engine
    struct Blt {
        uint32_t width, height, dst, src, dstPitch, srcPitch, fg, bg;
        uint8_t mode, ext, rop, clip, key0, key1, pixel, pad;
    } blt = {};
    enum : uint8_t { IDLE, TAKING, GIVING };  // waiting for the CPU to write or read data
    uint8_t cpuSide = IDLE;
    bool queued = false;                      // autostart: another BLT is waiting
    uint32_t row = 0, rowPos = 0, rowNeed = 0;
    uint8_t rowBuf[8192 + 16] = {};
    uint8_t laneBuf[4] = {}, laneCount = 0;
    uint32_t tailAddr = 0;                    // rest of the last dword of BLT data, to be ignored
    void bltStart();
    void bltControl(uint8_t v);
    void bltDone();
    void bltReset();
    void bltScreen();
    void bltPattern(const uint8_t* pattern);
    void bltFill();
    void bltExpandRow(uint32_t dst, const uint8_t* bits, bool wrapBits, uint32_t bitAddr);
    void bltPut(uint32_t dst, const uint8_t* src, const uint8_t* mask, uint32_t n);
    void bltKeyRow(uint32_t dst, const uint8_t* src, uint32_t n);
    uint32_t bltClipBytes() const;
    void takeRow();
    void giveRow();
    void take(uint32_t v, int size, int aperture, uint32_t addr);
    uint32_t give(int size);
    bool swallow(uint32_t addr, int size);
    std::vector<uint8_t> tmpA, tmpB, tmpMask;

    // Display
    bool svgaFrame = false;
    int lineScale = 1;
    // SeaVGABIOS leaves SR1's screen-off bit set in its Cirrus modes. The video
    // enable it writes to the attribute controller afterwards settles it.
    bool videoEnabled = false;
    bool screenOff() const { return (seq[1] & 0x20) && !(svgaFrame && videoEnabled); }
    int depthBits() const;
    bool doubledClock8() const;
    void renderPacked(int y, int oy, uint32_t* line);
    void renderCursor(int oy, uint32_t* line);
    void renderVideo(int y, const uint8_t* graphics, int bits, uint32_t* line);
    std::vector<uint8_t> wrapLine;

    // DDC: the monitor's EDID on the I2C lines of SR8
    struct Ddc { uint8_t scl, sda, out, phase, bit, shift, ptr, nak; } ddc = { 1, 1, 1, 0, 0, 0, 0, 0 };
    void ddcLines(bool scl, bool sda);
};
