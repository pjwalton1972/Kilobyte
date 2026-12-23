// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "tube.h"
#include <algorithm>
#include <cstring>
#ifdef NS_TRACE
#include <cstdio>
#include <cstdlib>
#endif
#ifdef TUBE_TRACE
#include <cstdio>
#define TT(...) fprintf(stderr, __VA_ARGS__)
#else
#define TT(...)
#endif

// The registers as the ULA starts them. R3 to the host holds one byte from
// the start: hosts read it twice before a transfer to empty it.
void Tube::clearRegisters() {
    ph1n = 0; hp3n = 0; ph3n = 1;
    static const uint8_t H[4] = {0x40, 0x40, 0xC0, 0x40}, P[4] = {0x40, 0x40, 0x40, 0x40};
    memcpy(hstat, H, 4); memcpy(pstat, P, 4);
}

void Tube::reset() {
    romIn = true;
    map6502();
    flags = 0;
    clearRegisters();
    budget = 0;
    nmiLast = false;
    spin.forget();
    if (kind == CPU32016) {
        // Power on: Pandora answers everywhere until it has sized and cleared
        // the RAM, so fill RAM with copies of it, as the address decoding does.
        if (nsRam.size() != nsRamSize) nsRam.assign(nsRamSize, 0);
        if (hasPandora())
            for (size_t a = 0; a < nsRam.size(); a += 0x8000)
                memcpy(&nsRam[a], pandora.data(), std::min<size_t>(0x8000, nsRam.size() - a));
    }
    resetCpu();
}

void Tube::resetCpu() {
    cpu.irqLine = false;
    cpu.nmiPending = false;
    cpu.reset();
    ns.irqLine = false;
    ns.reset();
    z80.reset();
    zNmi = zInIrq = zInNmi = false;
    if (kind == CPU80186 && x86ram.empty()) x86ram.assign(0xE0000, 0);
    x86.reset();
    if (kind == CPUARM) {
        if (armRam.size() != 0x400000) armRam.assign(0x400000, 0);
        if (hasArm()) memcpy(armRam.data(), armRom.data(), 0x4000);
        arm.irqLine = arm.fiqLine = false;
        arm.reset();
    }
    dmaSa = dmaSs = dmaDa = dmaDs = dmaCtl = 0; dmaSrc = dmaDst = 0;
}

// The parasite's interrupts follow the registers and the flags.
void Tube::update() {
    bool irq = ((flags & I) && (pstat[0] & 0x80)) || ((flags & J) && (pstat[3] & 0x80));
    cpu.irqLine = irq; ns.irqLine = irq;
    // NMI: R3 holds data for the parasite (both bytes in two-byte mode), or
    // R3 to the host is empty; taken on the rising edge
    bool nmi = (flags & M) && (hp3n >= r3size() || ph3n == 0);
    arm.setIrq(irq); arm.setFiq(nmi);
    if (nmi && !nmiLast) { TT("NMI edge hp3n=%d ph3n=%d\n", hp3n, ph3n); if (kind == CPUARM) {} else if (kind == CPU32016) ns.nmi(); else if (kind == CPUZ80) zNmi = true; else cpu.nmi(); }
    nmiLast = nmi;
}

// ---------------------------------------------------------------- host side

uint8_t Tube::hostRead(int reg) {
    if (reg & 1) spin.forget();
    uint8_t v = 0;
    switch (reg & 7) {
        case 0: v = (hstat[0] & 0xC0) | (flags & 0x3F); break;
        case 1:
            v = ph1[0];
            if (ph1n) {
                memmove(ph1, ph1 + 1, size_t(ph1n - 1));
                if (!--ph1n) hstat[0] &= ~0x80;
                pstat[0] |= 0x40;
            }
            break;
        case 2: v = hstat[1]; break;
        case 3: v = ph2; if (hstat[1] & 0x80) { hstat[1] &= ~0x80; pstat[1] |= 0x40; } break;
        case 4: v = hstat[2]; break;
        case 5:
            // Block transfers read R3 at a fixed pace, trusting the second
            // processor to keep up; let the 32016 catch up if it hasn't.
            if (!ph3n && kind != CPU6502 && (flags & M)) catchUp([this] { return ph3n > 0 && !zInNmi; });
            v = ph3[0];
            if (ph3n) {
                ph3[0] = ph3[1];
                pstat[2] |= 0xC0;
                if (!--ph3n) hstat[2] &= ~0x80;
            }
            break;
        case 6: v = hstat[3]; break;
        case 7: v = ph4; if (hstat[3] & 0x80) { hstat[3] &= ~0x80; pstat[3] |= 0x40; } break;
    }
    if (reg & 1) { TT("H R%d -> %02X\n", (reg >> 1) + 1, v); update(); }      // (reading a status changes nothing)
    return v;
}

