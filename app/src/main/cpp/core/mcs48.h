// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel MCS-48 microcontroller (8048 / 8035 / 8021): the little CPUs inside
// keyboards and disk drives. The full 8048 instruction set, register banks,
// the 8-level stack, timer/counter with its interrupt, the external interrupt,
// ports BUS, P1, P2 and P4-P7, test inputs T0/T1. One machine cycle = 15
// clocks on the 8048 (30 on the 8021); step() returns machine cycles.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>
#include <cstddef>

class Mcs48 {
public:
    Mcs48(const uint8_t* rom, int romSize, int ramSize);

    std::function<uint8_t()> p1In, p2In, busIn;
    std::function<void(uint8_t)> p1Out, p2Out, busOut;
    std::function<bool()> t0In, t1In;
    std::function<void(int port, uint8_t)> expanderOut;      // MOVD/ANLD/ORLD P4-P7
    std::function<uint8_t(uint8_t addr)> movxIn;             // MOVX A,@Rr (external data memory)
    std::function<void(uint8_t addr, uint8_t)> movxOut;      // MOVX @Rr,A

    void reset();
    int step();
    void setInt(bool low) { intLine = low; }                 // true = /INT asserted

    // UPI-41 (8041/8042): the slave interface to a host computer, with its
    // data bus buffers in and out, the IBF/OBF flags and a status register.
    // Opcodes 02 22 86 90 D6 E5 F5 become OUT DBB,A / IN A,DBB / JOBF /
    // MOV STS,A / JNIBF / EN DMA / EN FLAGS, and the interrupt is IBF.
    bool upi = false;
    uint8_t hostRead(bool a0) {
        if (a0) return uint8_t((sts & 0xF0) | (f1 ? 8 : 0) | ((psw & 0x20) ? 4 : 0) | (ibf ? 2 : 0) | (obf ? 1 : 0));
        obf = false;
        return dbbOut;
    }
    void hostWrite(bool a0, uint8_t v) { dbbIn = v; ibf = true; ibfIrq = true; f1 = a0; }

    uint8_t A = 0, psw = 0x08, p1 = 0xFF, p2 = 0xFF, bus = 0xFF, timer = 0;
    uint16_t pc = 0;
    uint8_t ram[128] = {};

    // Save states: the internal registers in a fixed order.
    void save(std::vector<uint8_t>& out) const;
    bool load(const uint8_t* p, size_t n);
    static constexpr size_t STATE_SIZE = 1 + 1 + 1 + 1 + 1 + 1 + 2 + 128 + 12 + 4;

private:
    const uint8_t* rom;
    int romMask, ramMask;
    bool f1 = false, mb = false, tf = false, timerRun = false, counterRun = false;
    bool intEnable = false, tintEnable = false, inIrq = false, intLine = false, timerOvf = false;
    bool afterRetr = false;          // one instruction runs after RETR before the next interrupt
    bool lastT1 = false;
    uint8_t dbbIn = 0, dbbOut = 0, sts = 0;
    bool ibf = false, obf = false, ibfIrq = false;
    int prescale = 0;

    uint8_t fetch() { uint8_t v = rom[pc & romMask]; pc = uint16_t((pc & 0x800) | ((pc + 1) & 0x7FF)); return v; }
    uint8_t& reg(int n) { return ram[((psw & 0x10) ? 24 : 0) + n]; }
    uint8_t& ind(int n) { return ram[reg(n) & ramMask]; }
    void push();
    void pull(bool restorePsw);
    void add(uint8_t v, bool carry);
    void jumpIf(bool cond);
    void tickTimer(int cycles);
};
