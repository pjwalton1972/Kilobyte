// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn's Tube and the 6502 Second Processor: a 3 MHz 65C02 with 64K of RAM
// of its own, joined to the BBC Micro or Master by the Tube ULA's register
// pairs. The host sees the ULA at &FEE0-&FEE7, the second processor at
// &FEF8-&FEFF.
//
// Registers, each a FIFO in either direction:
//   R1  parasite to host: 24 bytes (characters to print);  host to parasite: 1
//   R2  1 byte each way (commands and their answers)
//   R3  1 or 2 bytes each way (the V flag): block transfers, raising NMI
//   R4  1 byte each way: interrupts (errors, transfer requests)
// The host's status register 1 is also the control register: writing it sets
// (bit 7 = 1) or clears (bit 7 = 0) the flags in bits 0-6:
//   Q (0) host IRQ from R4    I (1) parasite IRQ from R1   J (2) parasite IRQ from R4
//   M (3) parasite NMI from R3   V (4) two-byte R3   P (5) parasite held in reset
//   T (6) clear all the registers
//
// The second processor's 2K ROM (Acorn's Tube OS) is at &F800-&FFFF from
// power on; it copies itself to RAM, then any access to &FEF0-&FEF7 pages
// it out for good.
//
// The same ULA carries the 32016 Second Processor (Acorn's Cambridge
// Co-Processor, and the heart of the Cambridge Workstation): an NS32016 with
// up to 4MB of RAM and its 32K Pandora ROM, which answers everywhere above
// RAM. Its registers are at &FFFFF0-&FFFFFE (even addresses).
#pragma once
#include "m6502.h"
#include "ns32016.h"
#include "z80.h"
#include "i8088.h"
#include "arm2.h"
#include "spin.h"
#include "state.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

class Tube : public Bus6502, public Bus32016 {
public:
    Tube() : cpu(this), ns(this), zbus(this), z80(&zbus), xbus(this), x86(&xbus), abus(this), arm(&abus) { cpu.cmos = true; x86.i186 = true; x86.wordPenalty = 0; }

    // The second processor fitted: the 6502 (the default) or the 32016.
    enum Kind : uint8_t { CPU6502, CPU32016, CPUZ80, CPU80186, CPUARM };
    void setKind(Kind k) { kind = k; }
    Kind getKind() const { return kind; }
    void setPandora(const std::vector<uint8_t>& r) { pandora = r; }
    bool hasPandora() const { return pandora.size() >= 0x8000 && (pandora[0] || pandora[1]); }
    void set32016(uint32_t ramBytes, int mhz) { nsRamSize = ramBytes; nsMhz = mhz; }
    void set6502Mhz(int mhz) { mhz6502 = mhz; }   // 3 for Acorn's 6502 Second Processor, 4 for the Master Turbo's 65C102
    // The Z80 Second Processor: 64K of RAM and a 4K ROM at &0000 from reset
    // until the Z80 runs code at &8000 or above (an NMI brings it back).
    void setZ80Rom(const std::vector<uint8_t>& r) { z80rom = r; }
    bool hasZ80() const { return z80rom.size() >= 0x1000 && (z80rom[0] || z80rom[1] || z80rom[2]); }
    // The 80186 Second Processor (the Master 512): 896K of RAM, its 16K BIOS
    // ROM at the top of memory, the Tube's registers on I/O ports &80-&8E,
    // and the 80186's own DMA channel 0 moving block transfers' bytes when
    // the Tube asks (its NMI line), with Tube interrupts on INT0 (type 12).
    void set80186Rom(const std::vector<uint8_t>& r) { x86rom = r; }
    bool has80186() const { return x86rom.size() >= 0x4000 && (x86rom[0x3FF0] || x86rom[0x3FF1]); }

