// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// NE2000 Ethernet card (National DP8390 core, 32K of buffer memory, 16-bit
// remote DMA) at 300h, IRQ 10, connected to the virtual LAN in NetStack.
// DOS packet drivers (NE2000.COM), Windows 95/98's NE2000 driver and Linux's
// ne driver all know it.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "../../core/netstack.h"
#include "../../core/stateio.h"

struct Ne2000 {
    static constexpr int BASE = 0x300, IRQ = 10;
    uint8_t mac[6] = { 0x00, 0x00, 0xE8, 0x4B, 0x42, 0x01 };
    uint8_t mem[0x10000] = {};      // 0x0000-0x001F PROM, 0x4000-0xBFFF buffer
    uint8_t cr = 0x21, isr = 0x80, imr = 0, dcr = 0, rcr = 0, tcr = 0;
    uint8_t pstart = 0x40, pstop = 0xC0, bnry = 0x40, curr = 0x40, tpsr = 0x40;
    uint16_t tbcr = 0, rsar = 0, rbcr = 0, crda = 0;
    uint8_t par[6] = {}, mar[8] = {};
    uint8_t tsr = 0, rsr = 0;
    uint8_t cntr[3] = {};
    bool irqLine = false;
    NetStack* net = nullptr;

    void reset() {
        cr = 0x21; isr = 0x80; imr = 0; dcr = 0; rcr = 0; tcr = 0;
        pstart = 0x40; pstop = 0xC0; bnry = curr = tpsr = 0x40;
        tbcr = rsar = rbcr = crda = 0;
        // PROM: the address, each byte doubled for 16-bit reads, then "WW".
        for (int i = 0; i < 6; i++) { mem[i * 2] = mac[i]; mem[i * 2 + 1] = mac[i]; }
        for (int i = 12; i < 28; i++) mem[i] = 0;
        mem[0x1C] = mem[0x1D] = mem[0x1E] = mem[0x1F] = 0x57;
        update();
    }
    void update() { irqLine = (isr & imr & 0x7F) != 0; }
    bool stopped() const { return cr & 1; }

    uint8_t memRead(uint16_t a) const {
        if (a < 0x20) return mem[a];
        if (a >= 0x4000 && a < 0xC000) return mem[a];
        return 0xFF;
    }
    void memWrite(uint16_t a, uint8_t v) { if (a >= 0x4000 && a < 0xC000) mem[a] = v; }

    void dmaStep() {
        rsar++;
        if (pstop && rsar >= uint16_t(pstop << 8) && (cr & 0x18) == 0x08) {}   // reads may run past the ring
        if (rbcr) rbcr--;
        if (!rbcr) { isr |= 0x40; update(); }
    }

    uint8_t read(int reg) {
        int page = cr >> 6;
        if (reg == 0) return cr;
        if (page == 0) {
            switch (reg) {
            case 1: return uint8_t(crda); case 2: return uint8_t(crda >> 8);
            case 3: return bnry; case 4: return tsr; case 5: return 0; case 6: return 0;
            case 7: return isr;
            case 8: return uint8_t(rsar); case 9: return uint8_t(rsar >> 8);
            case 0x0A: return 0x50; case 0x0B: return 0x70;   // RTL8019 ID ("Pp")
            case 0x0C: return rsr;
            case 0x0D: return cntr[0]; case 0x0E: return cntr[1]; case 0x0F: return cntr[2];
            }
        } else if (page == 1) {
            if (reg <= 6) return par[reg - 1];
            if (reg == 7) return curr;
            return mar[reg - 8];
        } else if (page == 2) {
            switch (reg) {
            case 1: return pstart; case 2: return pstop; case 3: return 0; case 4: return tpsr;
            case 0x0C: return uint8_t(rcr | 0xC0); case 0x0D: return uint8_t(tcr | 0xE0);
            case 0x0E: return uint8_t(dcr | 0x80); case 0x0F: return uint8_t(imr | 0x80);
            }
        }
        return 0;
    }

    void write(int reg, uint8_t v) {
        int page = cr >> 6;
        if (reg == 0) {
            cr = uint8_t((v & ~0x04) | (cr & 0x04));
            if (v & 1) { isr |= 0x80; cr = uint8_t((cr & ~0x02) | 0x01); }
            else if (v & 2) { cr &= ~0x01; isr &= ~0x80; }
            if ((v & 0x38) == 0x18 && !stopped()) {
                // "Send packet": remote DMA out of the next received frame.
                rsar = uint16_t(bnry << 8);
                rbcr = uint16_t(mem[(bnry << 8) + 2] | (mem[(bnry << 8) + 3] << 8));
            }
            if ((v & 4) && !stopped()) transmit();
            if ((v & 0x38) == 0x20) { rbcr = 0; isr |= 0x40; }   // abort remote DMA
            update();
            return;
        }
        if (page == 0) {
            switch (reg) {
            case 1: pstart = v; break;
            case 2: pstop = v; break;
            case 3: bnry = v; break;
            case 4: tpsr = v; break;
            case 5: tbcr = uint16_t((tbcr & 0xFF00) | v); break;
            case 6: tbcr = uint16_t((tbcr & 0x00FF) | (v << 8)); break;
            case 7: isr &= uint8_t(~(v & 0x7F)); update(); break;
            case 8: rsar = uint16_t((rsar & 0xFF00) | v); break;
            case 9: rsar = uint16_t((rsar & 0x00FF) | (v << 8)); break;
            case 0x0A: rbcr = uint16_t((rbcr & 0xFF00) | v); break;
            case 0x0B: rbcr = uint16_t((rbcr & 0x00FF) | (v << 8)); break;
            case 0x0C: rcr = v & 0x3F; break;
            case 0x0D: tcr = v & 0x1F; break;
            case 0x0E: dcr = v & 0x7F; break;
            case 0x0F: imr = v & 0x7F; update(); break;
            }
        } else if (page == 1) {
            if (reg <= 6) par[reg - 1] = v;
            else if (reg == 7) curr = v;
            else mar[reg - 8] = v;
        }
    }

