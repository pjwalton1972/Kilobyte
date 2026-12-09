// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "cia6526.h"

void Cia6526::reset() {
    pra = prb = ddra = ddrb = 0;
    ta = Timer(); tb = Timer();
    icr = mask = 0;
    irqOut = false; irqDelay = 0; icrReadClear = false; cascade = 0;
    sdr = 0; sdrBits = 0; sdrPending = false;
    tod[0] = tod[1] = tod[2] = 0; tod[3] = 1;
    todLatched = todStopped = false;
}

uint8_t Cia6526::portB() const {
    uint8_t v = prb | ~ddrb;
    if (ta.cr & 2) v = (v & ~0x40) | (((ta.cr & 4) ? ta.pbToggle : ta.pbPulse) ? 0x40 : 0);
    if (tb.cr & 2) v = (v & ~0x80) | (((tb.cr & 4) ? tb.pbToggle : tb.pbPulse) ? 0x80 : 0);
    return v;
}

void Cia6526::setIcr(uint8_t bits) {
    icr |= bits;
    if (icr & mask & 0x1F) irqDelay |= 1;
}

uint8_t Cia6526::peekReg(int reg) const {
    switch (reg & 15) {
        case 4: return ta.counter & 0xFF;
        case 5: return ta.counter >> 8;
        case 6: return tb.counter & 0xFF;
        case 7: return tb.counter >> 8;
        case 13: return icr | (irqOut ? 0x80 : 0);
        case 14: return ta.cr;
        case 15: return tb.cr;
        default: return 0;
    }
}

uint8_t Cia6526::read(int reg, uint8_t extA, uint8_t extB) {
    switch (reg & 15) {
        // Pins read their real level: an output driving 1 can still be pulled
        // low from outside (e.g. a joystick or the keyboard matrix).
        case 0: return (pra | ~ddra) & extA;
        case 1: return portB() & extB;
        case 2: return ddra;
        case 3: return ddrb;
        case 4: return ta.counter & 0xFF;
        case 5: return ta.counter >> 8;
        case 6: return tb.counter & 0xFF;
        case 7: return tb.counter >> 8;
        case 8: case 9: case 10: case 11: {
            int i = (reg & 15) - 8;
            if (i == 3) { for (int k = 0; k < 4; k++) latched[k] = tod[k]; todLatched = true; }
            uint8_t v = todLatched ? latched[i] : tod[i];
            if (i == 0) todLatched = false;
            return v;
        }
        case 12: return sdr;
        case 13: {
            uint8_t v = icr | (irqOut ? 0x80 : 0);
            // Reading acknowledges everything, including a condition that
            // has only just arisen and hasn't reached /IRQ yet.
            icr = 0;
            irqOut = false;
            irqDelay = 0;
            return v;
        }
        case 14: return ta.cr;
        default: return tb.cr;
    }
}

void Cia6526::write(int reg, uint8_t v) {
    switch (reg & 15) {
        case 0: pra = v; break;
        case 1: prb = v; break;
        case 2: ddra = v; break;
        case 3: ddrb = v; break;
        case 4: ta.latch = (ta.latch & 0xFF00) | v; break;
        case 5:
            ta.latch = (ta.latch & 0x00FF) | (v << 8);
            if (ta.state == STOP) ta.counter = ta.latch;   // only loads a stopped timer
            break;
        case 6: tb.latch = (tb.latch & 0xFF00) | v; break;
        case 7:
            tb.latch = (tb.latch & 0x00FF) | (v << 8);
            if (tb.state == STOP) tb.counter = tb.latch;
            break;
        case 8: case 9: case 10: case 11: {
            int i = (reg & 15) - 8;
            uint8_t* dst = (tb.cr & 0x80) ? alarm : tod;
            dst[i] = (i == 3) ? (v & 0x9F) : (i == 0 ? (v & 0x0F) : (v & 0x7F));
            if (!(tb.cr & 0x80)) { if (i == 3) todStopped = true; if (i == 0) todStopped = false; }
            break;
        }
        case 12:
            sdr = v;
            if (ta.cr & 0x40) sdrPending = true;
            break;
        case 13:
            if (v & 0x80) mask |= v & 0x1F; else mask &= ~(v & 0x1F);
            // Unmasking a pending condition raises /IRQ a cycle later than a
            // new condition would.
            if (icr & mask & 0x1F) irqDelay |= 2;
            break;
        case 14:
            if ((v & 1) && !(ta.cr & 1)) ta.pbToggle = true;   // starting sets the toggle output
            ta.newCr = v; ta.hasNewCr = true;
            // Most bits take effect at once; start, force load and clearing
            // one-shot only reach the timer a cycle later.
            ta.cr = (ta.cr & 0x09) | (v & ~0x11);
            break;
        default:
            if ((v & 1) && !(tb.cr & 1)) tb.pbToggle = true;
            tb.newCr = v; tb.hasNewCr = true;
            tb.cr = (tb.cr & 0x09) | (v & ~0x11);
            break;
    }
}

