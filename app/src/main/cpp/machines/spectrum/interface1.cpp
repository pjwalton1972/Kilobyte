// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "interface1.h"

std::vector<uint8_t> Interface1::blank() {
    std::vector<uint8_t> v(size_t(BLANK_BLOCKS) * BLOCK, 0xFF);
    v.push_back(0);                               // not write-protected
    return v;
}

bool Interface1::insert(int drive, const uint8_t* d, size_t len, std::string& err) {
    if (drive < 0 || drive >= CARTS) return false;
    size_t spare = len % BLOCK;
    if (len < size_t(BLOCK) * 10 || spare > 1 || len > size_t(MAX_BLOCKS) * BLOCK + 1) {
        err = "Not a Spectrum Microdrive cartridge (.MDR)";
        return false;
    }
    Tape& t = tape[drive];
    t.bytes.assign(d, d + (len - spare));
    t.blocks = int(t.bytes.size() / BLOCK);
    t.writeProtect = spare == 1 && d[len - 1] != 0;
    t.inserted = true;
    t.modified = false;
    t.record = 0; t.moved = 0; t.passed = 0; t.statusReads = 0;
    // A block whose header is all FF was never formatted: nothing there to find.
    t.written.assign(size_t(t.records()), false);
    for (int b = 0; b < t.blocks; b++) {
        const uint8_t* h = &t.bytes[size_t(b) * BLOCK];
        bool used = false;
        for (int i = 0; i < HEAD; i++) used |= h[i] != 0xFF;
        t.written[size_t(b) * 2] = t.written[size_t(b) * 2 + 1] = used;
    }
    return true;
}

void Interface1::eject(int drive) {
    if (drive < 0 || drive >= CARTS) return;
    Tape& t = tape[drive];
    t.inserted = false;
    t.modified = false;
    t.bytes.clear();
    t.written.clear();
    t.blocks = 0;
}

std::vector<uint8_t> Interface1::image(int drive) const {
    if (!loaded(drive)) return {};
    std::vector<uint8_t> v = tape[drive].bytes;
    v.push_back(tape[drive].writeProtect ? 1 : 0);
    return v;
}

void Interface1::reset() {
    for (auto& t : tape) { t.spinning = false; t.record = 0; t.moved = 0; t.passed = 0; t.statusReads = 0; }
    clockLine = false;
    commsData = false;
}

bool Interface1::motorOn() const {
    for (auto& t : tape) if (t.spinning && t.inserted) return true;
    return false;
}

// A new transfer starts: a record that has been partly read or written has
// gone by, so the tape is now at the next one.
void Interface1::nextTransfer() {
    for (auto& t : tape) {
        if (!t.inserted || t.blocks == 0) continue;
        if (t.passed > 0) t.record = (t.record + 1) % t.records();
        t.moved = 0;
        t.passed = 0;
        t.preambleGood = true;
    }
}

uint8_t Interface1::readByte(Tape& t) {
    int len = t.recordLength(t.record);
    if (t.moved < len) { t.lastByte = t.bytes[t.recordStart(t.record) + size_t(t.moved)]; t.passed++; }
    t.moved++;
    return t.lastByte;
}

// Writing: the preamble first (so the record can be found again), then the
// record's bytes; only those take the tape past the record.
void Interface1::writeByte(Tape& t, uint8_t v) {
    int n = t.moved++;
    if (n < PREAMBLE) {
        bool expected = (n < PREAMBLE - 2) ? v == 0x00 : v == 0xFF;
        if (n == 0) t.preambleGood = expected; else t.preambleGood = t.preambleGood && expected;
        if (n == PREAMBLE - 1) t.written[size_t(t.record)] = t.preambleGood;
        return;
    }
    int at = n - PREAMBLE;
    if (at >= t.recordLength(t.record)) return;
    t.bytes[t.recordStart(t.record) + size_t(at)] = v;
    t.passed++;
    t.modified = true;
}

// GAP (bit 2) and SYNC (bit 1) for the record coming up: the gap for half
// the pattern, then both low; an unformatted record never shows them.
uint8_t Interface1::statusLines(Tape& t) {
    uint8_t lines = 0xFF;
    if (t.written[size_t(t.record)]) {
        if (t.statusReads >= STATUS_CYCLE / 2) lines &= ~0x06;
        t.statusReads = (t.statusReads + 1) % STATUS_CYCLE;
    }
    if (t.writeProtect) lines &= ~0x01;
    return lines;
}

uint8_t Interface1::in(int which) {
    uint8_t r = 0xFF;
    if (which == 0) {                                     // data: the spinning drives' bytes, wired together
        for (auto& t : tape) if (t.spinning && t.inserted && t.blocks) r &= readByte(t);
    } else if (which == 1) {                              // status (active low): WRPROT, SYNC, GAP, ...
        for (auto& t : tape) if (t.spinning && t.inserted && t.blocks) r &= statusLines(t);
        nextTransfer();
    }
    return r;
}

void Interface1::out(int which, uint8_t v) {
    if (which == 0) {                                     // data (writing)
        for (auto& t : tape) if (t.spinning && t.inserted && t.blocks && !t.writeProtect) writeByte(t, v);
    } else if (which == 1) {                              // control: bit 0 COMMS DATA, 1 CLK, 4 CTS, 5 WAIT
        bool clock = v & 0x02;
        if (clockLine && !clock) {
            // The select chain is a shift register clocked on the falling
            // edge: each drive takes the previous one's state, drive 1 takes
            // COMMS DATA (low = run).
            for (int m = DRIVES - 1; m > 0; m--) tape[m].spinning = tape[m - 1].spinning;
            tape[0].spinning = !(v & 0x01);
        }
        clockLine = clock;
        commsData = v & 0x01;
        cts = v & 0x10;
        nextTransfer();
    }
}

// 2 + 12 per drive (the size save states have always kept for it).
void Interface1::save(std::vector<uint8_t>& o) const {
    o.push_back(clockLine); o.push_back(commsData);
    for (auto& t : tape) {
        uint8_t s[12] = {
            uint8_t(t.spinning),
            uint8_t(t.record), uint8_t(t.record >> 8),
            uint8_t(t.moved), uint8_t(t.moved >> 8),
            uint8_t(t.statusReads), t.lastByte, uint8_t(t.preambleGood),
            uint8_t(t.passed), uint8_t(t.passed >> 8), 0, 0x4D,
        };
        o.insert(o.end(), s, s + 12);
    }
}

bool Interface1::load(const uint8_t*& p, const uint8_t* end) {
    if (end - p < 2 + DRIVES * 12) return false;
    clockLine = *p++; commsData = *p++;
    for (auto& t : tape) {
        const uint8_t* s = p;
        p += 12;
        t.spinning = s[0];
        if (s[11] != 0x4D) { t.record = 0; t.moved = 0; t.passed = 0; t.statusReads = 0; t.lastByte = 0xFF; continue; }   // an older state
        int r = s[1] | (s[2] << 8);
        t.record = (r >= 0 && r < t.records()) ? r : 0;
        t.moved = s[3] | (s[4] << 8);
        t.statusReads = s[5] % STATUS_CYCLE;
        t.lastByte = s[6];
        t.preambleGood = s[7];
        t.passed = s[8] | (s[9] << 8);
    }
    return true;
}
