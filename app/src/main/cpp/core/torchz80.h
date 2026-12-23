// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Torch Z80 Communicator (ZEP100): Torch's second processor for the BBC
// Micro, on the Tube connector but without Acorn's Tube ULA. A 4 MHz Z80
// with 64K of RAM and an 8K ROM (CCCP), talking to the BBC through a 6522
// on the host's side and an 8255 on its own, each port's handshake wired to
// the other:
//   8255 port A (out) -> 6522 port A (in);   6522 port B (out) -> 8255 port B (in)
//   8255 PC7 (OBF A) -> 6522 CA1;  6522 CA2 -> 8255 PC6 (ACK A)
//   8255 PC1 (IBF B) -> 6522 CB1;  6522 CB2 -> 8255 PC2 (STB B)
// The host sees the 6522 at &FEE0-&FEEF; a write to &FEF0-&FEFF resets the
// Z80. The Z80's I/O ports 0-3 reach the 8255 (and bring the ROM in), 4-7
// the 8255 too (and take the ROM out, leaving RAM everywhere).
// The BBC runs Torch's MCP ROM to drive it (CPN, Torch's CP/M).
#pragma once
#include "spin.h"
#include "state.h"
#include "via6522.h"
#include "z80.h"
#include <cstdint>
#include <vector>

// Intel 8255 PPI: modes 0 and 1 (strobed), as the Torch uses it.
class Ppi8255 {
public:
    void reset() { ctrl = 0x9B; a = b = c = 0; latchB = 0; obfA = ibfB = true; obfB = ibfA = false; inteA = inteB = intrA = intrB = false; }
    uint8_t read(int reg);
    void write(int reg, uint8_t v);
    uint8_t outA() const { return (ctrl & 0x10) ? 0xFF : a; }
    uint8_t outB() const { return (ctrl & 0x02) ? 0xFF : b; }
    uint8_t portC() const;
    void setPC2(bool level);           // STB B (mode 1 input) or ACK B (output)
    void setPC6(bool level);           // ACK A (mode 1 output) or STB A... (PC4 in input mode)
    void setPC4(bool level);
    uint8_t inA = 0xFF, inB = 0xFF, inC = 0xFF;
    void save(StateWriter& w) const;
    void load(StateReader& r);
private:
    uint8_t ctrl = 0x9B, a = 0, b = 0, c = 0, latchA = 0, latchB = 0;
    // Mode 1 handshake state (the flags read back in port C).
    bool obfA = true, ibfA = false, obfB = true, ibfB = false;   // OBF is active low: true = high (empty)
    bool inteA = false, inteB = false, intrA = false, intrB = false;
    bool pc2 = true, pc4 = true, pc6 = true;
    bool modeA1() const { return (ctrl & 0x60) == 0x20; }
    bool modeB1() const { return (ctrl & 0x04) != 0; }
};

class TorchZ80 : public Z80Bus {
public:
    TorchZ80() : z80(this) {}
    void setRom(const std::vector<uint8_t>& r) { rom = r; }
    bool hasRom() const { return rom.size() >= 0x2000 && (rom[0] || rom[1]); }
    void reset();                      // power on
    uint8_t hostRead(int offset);      // &FEE0 + offset (0-31)
    void hostWrite(int offset, uint8_t v);
    bool hostIrq() const { return via.irq(); }
    void run(int hostCycles);
    bool spinning() const { return spin.still(spin.changes); }     // only waiting for the host
    int untilTimer() const { return via.untilTimer(); }
    void save(StateWriter& w) const;
    void load(StateReader& r);

    uint8_t read(uint16_t a) override { return romOn ? rom[a & 0x1FFF] : ram[a]; }
    void write(uint16_t a, uint8_t v) override { spin.changes += ram[a] != v; ram[a] = v; }
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    uint16_t pcForTest() const { return z80.PC; }

private:
    Z80 z80;
    Via6522 via;
    Ppi8255 ppi;
    std::vector<uint8_t> rom;
    uint8_t ram[0x10000] = {};
    bool romOn = true;
    int budget = 0;
    Spin spin;
    uint32_t lines = 0;                // the lines between the two, as last carried
    int registers(uint8_t* p) const;
    void sync();                       // carry the lines between the 6522 and the 8255
};
