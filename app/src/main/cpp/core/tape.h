// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Pulse-based cassette tape player. Understands .TAP and .TZX (also used as
// .CDT by the Amstrad CPC). Timings are in Spectrum T-states (3.5 MHz).
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

class Tape {
public:
    struct Pulse {
        uint32_t len;
        uint8_t kind;   // KIND_*
    };
    enum : uint8_t { KIND_TOGGLE = 0, KIND_LOW = 1, KIND_HIGH = 2, KIND_STOP = 3 };

    struct Block {
        size_t start = 0;       // index of first pulse
        size_t dataStart = 0;   // index of first data pulse (after pilot/sync)
        bool standard = false;  // ROM-compatible block (flag+data+checksum)
        bool silent = false;    // pause/stop block with no signal
        std::vector<uint8_t> data;
    };

    bool loadTAP(const uint8_t* d, size_t len, std::string& err);
    bool loadTZX(const uint8_t* d, size_t len, std::string& err);
    bool loadPZX(const uint8_t* d, size_t len, std::string& err);
    bool loadCSW(const uint8_t* d, size_t len, std::string& err);
    void clear();

    bool loaded() const { return !pulses.empty(); }
    bool atEnd() const { return pos >= pulses.size() && remaining <= 0; }
    bool isPlaying() const { return playing; }
    void play() { if (!atEnd()) playing = true; }
    void stop() { playing = false; }
    void rewind() { pos = 0; remaining = 0; level = false; playing = false; }

    // Advance the tape by dt T-states (no-op when stopped).
    void advance(int dt);
    bool level = false;

    // Fast-load support: returns the standard block the tape is currently at
    // (still in its pilot tone or stopped before it), or nullptr.
    const Block* currentStandardBlock() const;
    // Position the tape at the start of the block after `b`.
    void skipPast(const Block* b);

    // Make sure the tape starts with at least `ms` of silence (blank leader),
    // e.g. for machines that wait for the motor to reach speed before reading.
    void ensureLeadIn(uint32_t ms);

    size_t position() const { return pos; }
    void setPosition(size_t p) { pos = p < pulses.size() ? p : pulses.size(); remaining = 0; }

private:
    std::vector<Pulse> pulses;
    std::vector<Block> blocks;
    size_t pos = 0;
    int64_t remaining = 0;
    bool playing = false;

    bool endLevel = false;      // signal level after the last pulse
    size_t mergeFloor = 0;      // addLevel never extends a pulse before this index
    void addPulse(uint32_t len, uint8_t kind = KIND_TOGGLE) {
        if (!len && kind == KIND_TOGGLE) return;
        pulses.push_back({len, kind});
        endLevel = kind == KIND_TOGGLE ? !endLevel : kind == KIND_HIGH ? true : kind == KIND_LOW ? false : endLevel;
    }
    // A stretch of signal at a given level (joined to the previous one if it has the same level).
    void addLevel(uint64_t len, bool high);
    void beginBlock(bool silent = false) { Block b; b.start = pulses.size(); b.silent = silent; blocks.push_back(b); mergeFloor = pulses.size(); }
    // RLE-coded CSW pulses (each one flips the level); rate in samples per second.
    void addCsw(const uint8_t* d, size_t n, uint32_t rate, bool firstHigh, bool explicitFirst);
    void addGeneralized(const uint8_t* d, size_t len);
    void addPause(uint32_t ms);
    void addData(const uint8_t* d, size_t len, uint32_t zero, uint32_t one, int usedBits);
    void addStandardBlock(const uint8_t* d, size_t len, uint32_t pauseMs,
                          uint32_t pilot, uint32_t sync1, uint32_t sync2,
                          uint32_t zero, uint32_t one, uint32_t pilotCount, int usedBits, bool standard);
};