    // Remote DMA through the data port (16-bit in word mode).
    uint16_t readData(bool word) {
        uint16_t v;
        if (word) { v = uint16_t(memRead(rsar & 0xFFFE) | (memRead(uint16_t(rsar | 1)) << 8)); dmaStep(); dmaStep(); }
        else { v = memRead(rsar); dmaStep(); }
        wrapRead();
        return v;
    }
    void writeData(uint16_t v, bool word) {
        if (word) { memWrite(rsar & 0xFFFE, uint8_t(v)); memWrite(uint16_t(rsar | 1), uint8_t(v >> 8)); dmaStep(); dmaStep(); }
        else { memWrite(rsar, uint8_t(v)); dmaStep(); }
    }
    void wrapRead() {
        // Reading a received frame wraps around the ring.
        if (pstop && rsar >= uint16_t(pstop << 8) && rsar < 0xC000 + 0x100) rsar = uint16_t(pstart << 8) + (rsar - uint16_t(pstop << 8));
    }

    void transmit() {
        uint16_t start = uint16_t(tpsr << 8);
        size_t n = tbcr;
        if (n > 1536) n = 1536;
        if (net && !(tcr & 0x06)) {
            std::vector<uint8_t> f(n);
            for (size_t i = 0; i < n; i++) f[i] = memRead(uint16_t(start + i));
            net->send(f.data(), f.size());
        }
        // Loopback modes hand the frame straight back.
        if (tcr & 0x06) {
            std::vector<uint8_t> f(n);
            for (size_t i = 0; i < n; i++) f[i] = memRead(uint16_t(start + i));
            receiveFrame(f.data(), f.size());
        }
        tsr = 0x01;
        isr |= 0x02;
        cr &= ~0x04;
        update();
    }

    bool accepts(const uint8_t* f, size_t n) const {
        if (n < 6) return false;
        if (rcr & 0x10) return true;                       // promiscuous
        bool bcast = f[0] == 0xFF && f[1] == 0xFF && f[2] == 0xFF && f[3] == 0xFF && f[4] == 0xFF && f[5] == 0xFF;
        if (bcast) return (rcr & 0x04) != 0;
        if (f[0] & 1) return (rcr & 0x08) != 0;            // multicast (hash ignored)
        return memcmp(f, par, 6) == 0;
    }

    // A frame from the network into the receive ring; false if no room.
    bool receiveFrame(const uint8_t* f, size_t n) {
        if (stopped() || !(cr & 2)) return true;
        if (!accepts(f, n)) return true;
        if (n < 60) n = 60;
        size_t total = n + 4;
        int pages = int((total + 255) / 256);
        int ring = pstop - pstart;
        if (ring <= 0) return true;
        int freePages = bnry > curr ? bnry - curr : ring - (curr - bnry);
        if (bnry == curr) freePages = ring;
        if (pages >= freePages) { isr |= 0x10; update(); return false; }
        int next = curr + pages;
        if (next >= pstop) next -= ring;
        uint16_t a = uint16_t(curr << 8);
        uint8_t hdr[4] = { uint8_t(0x01 | ((f[0] & 1) ? 0x20 : 0)), uint8_t(next), uint8_t(total), uint8_t(total >> 8) };
        auto put = [&](uint8_t b) {
            mem[a] = b;
            a++;
            if (a >= uint16_t(pstop << 8)) a = uint16_t(pstart << 8);
        };
        for (uint8_t b : hdr) put(b);
        for (size_t i = 0; i < n; i++) put(i < n ? f[i] : 0);
        curr = uint8_t(next);
        rsr = hdr[0];
        isr |= 0x01;
        update();
        return true;
    }

    // Take frames from the network while there's room.
    void poll() {
        if (!net) return;
        net->poll();
        std::vector<uint8_t> f;
        for (int i = 0; i < 16 && net->pending(); i++) {
            if (stopped() || !(cr & 2)) { net->receive(f); continue; }
            net->receive(f);
            if (!receiveFrame(f.data(), f.size())) { net->unreceive(std::move(f)); break; }
        }
    }

    void serialize(StateIO& s) {
        s.arr(mac); s.raw(mem, sizeof mem);
        s.v(cr); s.v(isr); s.v(imr); s.v(dcr); s.v(rcr); s.v(tcr);
        s.v(pstart); s.v(pstop); s.v(bnry); s.v(curr); s.v(tpsr);
        s.v(tbcr); s.v(rsar); s.v(rbcr); s.v(crda); s.arr(par); s.arr(mar); s.v(tsr); s.v(rsr); s.arr(cntr); s.v(irqLine);
    }
};
