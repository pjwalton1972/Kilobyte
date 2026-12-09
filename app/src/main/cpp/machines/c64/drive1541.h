// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore 1541 disk drive: its own 6502, 2K RAM, DOS ROM, two VIAs, a
// stepper-motor head reading and writing raw GCR tracks.
#pragma once
#include "../../core/m6502.h"
#include "../../core/via6522.h"
#include "../../core/gcr.h"
#include "../../core/state.h"

class Drive1541 : public Bus6502 {
public:
    explicit Drive1541(const uint8_t* rom16k);
    void reset();
    void insert(GcrTracks t) { tracks = std::move(t); tracks.resize(85); }
    void eject() { tracks.assign(85, std::vector<uint8_t>()); }
    const GcrTracks& gcrTracks() const { return tracks; }
    bool hasDisk() const;

    int step();                              // one instruction + mechanics; returns cycles

    // Serial bus. The C64 side tells the drive what it is pulling low.
    struct Bus { bool atn = false, clk = false, data = false; };
    Bus* c64 = nullptr;
    void atnChanged();                        // call when the C64 changes ATN
    bool pullsClk() const { return via1.outB() & 0x08; }
    bool pullsData() const {
        uint8_t pb = via1.outB();
        bool atna = pb & 0x10;
        // DATA OUT, or the hardware ATN acknowledge (ATN XOR ATNA).
        return (pb & 0x02) || (c64 && (c64->atn != atna));
    }

    bool motorOn() const { return motor; }
    bool ledOn() const { return led; }
    int halfTrack() const { return halftrack; }
    bool modified = false;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    void save(StateWriter& w) const;
    void load(StateReader& r);

    // test access
    uint8_t ram[0x800];
    M6502 cpu;

private:
    uint8_t rom[0x4000];
    Via6522 via1, via2;
    GcrTracks tracks;
    int halftrack = 36;                      // track 18
    int phase = 0;
    bool motor = false, led = false;
    size_t bitPos = 0;
    double bitAcc = 0;
    uint16_t readShift = 0;
    uint8_t writeShift = 0;
    int bitCounter = 0;
    bool sync = false;
    int zeroRun = 0;                          // bit cells read without a flux reversal
    uint32_t noise = 0x12345678;              // weak-bit noise generator

    void updateVia1Inputs();
    void updateVia2Inputs();
    void via2PortBWritten();
    void mechanics(int cycles);
    void nextBit();
    void byteReady();
};
