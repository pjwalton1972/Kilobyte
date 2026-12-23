// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// NCR 5380 SCSI controller (as in the Macintosh Plus) with the SCSI bus and
// its targets folded in: selection, the REQ/ACK handshake by hand or by
// pseudo-DMA, and the command / data / status / message phases. Targets
// answer instantly, so there are no timing waits on the bus.
#pragma once
#include "scsidisk.h"

template <class Target> struct Ncr5380Of {
    Target* target[8] = {};

    // registers as written
    uint8_t odr = 0, icr = 0, mr = 0, tcr = 0, ser = 0;

    // the bus as the target drives it
    enum Phase { FREE, MSGOUT, COMMAND, DATAIN, DATAOUT, STATUS, MSGIN };
    Phase phase = FREE;
    int cur = -1;                 // selected target
    bool req = false;
    uint8_t tbyte = 0;            // what the target is putting on the bus
    bool dmaRecv = false, dmaSend = false;
    bool ackSeen = false;         // ACK asserted for the byte in hand

    // The interrupt, for machines that use it: call checkIrq() after anything
    // that can change the bus.
    bool irq = false, endOfDma = false, mismatched = false, connected = false;
    void checkIrq() {
        bool m = (mr & 0x02) && req && !selecting && !phaseMatch();
        if (m && !mismatched) irq = true;                              // the target wants another phase
        mismatched = m;
        bool on = phase != FREE;
        if (connected && !on && (mr & 0x04)) irq = true;               // it has let the bus go
        connected = on;
    }
    // The DMA controller's last byte.
    void eop() { endOfDma = true; dmaSend = false; if ((mr & 0x0A) == 0x0A) irq = true; }

    void reset() {
        irq = endOfDma = mismatched = connected = false;
        odr = icr = mr = tcr = ser = 0;
        busFree();
    }

    void busFree() { phase = FREE; cur = -1; req = false; dmaRecv = dmaSend = false; ackSeen = false; }

    uint8_t busPhaseBits() const {        // MSG C/D I/O
        switch (phase) {
            case MSGOUT: return 6; case COMMAND: return 2; case DATAIN: return 1; case DATAOUT: return 0;
            case STATUS: return 3; case MSGIN: return 7; default: return 0;
        }
    }
    bool phaseMatch() const { return phase != FREE && (tcr & 7) == busPhaseBits(); }
    // Receiving: a byte is waiting. Sending: the output latch is empty (the
    // target takes each byte at once), so DRQ stays up, even after the last.
    bool drq() const { return (mr & 0x02) && ((dmaRecv && req && phaseMatch()) || dmaSend); }

    // Target: put the next byte up (or move on to the next phase) and raise REQ.
    void nextReq() {
        Target* d = cur >= 0 ? target[cur] : nullptr;
        if (!d) { busFree(); return; }
        switch (phase) {
            case DATAIN: if (d->dataLeft()) { tbyte = d->dataIn(); req = true; return; } enter(STATUS); return;
            case DATAOUT: if (d->dataLeft()) { req = true; return; } enter(STATUS); return;
            default: req = true; return;
        }
    }

    void enter(Phase p) {
        phase = p;
        Target* d = target[cur];
        if (p == STATUS) tbyte = d->status;
        else if (p == MSGIN) tbyte = 0;      // COMMAND COMPLETE
        nextReq();
    }

    // The initiator has acknowledged the byte on the bus (out: the byte it drove).
    void handshake(uint8_t out) {
        Target* d = target[cur];
        req = false;
        switch (phase) {
            case MSGOUT: phase = COMMAND; d->startCommand(); break;   // IDENTIFY etc.: ignored
            case COMMAND:
                if (d->commandByte(out)) {
                    if (d->dataLeft()) { phase = d->dataOut ? DATAOUT : DATAIN; if (phase == DATAIN) { pendingIn = true; return; } }
                    else { pendingStatus = true; return; }
                }
                break;
            case DATAOUT: d->dataOutByte(out); if (!d->dataLeft()) { pendingStatus = true; return; } break;
            case DATAIN: if (!d->dataLeft()) { pendingStatus = true; return; } pendingIn = true; return;
            case STATUS: pendingMsg = true; return;
            case MSGIN: pendingFree = true; return;
            default: break;
        }
    }
    bool pendingIn = false, pendingStatus = false, pendingMsg = false, pendingFree = false;

    // ACK released: the target moves on.
    void release() {
        if (cur < 0) return;
        if (pendingFree) { pendingFree = false; busFree(); return; }
        if (pendingMsg) { pendingMsg = false; enter(MSGIN); return; }
        if (pendingStatus) { pendingStatus = false; enter(STATUS); return; }
        if (pendingIn) { pendingIn = false; nextReq(); return; }
        if (phase != FREE) req = true;
    }

    void select() {
        // SEL asserted, BSY not, the target's ID bit on the data bus (driven by DBUS).
        if (phase != FREE || !(icr & 0x04) || (icr & 0x08) || !(icr & 0x01)) return;
        uint8_t ids = odr & 0x7F;
        for (int id = 0; id < 7; id++)
            if ((ids >> id) & 1 && target[id] && target[id]->present()) {
                cur = id;
                phase = MSGOUT;               // BSY up; the phase starts once SEL drops
                req = false;
                selWithAtn = (icr & 0x02) != 0;
                selecting = true;
                return;
            }
    }
    bool selecting = false, selWithAtn = false;

    void afterIcrWrite(uint8_t old) {
        if (icr & 0x80) { busFree(); return; }                       // RST
        if (phase == FREE) { select(); return; }
        if (selecting) {
            if (!(icr & 0x04)) {                                      // SEL dropped: the target takes over
                selecting = false;
                target[cur]->startCommand();
                phase = selWithAtn ? MSGOUT : COMMAND;
                req = true;
            }
            return;
        }
        bool ackNow = icr & 0x10, ackWas = old & 0x10;
        if (ackNow && !ackWas && req) handshake(odr);
        else if (!ackNow && ackWas) release();
    }

    uint8_t read(int reg) {
        switch (reg & 7) {
            case 0: return busData();
            case 1: {
                uint8_t v = icr & 0x9F;
                if ((mr & 0x01) && phase == FREE) v |= 0x40;           // arbitration in progress
                return v;
            }
            case 2: return mr;
            case 3: return uint8_t(tcr & 0x0F);
            case 4: {
                uint8_t v = 0;
                if (icr & 0x80) v |= 0x80;
                if ((phase != FREE) || (icr & 0x08)) v |= 0x40;          // BSY
                if (req && !selecting) v |= 0x20;
                if (!selecting && phase != FREE) v |= uint8_t(busPhaseBits() << 2);
                if (icr & 0x04) v |= 0x02;
                return v;
            }
            case 5: {
                uint8_t v = 0;
                if (endOfDma) v |= 0x80;
                if (drq()) v |= 0x40;
                if (irq) v |= 0x10;
                if (phaseMatch() && !selecting) v |= 0x08;
                if ((mr & 0x04) && phase == FREE && !(icr & 0x08)) v |= 0x04;   // busy lost
                if (icr & 0x02) v |= 0x02;
                if (icr & 0x10) v |= 0x01;
                return v;
            }
            case 6: return busData();
            case 7: irq = false; return 0;
            default: return 0;
        }
    }

    uint8_t busData() const {
        if (phase != FREE && !selecting && (busPhaseBits() & 1) && req) return tbyte;   // target driving
        if (icr & 0x01) return odr;
        return 0;
    }

    void write(int reg, uint8_t v) {
        switch (reg & 7) {
            case 0: odr = v; if (phase == FREE) select(); break;
            case 1: { uint8_t old = icr; icr = v; afterIcrWrite(old); break; }
            case 2: mr = v; if (!(v & 0x02)) { dmaRecv = dmaSend = false; endOfDma = false; } break;
            case 3: tcr = v; break;
            case 4: ser = v; break;
            case 5: dmaSend = true; dmaRecv = false; break;
            case 6: break;                                            // target receive: not used
            case 7: dmaRecv = true; dmaSend = false; break;
        }
    }

    // Pseudo-DMA (DACK): one byte with the whole handshake.
    uint8_t dmaRead() {
        if (!(req && phaseMatch() && (busPhaseBits() & 1))) return 0;
        uint8_t b = tbyte;
        handshake(0);
        release();
        return b;
    }
    void dmaWrite(uint8_t v) {
        odr = v;
        if (!(req && phaseMatch() && !(busPhaseBits() & 1))) return;
        handshake(v);
        release();
    }
};
using Ncr5380 = Ncr5380Of<ScsiDisk>;
