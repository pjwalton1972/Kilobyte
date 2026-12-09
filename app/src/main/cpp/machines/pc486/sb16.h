// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Creative Sound Blaster 16 (DSP 4.05) at 220h, IRQ 5, DMA 1 and 5, with
// its mixer and the YMF262 (OPL3) FM synthesiser at 388h / 220h.
#pragma once
#include "../../core/stateio.h"
#include <cstdint>
#include <cstring>
#include <deque>
#include "chipset.h"
#include "opl3.h"

class Sb16 {
public:
    Dma8237* dma = nullptr;
    Opl3 opl;
    bool irqLine = false;             // IRQ 5 (8-bit and 16-bit share it)

    void serialize(StateIO& s);
    void reset();
    uint8_t read(int port);           // port - 0x220
    void write(int port, uint8_t v);
    uint8_t oplRead(int bank) { return opl.status(); }
    void oplWrite(int addrPort, int bank, uint8_t v);
    void tick(double seconds) { opl.tick(seconds); if (resetDelay > 0 && (resetDelay -= seconds) <= 0) outQ.push_back(0xAA); }
    // One output frame at 44.1 kHz: adds the DSP and FM into l/r.
    void mix(int32_t& l, int32_t& r);
    uint8_t mixer[256] = {};

private:
    std::deque<uint8_t> outQ;
    uint8_t cmd = 0;
    int need = 0, got = 0;
    uint8_t args[4] = {};
    uint8_t oplAddr[2] = {};
    double resetDelay = 0;
    uint8_t testReg = 0;
    bool speaker = false;
    // DMA playback
    bool active = false, paused = false, autoInit = false, is16 = false, stereo = false, isSigned = false;
    bool exitAuto = false;
    uint32_t rate = 22050;
    uint32_t blockLen = 0, left = 0;   // samples (each channel counts)
    double phase = 0;
    int16_t curL = 0, curR = 0;
    int16_t directLevel = 0;
    bool irq8 = false, irq16 = false;
    uint32_t blockSize = 0x7FF;

    void command();
    void startDma(bool sixteen, bool autoinit, bool st, bool sign, uint32_t len);
    void fetchFrame();
    void raiseIrq(bool sixteen);
    void updateIrq() { irqLine = irq8 || irq16; }
    int vol(int reg) const;
};