// A delayed control register write reaches the timer's state machine.
void Cia6526::applyCr(Timer& t) {
    uint8_t n = t.newCr;
    switch (t.state) {
        case STOP:
        case LOAD_THEN_STOP:
            if (n & 1) t.state = (n & 0x10) ? LOAD_THEN_WAIT_THEN_COUNT : WAIT_THEN_COUNT;
            else if (n & 0x10) t.state = LOAD_THEN_STOP;
            break;
        case COUNT:
            if (n & 1) { if (n & 0x10) { t.state = LOAD_THEN_WAIT_THEN_COUNT; t.loadWhileCounting = true; } }
            else t.state = (n & 0x10) ? LOAD_THEN_STOP : COUNT_THEN_STOP;
            break;
        case LOAD_THEN_COUNT:
        case WAIT_THEN_COUNT:
            if (n & 1) {
                if (n & 8) { n &= ~1; t.state = STOP; }
                else if (n & 0x10) t.state = LOAD_THEN_WAIT_THEN_COUNT;
            } else t.state = STOP;
            break;
        default:
            break;
    }
    t.cr = n & ~0x10;
    t.hasNewCr = false;
}

// One cycle of a timer's state machine. Counting is pipelined: `check`
// says a count pulse is at the zero-check stage this cycle, `dec` that one is
// at the decrement stage (for phi2 counting both happen every cycle).
// Returns via `under` whether the timer underflowed.
void Cia6526::runTimer(Timer& t, bool check, bool dec, bool& under) {
    under = false;
    bool doCount = false;
    switch (t.state) {
        case WAIT_THEN_COUNT:
            // The zero check is a stage ahead of the decrement: a timer
            // started at 0 underflows before it first counts.
            t.state = COUNT;
            if (check && t.counter == 0) under = true;
            break;
        case STOP: break;
        case LOAD_THEN_STOP: t.state = STOP; t.counter = t.latch; break;
        case LOAD_THEN_COUNT:
            t.state = COUNT; t.counter = t.latch;
            if (check && t.counter == 0) under = true;     // latch 0 underflows every cycle
            break;
        case LOAD_THEN_WAIT_THEN_COUNT:
            // A running timer still counts in the cycle it is force loaded, so
            // it can underflow then.
            if (check && (t.counter == 0 || (t.loadWhileCounting && dec && t.counter == 1))) under = true;
            t.loadWhileCounting = false;
            t.state = WAIT_THEN_COUNT;
            t.counter = t.latch;
            break;
        case COUNT: doCount = true; break;
        case COUNT_THEN_STOP: t.state = STOP; doCount = true; break;
    }
    if (doCount) {
        if (dec && t.counter) t.counter--;
        if (check && t.counter == 0 && t.state != STOP) under = true;
    }
    if (under) {
        t.counter = t.latch;
        if (t.cr & 8) {                    // one-shot: stop
            t.cr &= ~1; t.newCr &= ~1;
            t.state = LOAD_THEN_STOP;
        } else {
            t.state = LOAD_THEN_COUNT;
        }
    }
    if (t.hasNewCr) applyCr(t);
}

