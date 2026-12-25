// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// KeyLargo's USB controller, an OHCI one (Open Host Controller Interface for USB, release 1.0a), with nothing plugged
// in: Mac OS 9 won't start without a controller. Its two ports are empty, so there are never transfers to carry out.
#include "imac.h"

enum { CONTROL = 1, CMD, INTST, INTEN, INTDIS, HCCA, FMINT = 13, FMREM, FMNUM, PERIODIC, LSTHR, RH_A, RH_B, RH_STATUS, RH_PORT };
enum : uint32_t { SF = 4, RD = 8, FNO = 0x20, RHSC = 0x40, OC = 0x40000000, MIE = 0x80000000 };

void Ohci::reset() {
    memset(r, 0, sizeof r);
    r[0] = 0x10; r[FMINT] = 0x2EDF; r[LSTHR] = 0x628; r[RH_A] = 0x02000200u | PORTS;       // always powered
}

uint32_t Ohci::read(uint32_t off, uint64_t now, uint64_t frameLen) const {
    const uint32_t n = off >> 2; if (n >= REGS) return 0;
    if (n == INTDIS) return r[INTEN];
    if (n == FMREM && running() && frameLen) {               // the bits left of this frame
        const uint64_t left = frameAt > now ? frameAt - now : 0;
        return uint32_t(std::min<uint64_t>(left * 12000 / frameLen, r[FMINT] & 0x3FFF)) | (r[FMINT] & 0x80000000u);
    }
    return r[n];
}

void Ohci::write(uint32_t off, uint32_t v, uint64_t now, uint64_t frameLen) {
    const uint32_t n = off >> 2; if (n >= REGS) return;
    switch (n) {
    case 0: case 7: case FMREM: case FMNUM: return;          // read only
    case CONTROL: {
        const bool was = running(); r[n] = v & 0x7FF;
        if (running() && !was) frameAt = now + frameLen;
        if (!running()) frameAt = ~0ull;
        return;
    }
    case CMD:
        if (v & 1) { const uint32_t c = r[CONTROL] & 0x100; reset(); r[CONTROL] = c | 0xC0; frameAt = ~0ull; }      // reset: suspended after it
        else r[n] |= v & 0xE;
        return;
    case INTST: r[n] &= ~v; return;
    case INTEN: r[n] |= v & 0xC000007F; return;
    case INTDIS: r[INTEN] &= ~v; return;
    case HCCA: r[n] = v & 0xFFFFFF00u; return;
    case RH_A: r[n] = (v & 0xFF001B00u) | (r[n] & 0x400) | PORTS; return;
    case RH_STATUS:
        if (v & 0x8000) r[n] |= 0x8000;                      // wake when something's plugged in
        if (v & 0x80000000u) r[n] &= ~0x8000u;
        if (v & 0x10000) for (int i = 0; i < PORTS; i++) r[RH_PORT + i] |= 0x100;
        if (v & 1) for (int i = 0; i < PORTS; i++) r[RH_PORT + i] &= ~0x100u;
        return;
    case RH_PORT: case RH_PORT + 1:
        r[n] &= ~(v & 0x1F0000u);                            // changes seen
        if (v & 0x100) r[n] |= 0x100;
        if (v & 0x200) r[n] &= ~0x100u;
        if (v & 0x16) { r[n] |= 0x10000; r[INTST] |= RHSC; } // enable, suspend or reset an empty port: "it changed" is the answer
        return;
    default: r[n] = v; return;
    }
}

// The end of a frame, each millisecond. ram: where the shared area is, for the frame's number.
void Ohci::frame(uint8_t* ram, uint32_t ramSize, uint64_t frameLen) {
    const uint16_t was = uint16_t(r[FMNUM]), num = uint16_t(was + 1);
    r[FMNUM] = num; frameAt += frameLen; r[INTST] |= SF;
    if ((was ^ num) & 0x8000) r[INTST] |= FNO;
    if (r[HCCA] && uint64_t(r[HCCA]) + 256 <= ramSize) { uint8_t* p = ram + r[HCCA] + 0x80; p[0] = uint8_t(num); p[1] = uint8_t(num >> 8); p[2] = p[3] = 0; }
}

bool Ohci::irq() const { return (r[INTEN] & MIE) && (r[INTST] & r[INTEN] & 0x4000007F); }

void Ohci::serialize(StateIO& s) { s.arr(r); s.v(frameAt); }