void Tube::hostWrite(int reg, uint8_t v) {
    spin.forget();
    TT("H W%d <- %02X\n", reg, v);
    switch (reg & 7) {
        case 0: {
            uint8_t bits = v & 0x3F;
            bool held = flags & P;
            if (v & 0x80) flags |= bits; else flags &= ~bits;
            if (v & T) clearRegisters();                       // T: empty every register
            if (held && !(flags & P)) resetCpu();             // P released: the parasite starts again
            if (kind == CPU32016 && (v & 0x80) && (bits & M) && !(ns.psr & 0x800)) ns.nmiHold = true;
            TT("M%d hp3n=%d ph3n=%d pstat2=%02X hstat2=%02X\n", (flags & M) ? 1 : 0, hp3n, ph3n, pstat[2], hstat[2]);
            break;
        }
        case 1: hp1 = v; pstat[0] |= 0x80; hstat[0] &= ~0x40; break;
        case 3: hp2 = v; pstat[1] |= 0x80; hstat[1] &= ~0x40; break;
        case 5:
            if (hp3n >= r3size() && kind != CPU6502) catchUp([this] { return hp3n < r3size() && !zInNmi; });
            if (flags & V) {
                if (hp3n < 2) hp3[hp3n++] = v;
                if (hp3n == 2) { pstat[2] |= 0x80; hstat[2] &= ~0x40; }
            } else {
                hp3[0] = v; hp3n = 1; pstat[2] |= 0x80; hstat[2] &= ~0x40;
            }
            break;
        case 7: hp4 = v; pstat[3] |= 0x80; hstat[3] &= ~0x40; break;
        default: break;
    }
    update();
    // A transfer's set-up through R4 is taken by the 32016 within a few
    // microseconds, before the host moves on to the data: keep that pace.
    if ((reg & 7) == 7 && (flags & J)) {
            catchUp([this] { return !(pstat[3] & 0x80); });
    }
}

// ---------------------------------------------------------------- parasite side

uint8_t Tube::parasiteRead(int reg) {
    if (reg & 1) spin.changes++; else spin.asked = true;
    uint8_t v = 0;
    switch (reg & 7) {
        case 0: v = (pstat[0] & 0xC0) | (flags & 0x3F); break;
        case 1: v = hp1; if (pstat[0] & 0x80) { pstat[0] &= ~0x80; hstat[0] |= 0x40; } break;
        case 2: v = pstat[1]; break;
        case 3: v = hp2; if (pstat[1] & 0x80) { pstat[1] &= ~0x80; hstat[1] |= 0x40; } break;
        case 4: v = pstat[2]; break;
        case 5:
            v = hp3[0];
            if (hp3n) {
                hp3[0] = hp3[1];
                if (!--hp3n) { hstat[2] |= 0x40; pstat[2] &= ~0x80; }
            }
            break;
        case 6: v = pstat[3]; break;
        case 7: v = hp4; if (pstat[3] & 0x80) { pstat[3] &= ~0x80; hstat[3] |= 0x40; } break;
    }
    if (reg & 1) { TT("P R%d -> %02X\n", (reg >> 1) + 1, v); update(); }
    return v;
}

