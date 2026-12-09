// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Zilog Z8530 SCC, as much as serial software needs: asynchronous mode, the
// baud-rate generator, receive / transmit / external-status interrupts and the
// vectored RR2. One channel can be wired to the WiFi modem (SerialLink); the
// other only loops back to itself when local loopback is on.
#pragma once
#include <cstdint>
#include <algorithm>
#include "machine.h"

struct Z8530 {
    uint8_t wr[2][16]{};
    uint8_t ptr = 0;
    uint8_t rx[2]{};
    bool rxAvail[2]{}, rxIP[2]{}, txIP[2]{}, extIP[2]{};
    bool dcdSeen[2]{};
    int32_t rxTime = 0;
    // wiring
    SerialLink* link = nullptr;
    int linkCh = 0;                 // 0 = channel A
    double cpuHz = 1e6;             // the clock tick() is counted in
    double brgHz = 3686400.0;       // RTxC / PCLK feeding the baud-rate generator
    bool dcdAlways = false;         // DCD on whenever the modem is (AT&C0), for firmware that waits for it

    void reset() {
        for (auto& r : wr) std::fill(r, r + 16, 0);
        ptr = 0;
        for (int c = 0; c < 2; c++) { rx[c] = 0; rxAvail[c] = rxIP[c] = txIP[c] = extIP[c] = false; dcdSeen[c] = dcd(c); }
        rxTime = 0;
    }

    bool dcd(int c) const { return c == linkCh && link && link->enabled && (link->carrier || dcdAlways); }

    bool rxIE(int c) const { return (wr[c][1] & 0x18) != 0; }
    bool irq() const {
        if (!(wr[0][9] & 0x08)) return false;            // master interrupt enable
        for (int c = 0; c < 2; c++)
            if ((rxIP[c] && rxIE(c)) || (txIP[c] && (wr[c][1] & 0x02)) || (extIP[c] && (wr[c][1] & 0x01))) return true;
        return false;
    }

    uint8_t rr0(int c) const {
        return uint8_t((rxAvail[c] ? 0x01 : 0) | 0x04 | (dcd(c) ? 0x08 : 0) | 0x20 | 0x40);
    }
    uint8_t rr3() const {
        return uint8_t((extIP[1] && (wr[1][1] & 1) ? 0x01 : 0) | (txIP[1] && (wr[1][1] & 2) ? 0x02 : 0) |
                       (rxIP[1] && rxIE(1) ? 0x04 : 0) | (extIP[0] && (wr[0][1] & 1) ? 0x08 : 0) |
                       (txIP[0] && (wr[0][1] & 2) ? 0x10 : 0) | (rxIP[0] && rxIE(0) ? 0x20 : 0));
    }
    // The highest pending interrupt, as the 3-bit code the vector carries.
    int vectorCode() const {
        uint8_t ip = rr3();
        if (ip & 0x20) return 6;
        if (ip & 0x10) return 4;
        if (ip & 0x08) return 5;
        if (ip & 0x04) return 2;
        if (ip & 0x02) return 0;
        if (ip & 0x01) return 1;
        return 3;
    }
    uint8_t rr2(int c) const {
        uint8_t v = wr[0][2];
        if (c == 0) return v;
        int code = vectorCode();
        if (wr[0][9] & 0x10)                             // status high: V4-V6, reversed
            return uint8_t((v & 0x8F) | ((code & 1) << 6) | ((code & 2) << 4) | ((code & 4) << 2));
        return uint8_t((v & 0xF1) | (code << 1));
    }

    uint8_t read(int c, bool data) {
        if (data) {
            rxAvail[c] = false; rxIP[c] = false;
            return rx[c];
        }
        int r = ptr; ptr = 0;
        switch (r) {
            case 0: case 4: return rr0(c);
            case 1: case 5: return 0x01;                 // all sent
            case 2: case 6: return rr2(c);
            case 3: case 7: return c == 0 ? rr3() : 0;
            case 8: rxAvail[c] = false; rxIP[c] = false; return rx[c];
            case 10: case 14: return 0;
            case 12: return wr[c][12];
            case 13: case 9: return wr[c][13];
            case 15: case 11: return wr[c][15];
            default: return 0;
        }
    }

    void write(int c, bool data, uint8_t v) {
        if (data) { transmit(c, v); return; }
        int r = ptr; ptr = 0;
        if (r == 0) {
            ptr = uint8_t((v & 7) | ((v & 0x38) == 0x08 ? 8 : 0));
            switch ((v >> 3) & 7) {
                case 2: extIP[c] = false; dcdSeen[c] = dcd(c); break;   // reset ext/status interrupts
                case 5: txIP[c] = false; break;                         // reset Tx interrupt pending
                default: break;
            }
            return;
        }
        if (r == 2 || r == 9) {
            wr[0][r] = wr[1][r] = v;
            if (r == 9) {
                int rs = v >> 6;
                if (rs == 3) { uint8_t keep = v & 0x3F; reset(); wr[0][9] = wr[1][9] = keep; }
                else if (rs) chReset(rs == 2 ? 0 : 1);
            }
            return;
        }
        wr[c][r] = v;
    }

    void chReset(int c) {
        rxAvail[c] = rxIP[c] = txIP[c] = extIP[c] = false;
        wr[c][1] &= 0x24; wr[c][3] &= 0xFE; wr[c][5] &= 0x61; wr[c][14] &= 0xC3;
    }

    void transmit(int c, uint8_t v) {
        if (wr[c][14] & 0x10) { rx[c] = v; rxAvail[c] = true; if (rxIE(c)) rxIP[c] = true; }   // local loopback
        else if (c == linkCh && link) link->send(v);
        if (wr[c][1] & 0x02) txIP[c] = true;             // the buffer empties at once
    }

    double baud(int c) const {
        static const int MODE[4] = {1, 16, 32, 64};
        int tc = wr[c][12] | (wr[c][13] << 8);
        double b = brgHz / (2.0 * (tc + 2) * MODE[(wr[c][4] >> 6) & 3]);
        return std::max(50.0, b);
    }

    // Counts `cycles` CPU clocks: modem bytes arrive at the programmed rate,
    // and a change of carrier is an external/status interrupt.
    void tick(int cycles) {
        int c = linkCh;
        bool d = dcd(c);
        if (d != dcdSeen[c]) {
            dcdSeen[c] = d;
            if (wr[c][15] & 0x08) extIP[c] = true;
        }
        if (rxTime > 0) { rxTime -= cycles; return; }
        if (!link || rxAvail[c] || !link->pending() || !(wr[c][3] & 1) || (wr[c][14] & 0x10)) return;
        rx[c] = link->take();
        rxAvail[c] = true;
        if (rxIE(c)) rxIP[c] = true;
        rxTime = int32_t(cpuHz * 10.0 / baud(c));
    }
};
