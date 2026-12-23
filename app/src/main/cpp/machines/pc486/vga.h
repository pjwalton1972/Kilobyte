// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// VGA with the Bochs/QEMU "dispi" VBE extension (the card SeaVGABIOS's
// stdvga build drives): every standard VGA register, planar / odd-even /
// chain-4 memory with all write and read modes, rendering of text,
// 2/4/16/256-colour and CGA-compatible modes a scanline at a time, and
// linear 8/15/16/24/32-bit SVGA modes through the linear framebuffer.
#pragma once
#include "../../core/stateio.h"
#include <cstdint>
#include <cstring>
#include <vector>

class Vga {
public:
    static constexpr uint32_t VRAM_SIZE = 16u << 20;
    static constexpr int MAX_W = 1280, MAX_H = 1024;
    explicit Vga(uint32_t vramBytes = VRAM_SIZE, int maxWidth = MAX_W, int maxHeight = MAX_H);
    virtual ~Vga() = default;
    virtual void serialize(StateIO& s);
    virtual void reset();

    uint8_t* vram() { return mem.data(); }
    uint32_t vramSize() const { return uint32_t(mem.size()); }

    virtual uint8_t in(uint16_t port);
    virtual void out(uint16_t port, uint8_t v);
    virtual uint16_t dispiRead();
    virtual void dispiWrite(uint16_t v);
    uint16_t dispiIndex = 0;

    // 0xA0000-0xBFFFF
    virtual uint8_t memRead(uint32_t addr);
    virtual void memWrite(uint32_t addr, uint8_t v);
    // The banked window maps straight to video memory (VBE modes): host
    // pointer for a page in A0000-AFFFF, or null.
    virtual uint8_t* bankedPage(uint32_t addr);
    bool vbeEnabled() const { return (dispi[4] & 1) != 0; }
    bool bankChanged = false;        // the machine flushes the CPU's TLB

    // Frame timing and rendering. beginFrame works out the mode; then the
    // machine calls renderLine for each scanline as the beam reaches it.
    virtual void beginFrame();
    virtual void renderLine(int y);
    int totalLines = 449;            // scanlines in a frame
    double lineSeconds = 31.778e-6;
    int visibleLines = 400;
    int vrStart = 412, vrEnd = 414;
    double hDisplayFraction = 0.8;
    // Beam position for the status register: set by the machine.
    int beamLine = 0; double beamFrac = 0;

    // Output of the current frame.
    std::vector<uint32_t> fb;
    int outW = 720, outH = 400;
    double aspect = 1.0;

    // EGA mode (the Amstrad PC1640's IGA): EGA timing, no DAC (the attribute
    // palette's 6-bit rgbRGB values, or RGBI in 200-line modes for a CGA-type
    // monitor), and the switch settings read back through 3C2h.
    bool ega = false;
    uint8_t egaSwitches = 0x09;      // SW1-4: enhanced colour display, 350 lines
    uint8_t misc = 0x67;
    uint8_t seqIndex = 0, seq[8] = {};
    uint8_t crtcIndex = 0, crtc[32] = {};
    uint8_t gcIndex = 0, gc[16] = {};
    uint8_t attrIndex = 0, attr[32] = {};
    bool attrFlip = false;
    uint8_t dacMask = 0xFF, dacReadIndex = 0, dacWriteIndex = 0, dacState = 0;
    int dacComp = 0;
    uint8_t dac[256][3] = {};
    uint32_t palette[256] = {};
    uint8_t featureCtl = 0;
    uint8_t latch[4] = {};
    uint16_t dispi[16] = {};
    int frameCount = 0;

    void dacUpdate(int i);

protected:
    // An accelerated card (Cirrus) builds on this one: it replaces these.
    const int limitW, limitH;        // the biggest picture
    virtual uint32_t displayStart() const { return (uint32_t(crtc[0x0C]) << 8) | crtc[0x0D]; }
    virtual uint32_t displayPitch() const { return uint32_t(crtc[0x13]) * 2; }    // CRTC addresses a row
    uint32_t displayMask = 0xFFFF;   // where the display's addresses wrap

    std::vector<uint8_t> mem;        // planes interleaved: offset*4 + plane (VGA modes); linear for VBE
    // Mode of the current frame
    enum Kind { TEXT, PLANAR, CGA4, CHUNKY, VBE } kind = TEXT;
    int rep = 1, charW = 9, charH = 16, hChars = 80;
    bool blinkOn = false, cursorOn = false;
    uint32_t planeOffsetMask = 0xFFFF;                // where the CPU's addresses wrap
    uint32_t memAddr(uint32_t ma, int rowScan) const;
    uint32_t colour(int index) const;
    void renderText(int y, uint32_t* line);
    void renderGraphics(int y, uint32_t* line);
    void renderVbe(int y, uint32_t* line);
    virtual int mapOffset(uint32_t addr, uint32_t& off) const;
};
