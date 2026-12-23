// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// AMD Am7990 LANCE Ethernet controller, on the virtual LAN in NetStack. It
// reads its set-up and its rings of buffers from the computer's memory.
#pragma once
#include <cstdint>
#include <vector>
#include "../../core/netstack.h"
#include "../../core/stateio.h"

struct Lance {
    enum : uint16_t { ERR = 0x8000, MISS = 0x1000, MERR = 0x0800, RINT = 0x0400, TINT = 0x0200, IDON = 0x0100, INTR = 0x0080,
                      INEA = 0x0040, RXON = 0x0020, TXON = 0x0010, TDMD = 0x0008, STOP = 0x0004, STRT = 0x0002, INIT = 0x0001 };
    uint16_t csr0 = STOP, csr1 = 0, csr2 = 0, csr3 = 0, rap = 0;
    uint16_t mode = 0;
    uint8_t mac[6] = {};
    uint32_t rxRing = 0, txRing = 0;
    int rxLen = 0, txLen = 0, rxAt = 0, txAt = 0;
    NetStack* net = nullptr;

    void reset() { csr0 = STOP; csr3 = 0; rap = 0; }
    bool irq() const { return (csr0 & INEA) && (csr0 & (0x7F00 & ~0x2000)); }
    uint16_t read(bool address) const {
        if (address) return rap;
        switch (rap) {
            case 0: return uint16_t(csr0 | ((csr0 & 0x7800) ? ERR : 0) | ((csr0 & 0x7F00) ? INTR : 0));
            case 1: return csr1;
            case 2: return csr2;
            default: return csr3;
        }
    }
    // Mem: read16(address), write16(address, value), 24-bit addresses.
    template <class Mem> void write(bool address, uint16_t v, Mem& m) {
        if (address) { rap = v & 3; return; }
        if (rap == 0) {
            if (v & STOP) { csr0 = STOP; return; }
            csr0 &= uint16_t(~(v & 0x7F00));                          // written ones clear
            csr0 = uint16_t((csr0 & ~INEA) | (v & INEA));
            if (v & INIT) { start(m); csr0 = uint16_t((csr0 & ~STOP) | INIT | IDON); }
            if (v & STRT) { csr0 = uint16_t((csr0 & ~STOP) | STRT); if (!(mode & 1)) csr0 |= RXON; if (!(mode & 2)) csr0 |= TXON; rxAt = txAt = 0; }
            if (v & TDMD) transmit(m);
        } else if (csr0 & STOP) {
            if (rap == 1) csr1 = v & 0xFFFE;
            if (rap == 2) csr2 = v & 0xFF;
            if (rap == 3) csr3 = v & 7;
        }
    }
    template <class Mem> void poll(Mem& m) {
        if (!(csr0 & STRT) || !net) return;
        transmit(m);
        net->poll();
        std::vector<uint8_t> f;
        while (net->pending() && (csr0 & RXON)) {
            uint32_t d = rxRing + uint32_t(rxAt) * 8;
            if (!(m.read16(d + 2) & 0x8000)) return;                  // no buffer free: it waits
            if (!net->receive(f)) return;
            if (f.size() < 60) f.resize(60);
            f.resize(f.size() + 4);                                   // the checksum
            size_t at = 0;
            bool first = true;
            while (at < f.size()) {
                d = rxRing + uint32_t(rxAt) * 8;
                uint16_t w1 = m.read16(d + 2);
                if (!(w1 & 0x8000)) { csr0 |= MISS; return; }
                uint32_t to = uint32_t(w1 & 0xFF) << 16 | m.read16(d);
                size_t room = size_t(0x1000 - (m.read16(d + 4) & 0xFFF)) & 0xFFF, n = std::min(room, f.size() - at);
                for (size_t i = 0; i < n; i++) putByte(m, to + uint32_t(i), f[at + i]);
                at += n;
                bool last = at >= f.size();
                if (last) m.write16(d + 6, uint16_t(f.size()));
                m.write16(d + 2, uint16_t((w1 & 0xFF) | (first ? 0x0200 : 0) | (last ? 0x0100 : 0)));
                first = false;
                rxAt = (rxAt + 1) % rxLen;
                if (!n) break;
            }
            csr0 |= RINT;
        }
    }
    void io(StateIO& s) {
        s.v(csr0); s.v(csr1); s.v(csr2); s.v(csr3); s.v(rap); s.v(mode); s.arr(mac);
        s.v(rxRing); s.v(txRing); s.v(rxLen); s.v(txLen); s.v(rxAt); s.v(txAt);
        rxLen = std::clamp(rxLen, 1, 128); txLen = std::clamp(txLen, 1, 128);
        rxAt = std::clamp(rxAt, 0, rxLen - 1); txAt = std::clamp(txAt, 0, txLen - 1);
    }

private:
    template <class Mem> void putByte(Mem& m, uint32_t a, uint8_t v) {
        if (!(csr3 & 4)) a ^= 1;                                      // BSWP: the 68000's byte order
        uint16_t w = m.read16(a & ~1u);
        m.write16(a & ~1u, a & 1 ? uint16_t((w & 0xFF00) | v) : uint16_t((w & 0xFF) | v << 8));
    }
    template <class Mem> uint8_t getByte(Mem& m, uint32_t a) {
        if (!(csr3 & 4)) a ^= 1;
        uint16_t w = m.read16(a & ~1u);
        return uint8_t(a & 1 ? w : w >> 8);
    }
    template <class Mem> void start(Mem& m) {
        uint32_t b = uint32_t(csr2) << 16 | csr1;
        mode = m.read16(b);
        for (uint32_t i = 0; i < 3; i++) { uint16_t w = m.read16(b + 2 + i * 2); mac[i * 2] = uint8_t(w); mac[i * 2 + 1] = uint8_t(w >> 8); }
        uint16_t r = m.read16(b + 18), t = m.read16(b + 22);
        rxRing = (uint32_t(r & 0xFF) << 16 | m.read16(b + 16)) & ~7u; rxLen = 1 << (r >> 13);
        txRing = (uint32_t(t & 0xFF) << 16 | m.read16(b + 20)) & ~7u; txLen = 1 << (t >> 13);
        rxAt = txAt = 0;
    }
    template <class Mem> void transmit(Mem& m) {
        if (!(csr0 & TXON)) return;
        std::vector<uint8_t> f;
        for (int k = 0; k < txLen; k++) {
            uint32_t d = txRing + uint32_t(txAt) * 8;
            uint16_t w1 = m.read16(d + 2);
            if (!(w1 & 0x8000)) break;
            if (w1 & 0x0200) f.clear();
            uint32_t from = uint32_t(w1 & 0xFF) << 16 | m.read16(d);
            int n = (0x1000 - (m.read16(d + 4) & 0xFFF)) & 0xFFF;
            for (int i = 0; i < n; i++) f.push_back(getByte(m, from + uint32_t(i)));
            if ((w1 & 0x0100) && net && f.size() >= 14) { if (f.size() < 60) f.resize(60); net->send(f.data(), f.size()); }
            m.write16(d + 6, 0);
            m.write16(d + 2, uint16_t(w1 & 0x03FF));
            txAt = (txAt + 1) % txLen;
            csr0 |= TINT;
        }
    }
};
