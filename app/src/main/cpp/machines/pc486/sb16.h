// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Creative Sound Blaster 16 (DSP 4.05) at 220h, IRQ 5, DMA 1 and 5 (or as the
// mixer's registers 80h and 81h set them), with its mixer, the YMF262 (OPL3)
// FM synthesiser at 388h / 220h and an MPU-401 in UART mode at 330h (with
// nothing plugged into its MIDI port).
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
    bool irqLine = false;             // 8-bit and 16-bit share it
    int irqNumber() const;            // from mixer register 80h: 5, 7, 10 or 9

    void serialize(StateIO& s);
    void serializeMore(StateIO& s);   // added since version 2 of the 486's states
    void reset();
    uint8_t read(int port);           // port - 0x220
    void write(int port, uint8_t v);
    uint8_t mpuRead(int port);        // port - 0x330
    void mpuWrite(int port, uint8_t v);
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
    enum Kind : uint8_t { PLAY, RECORD, SILENCE, ADPCM4, ADPCM26, ADPCM2 } kind = PLAY;
    uint32_t tcRate = 22050;          // from the time constant: bytes a second, both channels
    bool byTc = true;                 // the rate was last set by a time constant
    // ADPCM: the level, the step (a shift), and what's left of the byte
    bool needRef = false;
    uint8_t adLevel = 0x80, adStep = 0, adByte = 0, adLeft = 0;
    std::deque<uint8_t> mpuQ;
    bool mpuUart = false;
    uint8_t asp[256] = {};

    void command();
    void mixerReset();
    void resetDsp();
    void startDma(bool sixteen, bool autoinit, bool st, bool sign, uint32_t len, Kind k = PLAY);
    void startOld(bool autoinit, uint32_t len, Kind k = PLAY, bool ref = false);
    int dmaChannel() const;
    bool fetchByte(uint8_t& b);
    void fetchAdpcm();
    void used(uint32_t n);
    void fetchFrame();
    void raiseIrq(bool sixteen);
    void updateIrq() { irqLine = irq8 || irq16; }
    int vol(int reg) const;
};
