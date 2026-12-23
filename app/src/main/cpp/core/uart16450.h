// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 8250/16450 UART (a PC serial port) wired to the WiFi modem's SerialLink.
// Bytes move at the divisor's baud rate (115200 / divisor); the modem holds
// CTS and DSR, and DCD follows the connection.
#pragma once
#include <cstdint>
#include <vector>
#include "machine.h"

class Uart16450 {
public:
    void setup(SerialLink* l, double clockHz) { link = l; cpuHz = clockHz; }
    void reset() {
        rbr = ier = lcr = mcr = scr = 0; dll = 12; dlm = 0;
        lsr = 0x60; msr = 0; thrPending = false; txFull = false; txTime = rxTime = 0; lastDcd = false;
    }
    uint8_t read(int r) {
        bool dlab = lcr & 0x80;
        uint8_t v = 0xFF;
        switch (r & 7) {
            case 0: if (dlab) return dll; v = rbr; lsr &= uint8_t(~1); break;
            case 1: return dlab ? dlm : uint8_t(ier & 0x0F);
            case 2:
                if ((ier & 4) && (lsr & 0x1E)) v = 0x06;
                else if ((ier & 1) && (lsr & 1)) v = 0x04;
                else if ((ier & 2) && thrPending) { v = 0x02; thrPending = false; }
                else if ((ier & 8) && (msr & 0x0F)) v = 0x00;
                else v = 0x01;
                break;
            case 3: return lcr;
            case 4: return mcr;
            case 5: v = lsr; lsr &= uint8_t(~0x1E); break;
            case 6: updateMsr(); v = msr; msr &= 0xF0; break;
            default: return scr;
        }
        return v;
    }
    void write(int r, uint8_t v) {
        bool dlab = lcr & 0x80;
        switch (r & 7) {
            case 0:
                if (dlab) { dll = v; return; }
                if (mcr & 0x10) { rbr = v; lsr |= 1; thrPending = true; return; }   // loopback
                thr = v; txFull = true; lsr &= uint8_t(~0x60);
                thrPending = false;                  // the write answers the interrupt; the next one is a new edge
                break;
            case 1:
                if (dlab) { dlm = v; return; }
                if ((v & 2) && !(ier & 2) && (lsr & 0x20)) thrPending = true;
                ier = v & 0x0F;
                break;
            case 3: lcr = v; break;
            case 4: mcr = v & 0x1F; break;
            case 7: scr = v; break;
            default: break;
        }
    }
    void tick(int cycles) {
        if (!link) return;
        double byteT = cpuHz * 10.0 * double(dll | (dlm << 8) ? (dll | (dlm << 8)) : 1) / 115200.0;
        if (txFull && txTime <= 0) {
            link->send(thr);
            txFull = false;
            txTime = byteT;
            lsr |= 0x20;
            thrPending = true;
        }
        if (txTime > 0 && (txTime -= cycles) <= 0) lsr |= 0x40;
        if (rxTime > 0) rxTime -= cycles;
        if (rxTime <= 0 && !(lsr & 1) && link->pending() && !(mcr & 0x10)) {
            rbr = link->take();
            lsr |= 1;
            rxTime = byteT;
        }
        updateMsr();
    }
    // The interrupt line (OUT2 gates it onto the bus on a PC).
    bool irq() const {
        bool line = ((ier & 1) && (lsr & 1)) || ((ier & 2) && thrPending) || ((ier & 4) && (lsr & 0x1E)) || ((ier & 8) && (msr & 0x0F));
        return line && (mcr & 0x08);
    }
    void save(std::vector<uint8_t>& o) const {
        uint8_t b[12] = {rbr, ier, lcr, mcr, lsr, msr, scr, dll, dlm, thr, thrPending, txFull};
        o.insert(o.end(), b, b + 12);
    }
    void load(const uint8_t* p) {
        rbr = p[0]; ier = p[1]; lcr = p[2]; mcr = p[3]; lsr = p[4]; msr = p[5]; scr = p[6]; dll = p[7]; dlm = p[8];
        thr = p[9]; thrPending = p[10]; txFull = p[11]; txTime = rxTime = 0;
    }
    static constexpr int STATE_SIZE = 12;

private:
    SerialLink* link = nullptr;
    double cpuHz = 4772727.0;
    uint8_t rbr = 0, ier = 0, lcr = 0, mcr = 0, lsr = 0x60, msr = 0, scr = 0, dll = 12, dlm = 0, thr = 0;
    bool thrPending = false, txFull = false, lastDcd = false;
    double txTime = 0, rxTime = 0;
    void updateMsr() {
        if (mcr & 0x10) return;
        bool dcd = link && link->carrier;
        uint8_t m = uint8_t(0x30 | (dcd ? 0x80 : 0));
        if (dcd != lastDcd) { msr |= 0x08; lastDcd = dcd; }
        msr = uint8_t((msr & 0x0F) | m);
    }
};
