// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Motorola MC6854 ADLC (Advanced Data Link Controller): the Econet interface
// of the BBC Micro, Master, Atom and Archimedes.
//
//   reg 0  read SR1, write CR1
//   reg 1  read SR2, write CR2 (CR1 bit 0 = 0) or CR3 (bit 0 = 1)
//   reg 2  read RX FIFO, write TX FIFO (frame continue)
//   reg 3  read RX FIFO, write TX FIFO (frame terminate) or CR4 (CR1 bit 0 = 1)
//
// Bytes move between the FIFOs and the wire at a steady rate; whole frames go
// to and from the virtual Econet. Interrupts follow status bits as they rise
// (and fall), the way the Acorn network ROMs expect.
#pragma once
#include <cstdint>
#include <cstdio>
#include <deque>
#include <vector>
#include "econet.h"

class Mc6854 : public EconetStation {
public:
    // Cycles (2 MHz) per byte on the wire, and the gap before a frame that
    // arrives is heard (the other station turning its line round).
    static constexpr int BYTE = 64, TURNAROUND = 400;
    // How long the line stays flag-filled after a frame (tests that run
    // computers a whole frame at a time lengthen it).
    static inline int FLAG_FILL = 30000;

    uint8_t station = 0;           // our station number (0 = off the network)

    uint8_t econetId() const override { return station; }
    void econetReceive(const std::vector<uint8_t>& f) override {
        pending.push_back({f, now + TURNAROUND});
    }

    void reset() {
        cr1 = 0xC1; cr2 = 0; cr3 = 0; cr4 = 0;      // the RESET line: both sections in reset
        sr1 = sr2 = 0; irqCause = 0; s2Cause = 0; pse = 0;
        rxFifo.clear(); cur.clear(); curPos = 0; fv = false;
        txFifo.clear(); txBuf.clear(); ctsLatch = false;
        pending.clear(); flagFillUntil = 0; byteTimer = 0;
        interruptEdge = false; txIrqWas = false;
        update(sr1, sr2);
    }

