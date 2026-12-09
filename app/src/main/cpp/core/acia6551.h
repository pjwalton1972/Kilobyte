// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// MOS/Rockwell 6551 ACIA, wired to the WiFi modem's SerialLink: the serial
// chip of the C64 Swiftlink cartridge, the Plus/4 and the Apple II Super
// Serial Card. Transmit and receive run at the programmed baud rate; a byte
// waits in the link until the receive register is free, so nothing overruns.
#pragma once
#include <cstdint>
#include <vector>
#include "machine.h"

class Acia6551 {
public:
    // clockHz: the machine's CPU clock (tick() counts its cycles);
    // xtal: the ACIA's crystal (1.8432 MHz normally, 3.6864 MHz on the Swiftlink).
    void setup(SerialLink* l, double clockHz, double xtal = 1843200.0) { link = l; cpuHz = clockHz; xtalHz = xtal; }
    void reset();
    uint8_t read(int r);
    void write(int r, uint8_t v);
    void tick(int cycles);
    bool irq() const { return irqFlag; }

    void save(std::vector<uint8_t>& o) const;
    void load(const uint8_t* p);
    static constexpr int STATE_SIZE = 16;

private:
    SerialLink* link = nullptr;
    double cpuHz = 1000000.0, xtalHz = 1843200.0;
    uint8_t rdr = 0, tdr = 0, cmd = 0, ctrl = 0;
    bool rdrf = false, tdre = true, overrun = false, irqFlag = false;
    bool txBusy = false;
    double txTime = 0, rxTime = 0;      // CPU cycles until the shifting byte is done
    double byteCycles() const;
    void updateIrq();
};
