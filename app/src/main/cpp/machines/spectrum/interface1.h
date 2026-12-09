// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// ZX Interface 1 with its Microdrives: the 8K shadow ROM (paged in at $0008
// and $1708, out at $0700, by the Spectrum), the control/status port ($EF),
// the data port ($E7), and up to eight drives on the select chain (two take
// cartridges here). Cartridges are .MDR files: blocks of 543 bytes (15-byte
// header, then a 528-byte record: 15-byte record header, 512 data bytes and
// a checksum) and a write-protect byte at the end.
//
// The tape is modelled as the loop of records it carries: each block is a
// header record followed by a data record, each preceded on the tape by a
// gap and a preamble (ten 0s and two FFs, written by the ROM when it
// formats or saves). The drive moves on as the Spectrum reads or writes;
// starting a new transfer (any write to the control port, or reading the
// status port) carries the tape on past a record that has been partly
// moved. While a formatted record is coming up the status port shows the
// gap, then GAP and SYNC low, over and over.
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

class Interface1 {
public:
    static constexpr int BLOCK = 543, HEAD = 15, DATA = 512;
    static constexpr int MAX_BLOCKS = 254, DRIVES = 8, CARTS = 2;
    static constexpr int BLANK_BLOCKS = 180;      // a typical cartridge

    bool insert(int drive, const uint8_t* d, size_t len, std::string& err);
    void eject(int drive);
    bool loaded(int drive) const { return drive >= 0 && drive < CARTS && tape[drive].inserted; }
    bool modified(int drive) const { return loaded(drive) && tape[drive].modified; }
    std::vector<uint8_t> image(int drive) const;
    static std::vector<uint8_t> blank();          // unformatted, ready for FORMAT "m";1;"name"

    void reset();
    bool motorOn() const;
    // Ports (A3/A4 decoded): 0 = $E7 data, 1 = $EF control/status, 2 = $F7 network/RS232.
    uint8_t in(int which);
    void out(int which, uint8_t v);

    // Save states.
    void save(std::vector<uint8_t>& o) const;
    bool load(const uint8_t*& p, const uint8_t* end);

    // The control port's RS232 lines: COMMS DATA (bit 0) selects RS232 for
    // port &F7, bit 4 is CTS (the Spectrum is ready to receive).
    bool rs232Selected() const { return commsData; }
    bool cts = false;

private:
    static constexpr int REC_DATA = BLOCK - HEAD;  // 528
    static constexpr int PREAMBLE = 12;            // 10 x 00, 2 x FF
    static constexpr int STATUS_CYCLE = 32;        // status reads per pass of gap and sync

    struct Tape {
        bool inserted = false, modified = false, writeProtect = false;
        bool spinning = false;                    // this drive's motor (its place in the select chain)
        std::vector<uint8_t> bytes;               // the .MDR blocks
        int blocks = 0;
        std::vector<bool> written;                // per record: has a preamble, so it can be found
        int record = 0;                           // 0..2*blocks-1: even = header, odd = data
        int moved = 0;                            // bytes read or written in this transfer (with the preamble)
        int passed = 0;                           // of those, the record's own bytes
        int statusReads = 0;                      // where we are in the gap/sync pattern
        uint8_t lastByte = 0xFF;
        bool preambleGood = true;                 // so far, while a record is being written

        int records() const { return blocks * 2; }
        size_t recordStart(int r) const { return size_t(r / 2) * BLOCK + ((r & 1) ? HEAD : 0); }
        int recordLength(int r) const { return (r & 1) ? REC_DATA : HEAD; }
    };
    Tape tape[DRIVES];
    bool clockLine = false, commsData = false;

    void nextTransfer();
    uint8_t readByte(Tape& t);
    void writeByte(Tape& t, uint8_t v);
    uint8_t statusLines(Tape& t);
};