void Tube::parasiteWrite(int reg, uint8_t v) {
    spin.changes++;
#ifdef NS_TRACE
    if (kind == CPU32016 && (reg & 7) == 1) nsRingMark(v);
#endif
    TT("P W%d <- %02X\n", (reg >> 1) + 1, v);
    switch (reg & 7) {
        case 1:
            if (ph1n < 24) { ph1[ph1n++] = v; hstat[0] |= 0x80; if (ph1n == 24) pstat[0] &= ~0x40; }
            break;
        case 3: ph2 = v; hstat[1] |= 0x80; pstat[1] &= ~0x40; break;
        case 5:
            if (flags & V) {
                if (ph3n < 2) ph3[ph3n++] = v;
                if (ph3n == 2) { hstat[2] |= 0x80; pstat[2] &= ~0x40; }
            } else {
                ph3[0] = v; ph3n = 1; hstat[2] |= 0x80; pstat[2] &= ~0xC0;
            }
            break;
        case 7: ph4 = v; hstat[3] |= 0x80; pstat[3] &= ~0x40; break;
        default: break;
    }
    update();
}

// Where the 6502 reads its memory without asking: all but the registers' page.
void Tube::map6502() {
    for (int p = 0; p < 256; p++) mem.page[p] = p == 0xFE ? nullptr : romIn && p >= 0xF8 ? (rom.size() >= 0x800 ? &rom[size_t(p - 0xF8) << 8] : nullptr) : &ram[p << 8];
    mem.due = ~uint64_t(0);
    cpu.quick = &mem;
}

uint8_t Tube::read(uint16_t a) {
    if (a >= 0xFEF8 && a < 0xFF00) { if (romIn) { romIn = false; map6502(); } return parasiteRead(a & 7); }
    if (romIn && a >= 0xF800) return rom[a - 0xF800];
    return ram[a];
}

void Tube::write(uint16_t a, uint8_t v) {
    if (a >= 0xFEF8 && a < 0xFF00) { if (romIn) { romIn = false; map6502(); } parasiteWrite(a & 7, v); return; }
    spin.changes += ram[a] != v;
    ram[a] = v;
}

// Run the 32016 ahead (up to about a millisecond) until the condition holds.
template <class F> void Tube::catchUp(F done) {
    if (!hasRom() || (flags & P)) return;
    spin.forget();
    if (kind == CPU32016) {
        ns.ram = nsRam.data(); ns.ramSize = uint32_t(nsRam.size()); ns.rom = pandora.data();
        for (int clocks = 0; clocks < 8000 && !done(); ) {
            int c = ns.step();
            if (!c) break;
            clocks += c; budget -= c;
        }
    } else if (kind == CPUARM) {
        for (int c = 0; c < 8000 && !done(); ) {
            int n = arm.step();
            c += n; budget -= n;
        }
    } else if (kind == CPU80186) {
        for (int c = 0; c < 8000 && !done(); ) {
            int n = step80186();
            c += n; budget -= n;
        }
    } else if (kind == CPUZ80) {
        for (int c = 0; c < 6000 && !done(); ) {
            int n = stepZ80();
            c += n; budget -= n;
        }
    } else {
        for (int c = 0; c < 3000 && !done(); ) {          // (3 MHz: about a millisecond)
            int n = cpu.step();
            c += n; budget -= n * 2;
        }
    }
}

// The 32016 reading R3 with nothing in it, or writing it full, waits (for a
// while: some reads and writes are only there to clear the register).
// Block transfers pace the two sides this way, where the real processors
// rely on their speeds matching.
bool Tube::r3Waits(bool full) {
    if (!full) { r3Waited = 0; return false; }
    if (r3Waited > 32) return false;                  // (about 128 microseconds: carry on)
    return true;
}

uint8_t Tube::read8(uint32_t a) {
    if (a < nsRam.size()) return nsRam[a];
    if (a == 0xFFFFFA && r3Waits(hp3n == 0)) throw Bus32016::Wait();
    if (a >= 0xFFFFF0) return (a & 1) ? 0 : parasiteRead(int(a >> 1) & 7);
    return pandora.size() >= 0x8000 ? pandora[a & 0x7FFF] : 0xFF;
}