void Cia6526::tick() {
    // /IRQ follows the interrupt condition one cycle late.
    if (irqDelay & 1) irqOut = true;
    irqDelay >>= 1;
    ta.pbPulse = tb.pbPulse = false;

    bool ua, ub;
    // Timer A counts phi2 (CNT input never pulses on the C64).
    bool aPhi2 = (ta.inputDelay & 2) != 0;
    ta.inputDelay = (uint8_t)(((ta.inputDelay << 1) | ((ta.cr & 0x20) ? 0 : 1)) & 3);
    runTimer(ta, aPhi2, aPhi2, ua);
    if (ua) {
        setIcr(0x01);
        ta.pbPulse = true;
        ta.pbToggle = !ta.pbToggle;
        if (sdrBits > 0 && --sdrBits == 0) setIcr(0x08);
        if (sdrBits == 0 && sdrPending && (ta.cr & 0x40)) { sdrPending = false; sdrBits = 16; }
    }
    // Timer B: phi2, CNT (idle), TA underflows, or TA underflows while CNT
    // is high (CNT is pulled high on the C64). A TA underflow reaches B's zero
    // check a cycle later and its decrement two cycles later.
    int modeB = (tb.cr >> 5) & 3;
    bool bPhi2 = (tb.inputDelay & 2) != 0;
    tb.inputDelay = (uint8_t)(((tb.inputDelay << 1) | (modeB == 0 ? 1 : 0)) & 3);
    cascade = (uint8_t)(((cascade << 1) | ((modeB >= 2 && ua) ? 1 : 0)) & 7);
    bool check = modeB == 0 ? bPhi2 : (cascade & 2) != 0;
    bool dec = modeB == 0 ? bPhi2 : (cascade & 4) != 0;
    runTimer(tb, check, dec, ub);
    if (ub) {
        if (modeB != 0) cascade &= ~2;    // that pulse is used up by the underflow
        setIcr(0x02);
        tb.pbPulse = true;
        tb.pbToggle = !tb.pbToggle;
    }
}

static uint8_t bcdInc(uint8_t v) {
    v++;
    if ((v & 0x0F) > 9) v = (v & 0xF0) + 0x10;
    return v;
}

void Cia6526::todTick() {
    if (todStopped) return;
    tod[0]++;
    if (tod[0] > 9) {
        tod[0] = 0;
        tod[1] = bcdInc(tod[1]);
        if (tod[1] >= 0x60) {
            tod[1] = 0;
            tod[2] = bcdInc(tod[2]);
            if (tod[2] >= 0x60) {
                tod[2] = 0;
                uint8_t h = tod[3] & 0x1F, pm = tod[3] & 0x80;
                h = bcdInc(h);
                if (h == 0x12) pm ^= 0x80;
                if (h == 0x13) h = 1;
                tod[3] = h | pm;
            }
        }
    }
    if (tod[0] == alarm[0] && tod[1] == alarm[1] && tod[2] == alarm[2] && tod[3] == alarm[3]) setIcr(0x04);
}

void Cia6526::save(StateWriter& w) const {
    w.u8(pra); w.u8(prb); w.u8(ddra); w.u8(ddrb);
    for (const Timer* t : {&ta, &tb}) {
        w.u16(t->counter); w.u16(t->latch); w.u8(t->cr); w.u8(t->newCr); w.u8(t->hasNewCr);
        w.u8(t->state); w.u8(t->loadWhileCounting); w.u8(t->pbToggle); w.u8(t->pbPulse); w.u8(t->inputDelay);
    }
    w.u8(icr); w.u8(mask); w.u8(irqOut); w.u8(irqDelay);
    w.u8(cascade); w.u8(sdr); w.u8((uint8_t)sdrBits); w.u8(sdrPending);
    w.bytes(tod, 4); w.bytes(alarm, 4); w.u8(todStopped);
}

void Cia6526::load(StateReader& r) {
    pra = r.u8(); prb = r.u8(); ddra = r.u8(); ddrb = r.u8();
    for (Timer* t : {&ta, &tb}) {
        t->counter = r.u16(); t->latch = r.u16(); t->cr = r.u8(); t->newCr = r.u8(); t->hasNewCr = r.u8();
        t->state = (State)r.u8(); t->loadWhileCounting = r.u8(); t->pbToggle = r.u8(); t->pbPulse = r.u8(); t->inputDelay = r.u8();
    }
    icr = r.u8(); mask = r.u8(); irqOut = r.u8(); irqDelay = r.u8();
    cascade = r.u8(); sdr = r.u8(); sdrBits = r.u8(); sdrPending = r.u8();
    r.bytes(tod, 4); r.bytes(alarm, 4); todStopped = r.u8();
    todLatched = false;
}
