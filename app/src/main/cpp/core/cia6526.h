// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// MOS 6526 CIA: two timers, time-of-day clock, serial port, interrupt
// control, ports. Emulated cycle by cycle, including the pipeline delays of
// the real chip (timer start, force load, one-shot, interrupt output), which
// copy protections and fast loaders measure.
//
// Per cycle the machine calls tick() and then performs any CPU access to the
// chip in the same cycle.
#pragma once
#include <cstdint>
#include "state.h"

class Cia6526 {
public:
    void reset();
    // reg 0-15. extA/extB are the external input levels of the port pins.
    uint8_t read(int reg, uint8_t extA = 0xFF, uint8_t extB = 0xFF);
    uint8_t peekReg(int reg) const;  // read without side effects
    void write(int reg, uint8_t v);
    void tick();                     // advance one cycle
    void todTick();                  // call 10 times a second (50 Hz input / 5)
    void flag() { setIcr(0x10); }    // /FLAG pin negative edge (cassette read)
    bool irq() const { return irqOut; }

    // Port output levels (inputs read high). PB6/PB7 may carry the timer outputs.
    uint8_t portA() const { return pra | ~ddra; }
    uint8_t portB() const;

    void save(StateWriter& w) const;
    void load(StateReader& r);

    uint8_t pra = 0, prb = 0, ddra = 0, ddrb = 0;

private:
    enum State : uint8_t { STOP, WAIT_THEN_COUNT, LOAD_THEN_STOP, LOAD_THEN_COUNT,
                           LOAD_THEN_WAIT_THEN_COUNT, COUNT, COUNT_THEN_STOP };
    struct Timer {
        uint16_t counter = 0xFFFF, latch = 0xFFFF;
        uint8_t cr = 0, newCr = 0;
        bool hasNewCr = false;
        bool loadWhileCounting = false;
        State state = STOP;
        bool pbToggle = false;   // toggle flip-flop for PB6/PB7
        bool pbPulse = false;    // one-cycle pulse output
        uint8_t inputDelay = 0;  // phi2 counting enable, two cycles late
    };
    Timer ta, tb;
    void runTimer(Timer& t, bool check, bool dec, bool& under);
    uint8_t cascade = 0;             // TA underflows on their way into timer B
    void applyCr(Timer& t);
    void setIcr(uint8_t bits);

    uint8_t icr = 0, mask = 0;
    bool irqOut = false;             // /IRQ output (bit 7 of ICR)
    uint8_t irqDelay = 0;            // interrupt condition reaches /IRQ next cycle
    bool icrReadClear = false;
    // serial port (only output mode is meaningful on the C64)
    uint8_t sdr = 0;
    int sdrBits = 0;                 // half-bits left to shift out
    bool sdrPending = false;
    // time of day (BCD) and alarm
    uint8_t tod[4] = {0, 0, 0, 1}, alarm[4] = {0, 0, 0, 0}, latched[4] = {0, 0, 0, 0};
    bool todLatched = false, todStopped = false;
    uint8_t todDiv = 0;
};
