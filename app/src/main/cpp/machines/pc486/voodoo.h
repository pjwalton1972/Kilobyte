// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 3dfx Voodoo Graphics (SST-1): the PCI 3D accelerator that takes over the
// monitor from the VGA card while a game runs. The frame buffer interface chip
// (registers, linear frame buffer, triangle set-up, pixel pipeline, video), one
// or two texture units, their memories, and the ICS5342 or AT&T 20C409 RAMDAC
// that Glide programs. Triangles are queued to worker threads, which share the
// scanlines out between them; the picture never depends on how many there are.
#pragma once
#include "../../core/stateio.h"
#include <cstdint>
#include <functional>
#include <memory>

class Voodoo {
public:
    struct Options {
        int fbMB = 2;               // 2 or 4
        int tmus = 1;               // 1 or 2
        int tmuMB = 2;              // each texture unit's memory: 2 or 4
        enum Dac { ICS5342, ATT20C409 } dac = ICS5342;
        int threads = -1;           // 0: draw as the CPU asks; 1-3 workers; -1: to suit this computer
    };
    Voodoo() : Voodoo(Options()) {}
    explicit Voodoo(const Options& o);
    ~Voodoo();
    Voodoo(const Voodoo&) = delete;
    Voodoo& operator=(const Voodoo&) = delete;

    void reset();
    void serialize(StateIO& s);         // both ways; the options must match
    void setThreads(int n);

    // Emulated time in seconds, for the retrace, swaps and beam position. Read
    // at accesses that depend on it.
    std::function<double()> clock;
    void setTime(double seconds) { manualTime = seconds; }     // when there is no clock function

    // PCI configuration space (function 0)
    uint8_t cfgRead(int reg);
    void cfgWrite(int reg, uint8_t v);
    uint32_t cfgRead32(int reg);
    void cfgWrite32(int reg, uint32_t v);
    // The 16 MB window's address, or 0 while memory accesses are off
    uint32_t memBase();

    // The 16 MB window; addr is relative to its base
    uint32_t read32(uint32_t addr);
    uint16_t read16(uint32_t addr);
    uint8_t read8(uint32_t addr) { return uint8_t(read16(addr & ~1u) >> (8 * (addr & 1))); }
    void write32(uint32_t addr, uint32_t v);
    void write16(uint32_t addr, uint16_t v);
    void write8(uint32_t addr, uint8_t v);      // pairs of bytes make 16-bit writes
    // A CPU that wrote with the PCI FIFO full, or read past a waiting swap,
    // would have been held for this long. Reading it clears it; ignoring it only
    // makes those moments quicker than the real card.
    double takeStall();
    // With this set the CPU really is held: called in the middle of such an
    // access, it moves the clock on by that many seconds.
    std::function<void(double)> hold;

    // Video. While active() is true the monitor shows the Voodoo, not the VGA.
    bool active();
    void size(int& w, int& h);
    double refreshHz();
    double nextRetrace();               // the clock's time when the next vertical sync starts
    // Up to 1024 x 1024 pixels, 0xFFRRGGBB, w to a row
    void render(uint32_t* out, int& w, int& h);
    uint32_t swapCount();               // buffer swaps done, for a frame counter

    // Draws every pixel the slow, literal way (for tests)
    void setReference(bool on);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    double manualTime = 0;
};