    bool irq() const { return sr1 & 0x80; }
    // An interrupt has just been raised (the NMI line is edge-triggered on the BBC).
    bool takeInterrupt() { bool e = interruptEdge; interruptEdge = false; return e; }

#ifdef ADLC_TRACE
    uint8_t read(int r) { uint8_t v = read_(r); fprintf(stderr, "  adlc%d R%d=%02X  sr1=%02X sr2=%02X fifo=%zu pend=%zu\n", station, r & 3, v, sr1, sr2, rxFifo.size(), pending.size()); return v; }
    void write(int r, uint8_t v) { write_(r, v); fprintf(stderr, "  adlc%d W%d=%02X  sr1=%02X sr2=%02X\n", station, r & 3, v, sr1, sr2); }
    uint8_t read_(int r) {
#else
    uint8_t read(int r) {
#endif
        uint8_t o1 = sr1, o2 = sr2, v;
        switch (r & 3) {
        case 0: return sr1;
        case 1: return sr2;
        default:
            if ((cr1 & 0x40) || rxFifo.empty()) return 0;
            v = rxFifo.front().b;
            rxFifo.pop_front();
            refill();
            update(o1, o2);
            return v;
        }
    }

#ifdef ADLC_TRACE
    void write_(int r, uint8_t v) {
#else
    void write(int r, uint8_t v) {
#endif
        uint8_t o1 = sr1, o2 = sr2;
        switch (r & 3) {
        case 0:
            cr1 = v;
            if (cr1 & 0x20) {                                     // discontinue this frame
                cur.clear(); curPos = 0; rxFifo.clear(); fv = false;
                cr1 &= ~0x20;
            }
            if (cr1 & 0x40) clearRx(true);
            if (cr1 & 0x80) clearTx(true);
            break;
        case 1:
            if (cr1 & 1) { cr3 = v; break; }
            cr2 = v;
            if (cr2 & 0x10) { endFrame(); cr2 &= ~0x10; }        // TX last data
            if (cr2 & 0x20) { clearRx(false); cr2 &= ~0x20; }
            if (cr2 & 0x40) { clearTx(false); cr2 &= ~0x40; }
            break;
        case 2: txByte(v, false); break;
        case 3:
            if (cr1 & 1) { cr4 = v; if (cr4 & 0x20) { txFifo.clear(); txBuf.clear(); cr4 &= ~0x20; } }
            else txByte(v, true);
            break;
        }
        update(o1, o2);
    }

    // Cycles until tick() next does something, and whether an interrupt waits
    // to be taken.
    int untilByte() const { return byteTimer; }
    bool interruptWaiting() const { return interruptEdge; }

    // Time passing: bytes to and from the wire.
    void tick(int cycles) {
        now += uint64_t(cycles);
        byteTimer -= cycles;
        if (byteTimer > 0) return;
        byteTimer += BYTE;
        if (byteTimer <= 0) byteTimer = BYTE;
        uint8_t o1 = sr1, o2 = sr2;
        // transmit: one byte from the FIFO to the wire
        if (!(cr1 & 0x80) && !txFifo.empty()) {
            TxEntry e = txFifo.front();
            txFifo.pop_front();
            txBuf.push_back(e.b);
            if (e.last) sendFrame();
        }
        refill();
        update(o1, o2);
    }

private:
    struct RxEntry { uint8_t b; bool first, last; };
    struct TxEntry { uint8_t b; bool last; };
    struct Pending { std::vector<uint8_t> f; uint64_t at; };

    uint8_t cr1 = 0xC1, cr2 = 0, cr3 = 0, cr4 = 0;
    uint8_t sr1 = 0, sr2 = 0;
    uint8_t irqCause = 0, s2Cause = 0;
    int pse = 0;
    bool fv = false, ctsLatch = false, interruptEdge = false, txIrqWas = false;
    std::deque<RxEntry> rxFifo;
    std::vector<uint8_t> cur;
    size_t curPos = 0;
    std::deque<Pending> pending;
    std::deque<TxEntry> txFifo;
    std::vector<uint8_t> txBuf;
    uint64_t now = 0, flagFillUntil = 0;
    int byteTimer = 0;

    bool twoByte() const { return cr2 & 0x02; }
    bool flagFill() const { return now < flagFillUntil; }

    void clearRx(bool hard) {
        sr1 &= ~(0x02 | 0x08);
        fv = false;
        s2Cause = 0;
        if ((cr2 & 0x01) && pse > 0 && !hard) { if (++pse > 4) pse = 0; }
        else pse = 0;
        if (hard) { rxFifo.clear(); cur.clear(); curPos = 0; pse = 0; }
    }

    void clearTx(bool hard) {
        sr1 &= ~(0x10 | 0x20 | 0x40);
        ctsLatch = false;
        if (hard) { txFifo.clear(); txBuf.clear(); }
    }

    void txByte(uint8_t v, bool last) {
        if (cr1 & 0x80) return;
        txFifo.push_back({v, last});
    }

    void endFrame() {
        if (!txFifo.empty()) txFifo.back().last = true;
        else if (!txBuf.empty()) sendFrame();
    }

    void sendFrame() {
        std::vector<uint8_t> f;
        f.swap(txBuf);
        flagFillUntil = now + FLAG_FILL;
        if (!f.empty()) Econet::net().transmit(this, f);       // (Amcom's E-Net sends short frames)
    }

    // Move bytes of the frame being received into the FIFO.
    void refill() {
        if (cr1 & 0x40) return;
        if (cur.empty() && !pending.empty() && rxFifo.empty() && pending.front().at <= now) {
            cur = std::move(pending.front().f);
            pending.pop_front();
            curPos = 0;
            flagFillUntil = now + FLAG_FILL;
        }
        while (!cur.empty() && rxFifo.size() < 3) {
            bool first = curPos == 0, last = curPos + 1 == cur.size();
            rxFifo.push_back({cur[curPos++], first, last});
            if (last) { cur.clear(); curPos = 0; flagFillUntil = now + FLAG_FILL; break; }
        }
    }

    // Recompute the status registers and raise or drop the interrupt.
    void update(uint8_t o1, uint8_t o2) {
        bool rxRs = cr1 & 0x40, txRs = cr1 & 0x80;
        // ---- SR2
        uint8_t s2 = sr2 & (0x08 | 0x10 | 0x20 | 0x40);       // abort, error, DCD, overrun: latched (never set here)
        if (!rxRs) {
            if (!rxFifo.empty() && rxFifo.front().first) s2 |= 0x01;            // address present
            if (!rxFifo.empty() && rxFifo.front().last) fv = true;              // the frame's last byte is next
            if (fv) s2 |= 0x02;
            bool idle = rxFifo.empty() && cur.empty() && !fv && !flagFill();
            if (idle) s2 |= 0x04;
            if (rxFifo.size() >= (twoByte() ? 2u : 1u)) s2 |= 0x80;            // receive data available
        }
        sr2 = s2;
        if (cr2 & 0x01) {                                        // prioritised status
            if (pse <= 1 && (sr2 & 0x7A)) { pse = 1; sr2 &= ~(0x01 | 0x04 | 0x80); }
            else if (pse <= 2 && (sr2 & 0x04)) { pse = 2; sr2 &= ~(0x01 | 0x80); }
            else if (pse <= 3 && (sr2 & 0x01)) { pse = 3; sr2 &= ~0x80; }
            else if (sr2 & 0x80) { pse = 4; sr2 &= ~0x02; }
            else pse = 0;
        } else pse = 0;
        // ---- SR1
        uint8_t s1 = sr1 & (0x02 | 0x80);                       // S2RQ and IRQ: worked out below
        if (sr2 & 0x80) s1 |= 0x01;
        if (flagFill() && (cr3 & 0x10)) s1 |= 0x08;           // flag detect (when enabled)
        bool ctsLine = !(cr2 & 0x80);                           // CTS is high until RTS is asserted
        if (!ctsLine) ctsLatch = false;                         // clock present and RTS asserted
        else ctsLatch = true;
        if (ctsLatch) s1 |= 0x10;
        if (!txRs) {
            if (!(cr2 & 0x08)) {                                 // TDRA mode
                size_t room = twoByte() ? 2 : 3;
                if (txFifo.size() < room && !ctsLatch && !(sr2 & 0x20)) s1 |= 0x40;
            } else if (txFifo.empty()) s1 |= 0x40;              // frame complete
        }
        sr1 = s1;
        // ---- S2RQ: a new bit in SR2
        uint8_t new2 = (sr2 ^ o2) & sr2 & 0x7F;
        if (!(cr1 & 0x02)) new2 = 0;
        if (new2) { sr1 |= 0x02; s2Cause |= new2; }
        else if (!(sr2 & s2Cause)) { sr1 &= ~0x02; s2Cause = 0; }
        // ---- IRQ. The receiver interrupts when status bits rise (and stops
        // when they fall); the transmitter's is a level: TIE and TDRA/FC (or underrun).
        uint8_t new1 = (sr1 ^ o1) & sr1 & (0x01 | 0x02 | 0x08);
        if (!(cr1 & 0x02)) new1 = 0;
        if (new1) { irqCause |= new1; interruptEdge = true; }
        uint8_t gone = (sr1 ^ o1) & o1 & (0x01 | 0x02 | 0x08);
        if (!(cr1 & 0x02)) gone = irqCause;
        if (gone) {
            irqCause &= ~gone;
            if (irqCause && (cr2 & 0x01)) interruptEdge = true;
        }
        bool txIrq = (cr1 & 0x04) && (sr1 & (0x20 | 0x40));
        if (txIrq && !txIrqWas) interruptEdge = true;
        txIrqWas = txIrq;
        if (irqCause || txIrq) sr1 |= 0x80; else sr1 &= ~0x80;
    }
};