void Tube::write8(uint32_t a, uint8_t v) {
    if (a == 0xFFFFFA && r3Waits(ph3n >= r3size())) throw Bus32016::Wait();
#ifdef NS_TRACE
    static long w0 = getenv("NSWATCH") ? strtol(getenv("NSWATCH"), nullptr, 16) : -1;
    if (w0 >= 0 && (long(a) & ~3L) == w0) fprintf(stderr, "W %06X=%02X pc %06X\n", a, v, ns.startPc);
#endif
    if (a < nsRam.size()) { spin.changes++; nsRam[a] = v; return; }
    if (a >= 0xFFFFF0 && !(a & 1)) parasiteWrite(int(a >> 1) & 7, v);
}

int Tube::registers(uint8_t* p) const {
    uint8_t* q = p;
    auto put = [&](const auto& v) { memcpy(q, &v, sizeof v); q += sizeof v; };
    uint32_t pc = pcForTest();
    put(pc);
    if (kind == CPU32016) return ns.allRegisters(p);
    if (kind == CPUZ80) {                               // (but for R, which counts instructions)
        const Z80& z = z80;
        put(z.A); put(z.F); put(z.BC); put(z.DE); put(z.HL); put(z.A_); put(z.F_); put(z.BC_); put(z.DE_); put(z.HL_);
        put(z.IX); put(z.IY); put(z.SP); put(z.WZ); put(z.I); put(z.iff1); put(z.iff2); put(z.halted); put(z.im); put(z.eiDelay);
        put(zNmi); put(zInIrq); put(zInNmi); put(zIrqSp); put(zNmiSp);
    } else if (kind == CPUARM) { for (uint32_t v : arm.r) put(v); put(arm.psr); }
    else { put(cpu.A); put(cpu.X); put(cpu.Y); put(cpu.S); put(cpu.P); put(cpu.nmiPending); put(cpu.takeIrq); put(cpu.takeNmi); }
    return int(q - p);
}

// As many whole times round its waiting loop as there's time for.
void Tube::passTime() {
    int n = spin.rounds(budget);
    budget -= n * spin.period;
    if (kind == CPUZ80) z80.R = uint8_t((z80.R & 0x80) | ((z80.R + n * spin.counted) & 0x7F));
}

template <class F> void Tube::go(F step) {
    if (spin.on) { if (spinning()) passTime(); else spin.forget(); }
    while (budget > 0) {
        int c = step();
        budget -= c;
        if (spin.after(c, spin.changes + ns.ramChanges, z80.R, [this](uint8_t* p) { return registers(p); })) passTime();
    }
}

void Tube::run(int hostCycles) {
    if (!hasRom()) return;
    if (flags & P) { budget = 0; return; }       // held in reset
    if (kind == CPU32016) {
        budget += hostCycles * nsMhz / 2;        // in the 32016's own clocks
        ns.ram = nsRam.data(); ns.ramSize = uint32_t(nsRam.size()); ns.rom = pandora.data();
        go([this] {
            int c = ns.step();
            if (!c) { budget = 0; r3Waited++; spin.forget(); }    // waiting on R3: the host's turn
            return c;
        });
        return;
    }
    if (kind == CPUZ80) {
        budget += hostCycles * 3;               // in Z80 cycles: 6 MHz against 2 MHz
        go([this] { return stepZ80(); });
        return;
    }
    if (kind == CPUARM) {
        budget += hostCycles * 4;               // 8 MHz against 2 MHz
        go([this] { return arm.step(); });
        return;
    }
    if (kind == CPU80186) {
        budget += hostCycles * 4;               // 8 MHz against 2 MHz
        while (budget > 0) budget -= step80186();
        return;
    }
    budget += hostCycles * mhz6502;             // in half host cycles: 3 (or 4) MHz against 2 MHz
    go([this] { return cpu.step() * 2; });
}