    void setRom(const std::vector<uint8_t>& r) { romStd = r; fixRom(romStd); rom = romStd; }
    // The Master Turbo's 65C102 Tube OS (2K, the top half of its 4K chip): used for it when here.
    void setTurboRom(const std::vector<uint8_t>& r) {
        auto blank = [](const uint8_t* p) { for (int i = 0; i < 0x800; i++) if (p[i] != 0xFF && p[i]) return false; return true; };
        romTurbo.clear();
        if (r.size() >= 0x1000) romTurbo.assign(r.begin() + (blank(&r[0x800]) ? 0 : 0x800), r.begin() + (blank(&r[0x800]) ? 0x800 : 0x1000));
        else if (r.size() >= 0x800) romTurbo.assign(r.begin(), r.begin() + 0x800);
        fixRom(romTurbo);
    }
    void useTurboRom(bool on) { rom = on && has65C102() ? romTurbo : romStd; }
    bool has65C102() const { return romTurbo.size() >= 0x800 && (romTurbo[0x7FC] || romTurbo[0x7FD]); }
    static void fixRom(std::vector<uint8_t>& rom) {
        // Tube OS 1.10 patches its own start-up jump (in RAM) so that only the
        // first start prints the banner and waits for the host. Images saved
        // from a running machine carry the patched jump: put the original back.
        static const uint8_t PATCHED[] = {0x4C, 0x8D, 0xF8}, PATCHER[] = {0xA9, 0x8D, 0x8D, 0x5E, 0xF8};
        if (rom.size() >= 0x800 && !memcmp(&rom[0x5D], PATCHED, 3) && !memcmp(&rom[0x7C], PATCHER, 5)) rom[0x5E] = 0x60;
    }
    bool has6502() const { return romStd.size() >= 0x800 && (romStd[0x7FC] || romStd[0x7FD]); }   // a reset vector: not a blank pad
    // The ARM Second Processor (Acorn's ARM Evaluation System): an ARM1 at
    // 8 MHz with 4MB of RAM, its 16K ROM at &3000000 (copied to the bottom of
    // RAM at reset, where it starts), the Tube's registers at &1000000 (a
    // word apart), Tube interrupts on IRQ and R3's transfer requests on FIQ.
    // The ARM2 core runs it: the ARM1 is the same less multiply.
    void setArmRom(const std::vector<uint8_t>& r) { armRom = r; }
    bool hasArm() const { return armRom.size() >= 0x4000 && (armRom[0] || armRom[1] || armRom[2] || armRom[3]); }
    bool hasRom() const { return kind == CPUARM ? hasArm() : kind == CPU32016 ? hasPandora() : kind == CPUZ80 ? hasZ80() : kind == CPU80186 ? has80186() : rom.size() >= 0x800 && (rom[0x7FC] || rom[0x7FD]); }
    void reset();                      // ROM in, registers clear, processor reset
    void clearRam() { nsRam.clear(); x86ram.clear(); armRam.clear(); } // power off: the 32016's RAM starts again from the next reset

    // The host's side: reg = address & 7.
    uint8_t hostRead(int reg);
    void hostWrite(int reg, uint8_t v);
    bool hostIrq() const { return (flags & Q) && (hstat[3] & 0x80); }

    // Run the second processor for this many host (2 MHz) cycles.
    void run(int hostCycles);
    // It's only going round asking for something to do: it can be left until the host touches the registers.
    bool spinning() const { return spin.still(spin.changes + ns.ramChanges); }

    void save(StateWriter& w) const;
    void load(StateReader& r);

