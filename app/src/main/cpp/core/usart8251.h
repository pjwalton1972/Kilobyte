// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 8251 USART (asynchronous use) wired to the WiFi modem's SerialLink.
// The baud rate comes from the machine (bitCycles: CPU cycles per bit, from
// whatever clock drives TxC/RxC); a received byte waits in the link until the
// receive register is free.
#pragma once
#include <cstdint>
#include "machine.h"

class Usart8251 {
public:
    void setup(SerialLink* l) { link = l; }
    void reset() { expectMode = true; mode = 0; cmd = 0; rxRdy = false; txBusy = false; txFull = false; txTime = rxTime = 0; }
    void setBitCycles(double c) { bitCycles = c > 1 ? c : 1; }
    uint8_t read(int r) {
        if (!(r & 1)) { rxRdy = false; return rxData; }
        bool dsr = true;
        return uint8_t((!txFull ? 0x01 : 0) | (rxRdy ? 0x02 : 0) | (!txFull && !txBusy ? 0x04 : 0) | (dsr ? 0x80 : 0));
    }
    void write(int r, uint8_t v) {
        if (!(r & 1)) { txData = v; txFull = true; return; }
        if (expectMode) { mode = v; expectMode = false; return; }
        cmd = v;
        if (v & 0x40) { expectMode = true; cmd = 0; }       // internal reset
    }
    void tick(int cycles) {
        if (!link) return;
        int bits = 1 + 5 + ((mode >> 2) & 3) + ((mode & 0x10) ? 1 : 0) + ((mode >> 6) >= 2 ? 2 : 1);
        double factor = (mode & 3) == 3 ? 64 : (mode & 3) == 2 ? 16 : 1;
        double byteT = bitCycles * factor * bits;
        if (txFull && !txBusy && (cmd & 1)) { link->send(txData); txFull = false; txBusy = true; txTime = byteT; }
        if (txBusy && (txTime -= cycles) <= 0) txBusy = false;
        if (rxTime > 0) rxTime -= cycles;
        if (rxTime <= 0 && !rxRdy && (cmd & 4) && link->pending()) { rxData = link->take(); rxRdy = true; rxTime = byteT; }
    }
    bool rxReady() const { return rxRdy; }
    bool txReady() const { return !txFull && (cmd & 1); }

private:
    SerialLink* link = nullptr;
    bool expectMode = true, rxRdy = false, txBusy = false, txFull = false;
    uint8_t mode = 0, cmd = 0, rxData = 0, txData = 0;
    double bitCycles = 1, txTime = 0, rxTime = 0;
};