// The 80186's peripheral control block: only DMA channel 0 matters here.
void Tube::XBus::out(uint16_t port, uint8_t v) {
    Tube& u = *t;
    auto lo = [&](uint16_t& r) { r = uint16_t((r & 0xFF00) | v); };
    auto hi = [&](uint16_t& r) { r = uint16_t((r & 0x00FF) | (v << 8)); };
    switch (port) {
        case 0xFFC0: lo(u.dmaSa); break;
        case 0xFFC1: hi(u.dmaSa); break;
        case 0xFFC2: lo(u.dmaSs); break;
        case 0xFFC3: hi(u.dmaSs); break;
        case 0xFFC4: lo(u.dmaDa); break;
        case 0xFFC5: hi(u.dmaDa); break;
        case 0xFFC6: lo(u.dmaDs); break;
        case 0xFFC7: hi(u.dmaDs); break;
        case 0xFFCA: lo(u.dmaCtl); return;
        case 0xFFCB: hi(u.dmaCtl); return;
        default:
            if ((port & 0xFFF0) == 0x80) u.parasiteWrite((port >> 1) & 7, v);
            return;
    }
    u.dmaSrc = u.dmaSa + (uint32_t(u.dmaSs & 15) << 16);
    u.dmaDst = u.dmaDa + (uint32_t(u.dmaDs & 15) << 16);
}

// One 80186 instruction; then, while the Tube asks (R3 wanting service in a
// transfer) and channel 0 is armed, one byte by DMA.
int Tube::step80186() {
    int c = x86.step();
    if ((dmaCtl & 2) && (flags & M) && (pstat[2] & 0x80)) {
        if (dmaSrc < 0x100) { xbus.write(dmaDst & 0xFFFFF, xbus.in(uint16_t(dmaSrc))); dmaDst++; }
        else { xbus.out(uint16_t(dmaDst), xbus.read(dmaSrc & 0xFFFFF)); dmaSrc++; }
        c += 4;
    }
    return c;
}

// One Z80 instruction, or an interrupt: the NMI brings the ROM back in (its
// handler is at &0066), and IRQs come in mode 2 with &FE on the bus.
int Tube::stepZ80() {
    // An NMI waits while the Z80 is still in the interrupt routine that takes
    // a transfer's set-up from R4 (it installs the transfer's NMI routine
    // there): the real one has long finished before the host sends data.
    if (zInIrq && (z80.iff1 || z80.SP > zIrqSp)) zInIrq = false;     // (enabled again, or returned)
    if (zInNmi && z80.SP > zNmiSp) zInNmi = false;                    // (its NMI routine returned)
    if (zNmi && !zInIrq && !zInNmi) {
        TT("ZNMI pc=%04X\n", z80.PC);
        zNmi = false; romIn = true;
        int c = z80.nmi();
        zInNmi = true; zNmiSp = z80.SP;
        return c;
    }
    bool irq = ((flags & I) && (pstat[0] & 0x80)) || ((flags & J) && (pstat[3] & 0x80));
    if (irq) { int c = z80.interrupt(0xFE); if (c) { TT("ZIRQ pc=%04X\n", z80.PC); zInIrq = true; zIrqSp = z80.SP; return c; } }
    return z80.step();
}

// ---------------------------------------------------------------- state

