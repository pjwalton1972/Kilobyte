// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "acia6551.h"
#include <cstring>

// Divisors of the crystal (16x clock) for control register bits 0-3.
static const int DIVISOR[16] = {0, 36864, 24576, 16768, 13696, 12288, 6144, 3072, 1536, 1024, 768, 512, 384, 256, 192, 96};

void Acia6551::reset() {
    cmd = 0; ctrl = 0;
    rdrf = false; tdre = true; overrun = false; irqFlag = false;
    txBusy = false; txTime = rxTime = 0;
}

double Acia6551::byteCycles() const {
    int sel = ctrl & 15;
    // 0: external clock; treat it as the fastest rate.
    double baud = sel ? xtalHz / DIVISOR[sel] : xtalHz / 16.0;
    int bits = 1 + (8 - ((ctrl >> 5) & 3)) + ((ctrl & 0x80) ? 2 : 1) + ((cmd & 0x20) ? 1 : 0);
    return cpuHz * bits / baud;
}

// The interrupt flag is set by events (a byte received, the transmit register
// emptying) and stays until the status register is read.
void Acia6551::updateIrq() {
    if (tdre && (cmd & 0x0C) == 0x04) irqFlag = true;
}

uint8_t Acia6551::read(int r) {
    switch (r & 3) {
        case 0:
            rdrf = false;
            overrun = false;
            return rdr;
        case 1: {
            bool dcd = link && link->carrier;
            uint8_t s = uint8_t((irqFlag ? 0x80 : 0) | (dcd ? 0 : 0x20) | (tdre ? 0x10 : 0) | (rdrf ? 0x08 : 0) | (overrun ? 0x04 : 0));
            // DSR (bit 6) reads low: the modem is ready.
            irqFlag = false;
            return s;
        }
        case 2: return cmd;
        default: return ctrl;
    }
}

void Acia6551::write(int r, uint8_t v) {
    switch (r & 3) {
        case 0:
            tdr = v;
            tdre = false;
            return;
        case 1:                                   // programmed reset
            cmd &= 0xE0;
            overrun = false;
            break;
        case 2: cmd = v; break;
        default: ctrl = v; break;
    }
    updateIrq();
}

void Acia6551::tick(int cycles) {
    if (!link) return;
    // Transmit: the byte in the data register moves to the shifter and goes out a byte time later.
    if (!tdre && !txBusy && (cmd & 1)) { txBusy = true; txTime = byteCycles(); link->send(tdr); tdre = true; updateIrq(); }
    if (txBusy && (txTime -= cycles) <= 0) txBusy = false;
    // Receive: one byte per byte time, only into a free register (DTR on).
    if (rxTime > 0) rxTime -= cycles;
    if (rxTime <= 0 && !rdrf && (cmd & 1) && link->pending()) {
        rdr = link->take();
        rdrf = true;
        rxTime = byteCycles();
        if (!(cmd & 0x02)) irqFlag = true;
    }
}

void Acia6551::save(std::vector<uint8_t>& o) const {
    uint8_t b[STATE_SIZE] = {rdr, tdr, cmd, ctrl, rdrf, tdre, overrun, irqFlag, txBusy};
    o.insert(o.end(), b, b + STATE_SIZE);
}

void Acia6551::load(const uint8_t* p) {
    rdr = p[0]; tdr = p[1]; cmd = p[2]; ctrl = p[3];
    rdrf = p[4]; tdre = p[5]; overrun = p[6]; irqFlag = p[7]; txBusy = p[8];
    txTime = rxTime = 0;
}