    // The second processor's bus.
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t read8(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;

    // test access
    uint8_t peek(uint32_t a) const { return kind == CPUARM ? (a < armRam.size() ? armRam[a] : 0) : kind == CPU32016 ? (a < nsRam.size() ? nsRam[a] : 0) : ram[a & 0xFFFF]; }
    const Z80& z80ForTest() const { return z80; }
    bool romInForTest() const { return romIn; }
    uint32_t pcForTest() const { return kind == CPUARM ? arm.pc : kind == CPU32016 ? ns.pc : kind == CPUZ80 ? z80.PC : kind == CPU80186 ? x86.linear(I8088::CS, x86.ip) : cpu.PC; }
    const I8088& x86ForTest() const { return x86; }
    const ARM2& armForTest() const { return arm; }
    const Ns32016& nsForTest() const { return ns; }

private:
    enum : uint8_t { Q = 1, I = 2, J = 4, M = 8, V = 16, P = 32, T = 64 };
    M6502 cpu;
    Ns32016 ns;
    struct ZBus : Z80Bus {
        Tube* t;
        explicit ZBus(Tube* tube) : t(tube) {}
        uint8_t read(uint16_t a) override { return t->romIn && a < 0x1000 ? t->z80rom[a] : t->ram[a]; }
        void write(uint16_t a, uint8_t v) override {
            t->spin.changes += t->ram[a] != v;
            t->ram[a] = v;
#ifdef TUBE_TRACE
            if (a >= 10 && v == 'M' && !memcmp(&t->ram[a - 10], "STAT    COM", 10)) fprintf(stderr, "Z80 STAT entry at %04X pc %04X\n", a - 10, t->z80.PC);
#endif
        }
        uint8_t fetchOpcode(uint16_t a) override { if (a >= 0x8000 && t->romIn) { t->romIn = false; t->spin.changes++; } return read(a); }
        uint8_t in(uint16_t port) override { return t->parasiteRead(port & 7); }
        void out(uint16_t port, uint8_t v) override { t->parasiteWrite(port & 7, v); }
    } zbus;
    Z80 z80;
    std::vector<uint8_t> z80rom;
    struct XBus : Bus8088 {
        Tube* t;
        explicit XBus(Tube* tube) : t(tube) {}
        uint8_t read(uint32_t a) override {
            if (a < 0xE0000) return a < t->x86ram.size() ? t->x86ram[a] : 0xFF;
            return a >= 0xF0000 ? t->x86rom[a & 0x3FFF] : 0xFF;
        }
        void write(uint32_t a, uint8_t v) override { if (a < t->x86ram.size()) t->x86ram[a] = v; }
        uint8_t in(uint16_t port) override { return (port & 0xFFF0) == 0x80 ? t->parasiteRead((port >> 1) & 7) : 0xFF; }
        void out(uint16_t port, uint8_t v) override;
        bool intr() override { return t->x86Irq(); }
        uint8_t inta() override { return 12; }               // INT0
    } xbus;
    I8088 x86;
    std::vector<uint8_t> x86rom, x86ram;
    struct ABus : BusArm {
        Tube* t;
        explicit ABus(Tube* tube) : t(tube) {}
        uint32_t read32(uint32_t a) override {
            if (a < 0x1000000) { const uint8_t* p = &t->armRam[a & 0x3FFFFC]; return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
            if ((a & ~0x1Fu) == 0x1000000) return t->parasiteRead((a >> 2) & 7);
            if (a >= 0x3000000 && a < 0x3004000) { const uint8_t* p = &t->armRom[a & 0x3FFC]; return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
            return 0xFFFFFFFF;
        }
        uint8_t read8(uint32_t a) override {
            if (a < 0x1000000) return t->armRam[a & 0x3FFFFF];
#ifdef TUBE_TRACE
            if ((a & ~0x1Fu) == 0x1000000 && ((a >> 2) & 7) == 7) fprintf(stderr, "ARM R4 read pc %06X lr %08X psr %08X\n", t->arm.pc, t->arm.r[14], t->arm.psr);
#endif
            if ((a & ~0x1Fu) == 0x1000000) return t->parasiteRead((a >> 2) & 7);
            if (a >= 0x3000000 && a < 0x3004000) return t->armRom[a & 0x3FFF];
            return 0xFF;
        }
        void write32(uint32_t a, uint32_t v) override {
            if (a < 0x1000000) { uint8_t* p = &t->armRam[a & 0x3FFFFC]; const uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; t->spin.changes += memcmp(p, b, 4) != 0; memcpy(p, b, 4); }
            else if ((a & ~0x1Fu) == 0x1000000) t->parasiteWrite((a >> 2) & 7, uint8_t(v));
        }
        void write8(uint32_t a, uint8_t v) override {
            if (a < 0x1000000) { uint8_t& o = t->armRam[a & 0x3FFFFF]; t->spin.changes += o != v; o = v; }
            else if ((a & ~0x1Fu) == 0x1000000) t->parasiteWrite((a >> 2) & 7, v);
        }
    } abus;
    ARM2 arm;
    std::vector<uint8_t> armRom, armRam;
    // DMA channel 0: source and destination (20 bits; below &100 an I/O port), and its control word.
    uint16_t dmaSa = 0, dmaSs = 0, dmaDa = 0, dmaDs = 0, dmaCtl = 0;
    uint32_t dmaSrc = 0, dmaDst = 0;
    bool x86Irq() const { return ((flags & I) && (pstat[0] & 0x80)) || ((flags & J) && (pstat[3] & 0x80)); }
    int step80186();
    bool zNmi = false, zInIrq = false;
    uint16_t zIrqSp = 0, zNmiSp = 0;
    bool zInNmi = false;
    Kind kind = CPU6502;
    std::vector<uint8_t> pandora, nsRam;
    uint32_t nsRamSize = 0x100000;
    int nsMhz = 6;
    int mhz6502 = 3;
    uint8_t ram[0x10000] = {};
    std::vector<uint8_t> rom, romStd, romTurbo;
    bool romIn = true;
    Spin spin;
    int registers(uint8_t* p) const;   // the processor's, for spin
    void passTime();
    template <class F> void go(F step);
    QuickBus mem;                      // (see map6502)
    void map6502();
    uint8_t flags = 0;
    int budget = 0;                    // in half host cycles (the parasite runs 1.5 x faster)

    // the FIFOs: ph = parasite to host, hp = host to parasite
    uint8_t ph1[24] = {}; int ph1n = 0;
    uint8_t hp1 = 0, ph2 = 0, hp2 = 0, ph4 = 0, hp4 = 0;
    uint8_t ph3[2] = {}, hp3[2] = {}; int ph3n = 0, hp3n = 0;
    // Each side's status flags for R1-R4, latched as the ULA keeps them:
    // bit 7 data available, bit 6 not full.
    uint8_t hstat[4] = {}, pstat[4] = {};
    bool nmiLast = false;

    int r3size() const { return (flags & V) ? 2 : 1; }
    void clearRegisters();
    void resetCpu();
    template <class F> void catchUp(F done);
    int stepZ80();
    int r3Waited = 0;
    bool r3Waits(bool full);
    void update();                     // the parasite's interrupt lines
    uint8_t parasiteRead(int reg);
    void parasiteWrite(int reg, uint8_t v);
};