void Tube::save(StateWriter& w) const {
    if (kind == CPUARM) {
        for (uint32_t v : arm.r) w.u32(v);
        w.u32(arm.pc); w.u32(arm.psr);
        for (uint32_t v : arm.usrBank) w.u32(v);
        for (uint32_t v : arm.fiqBank) w.u32(v);
        for (uint32_t v : arm.irqBank) w.u32(v);
        for (uint32_t v : arm.svcBank) w.u32(v);
        w.bytes(armRam.data(), armRam.size());
    } else if (kind == CPU32016) {
        ns.save(w);
        w.u32(uint32_t(nsRam.size()));
        w.bytes(nsRam.data(), nsRam.size());
    } else if (kind == CPU80186) {
        for (uint16_t v : x86.r) w.u16(v);
        for (uint16_t v : x86.sr) w.u16(v);
        w.u16(x86.ip); w.u16(x86.flags); w.u8(x86.halted);
        w.u16(dmaSa); w.u16(dmaSs); w.u16(dmaDa); w.u16(dmaDs); w.u16(dmaCtl); w.u32(dmaSrc); w.u32(dmaDst);
        w.bytes(x86ram.data(), x86ram.size());
    } else if (kind == CPUZ80) {
        const Z80& z = z80;
        w.u8(z.A); w.u8(z.F); w.u16(z.BC); w.u16(z.DE); w.u16(z.HL);
        w.u8(z.A_); w.u8(z.F_); w.u16(z.BC_); w.u16(z.DE_); w.u16(z.HL_);
        w.u16(z.IX); w.u16(z.IY); w.u16(z.SP); w.u16(z.PC); w.u16(z.WZ);
        w.u8(z.I); w.u8(z.R); w.u8(z.iff1); w.u8(z.iff2); w.u8(z.halted); w.u8(z.im); w.u8(z.eiDelay); w.u8(zNmi);
        w.bytes(ram, sizeof ram);
    } else {
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending); w.u8(cpu.jammed);
    w.bytes(ram, sizeof ram);
    }
    w.u8(romIn); w.u8(flags); w.u32(uint32_t(budget)); w.u8(nmiLast);
    w.bytes(ph1, sizeof ph1); w.u8(uint8_t(ph1n));
    w.u8(hp1); w.u8(ph2); w.u8(hp2); w.u8(ph4); w.u8(hp4);
    w.bytes(ph3, 2); w.bytes(hp3, 2); w.u8(uint8_t(ph3n)); w.u8(uint8_t(hp3n));
    w.bytes(hstat, 4); w.bytes(pstat, 4);
}

void Tube::load(StateReader& r) {
    if (kind == CPUARM) {
        for (uint32_t& v : arm.r) v = r.u32();
        arm.pc = r.u32(); arm.psr = r.u32();
        for (uint32_t& v : arm.usrBank) v = r.u32();
        for (uint32_t& v : arm.fiqBank) v = r.u32();
        for (uint32_t& v : arm.irqBank) v = r.u32();
        for (uint32_t& v : arm.svcBank) v = r.u32();
        armRam.assign(0x400000, 0);
        r.bytes(armRam.data(), armRam.size());
    } else if (kind == CPU32016) {
        ns.load(r);
        nsRam.assign(r.u32(), 0);
        r.bytes(nsRam.data(), nsRam.size());
    } else if (kind == CPU80186) {
        for (uint16_t& v : x86.r) v = r.u16();
        for (uint16_t& v : x86.sr) v = r.u16();
        x86.ip = r.u16(); x86.flags = r.u16(); x86.halted = r.u8();
        dmaSa = r.u16(); dmaSs = r.u16(); dmaDa = r.u16(); dmaDs = r.u16(); dmaCtl = r.u16(); dmaSrc = r.u32(); dmaDst = r.u32();
        x86ram.assign(0xE0000, 0);
        r.bytes(x86ram.data(), x86ram.size());
    } else if (kind == CPUZ80) {
        Z80& z = z80;
        z.A = r.u8(); z.F = r.u8(); z.BC = r.u16(); z.DE = r.u16(); z.HL = r.u16();
        z.A_ = r.u8(); z.F_ = r.u8(); z.BC_ = r.u16(); z.DE_ = r.u16(); z.HL_ = r.u16();
        z.IX = r.u16(); z.IY = r.u16(); z.SP = r.u16(); z.PC = r.u16(); z.WZ = r.u16();
        z.I = r.u8(); z.R = r.u8(); z.iff1 = r.u8(); z.iff2 = r.u8(); z.halted = r.u8(); z.im = r.u8(); z.eiDelay = r.u8(); zNmi = r.u8();
        r.bytes(ram, sizeof ram);
    } else {
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8(); cpu.jammed = r.u8();
    r.bytes(ram, sizeof ram);
    }
    romIn = r.u8(); flags = r.u8(); budget = int32_t(r.u32()); nmiLast = r.u8();
    r.bytes(ph1, sizeof ph1); ph1n = r.u8();
    hp1 = r.u8(); ph2 = r.u8(); hp2 = r.u8(); ph4 = r.u8(); hp4 = r.u8();
    r.bytes(ph3, 2); r.bytes(hp3, 2); ph3n = r.u8(); hp3n = r.u8();
    r.bytes(hstat, 4); r.bytes(pstat, 4);
    map6502();
    update();
    spin.forget();
}
