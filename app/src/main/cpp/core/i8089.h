// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 8089 I/O processor, written for Kilobyte from Intel's published
// description of the chip: the register set, the instruction encodings, the
// start-up and channel control blocks, and the rules for DMA transfers and
// how they end (byte count, mask/compare, single transfer, EXT).
#pragma once
#include <cstdint>
#include <vector>

class Bus8089 {
public:
    virtual ~Bus8089() = default;
    virtual uint8_t iopRead(uint32_t addr) = 0;              // system (memory) space
    virtual void iopWrite(uint32_t addr, uint8_t v) = 0;
    virtual uint8_t iopIn(uint16_t port) = 0;                // local (I/O) space
    virtual void iopOut(uint16_t port, uint8_t v) = 0;
    virtual void iopSintr(int channel, bool level) = 0;      // SINTR1 / SINTR2
};

class I8089 {
public:
    explicit I8089(Bus8089* b) : bus(b) { reset(); }
    void reset();
    // Channel attention with SEL (0 = channel 1, 1 = channel 2).
    void ca(int sel);
    void drq(int ch, bool level) { chan[ch & 1].drq = level; }
    // EXT: a rising level ends a transfer that has external termination on.
    void ext(int ch, bool level);
    // Run for about this many clocks.
    void run(int cycles);
    // Keep running while a channel can make progress without waiting for a
    // DRQ (the 8089 holds the bus ahead of the CPU), up to this many clocks.
    void runUntilBlocked(int cap);
    bool idle() const;

    void save(std::vector<uint8_t>& v) const;
    bool load(const uint8_t*& p, const uint8_t* end);

private:
    Bus8089* bus;

    // Register numbers as the instructions encode them.
    enum { RGA, RGB, RGC, RBC, RTP, RIX, RCC, RMC };

    // A 20-bit pointer and its tag (true = local / I/O space).
    struct Ptr { uint32_t addr = 0; bool local = false; };

    struct Channel {
        Ptr ga, gb, gc, tp, pp;
        uint16_t bc = 0, ix = 0, cc = 0, mc = 0;
        uint8_t psw = 0;
        uint32_t cp = 0;                 // this channel's control block entry
        bool attention = false;          // CA seen, command not yet read
        bool program = false;            // channel program running
        bool moving = false;             // DMA transfer running
        bool xferNext = false;           // XFER: one more instruction, then move
        bool drq = false;
        bool extSeen = false;            // EXT during a transfer unit
        uint8_t buf[2] = {0, 0};
        uint8_t have = 0, sent = 0;      // bytes fetched / stored this unit
    } chan[2];

    bool started = false;                // the start-up sequence has run
    uint8_t sysbus = 0, soc = 0;
    int last = 1;                        // channel that ran last (for alternation)
    long budget = 0;

    // PSW bits
    static constexpr uint8_t PSW_D = 0x01, PSW_S = 0x02, PSW_TB = 0x04, PSW_IC = 0x08,
        PSW_IS = 0x10, PSW_B = 0x20, PSW_XF = 0x40, PSW_P = 0x80;

    uint8_t rd8(bool local, uint32_t a) { return local ? bus->iopIn(uint16_t(a)) : bus->iopRead(a & 0xFFFFF); }
    void wr8(bool local, uint32_t a, uint8_t v) { if (local) bus->iopOut(uint16_t(a), v); else bus->iopWrite(a & 0xFFFFF, v); }
    uint16_t rd16(bool local, uint32_t a) { return uint16_t(rd8(local, a) | rd8(local, a + 1) << 8); }
    void wr16(bool local, uint32_t a, uint16_t v) { wr8(local, a, uint8_t(v)); wr8(local, a + 1, uint8_t(v >> 8)); }
    uint32_t farPtr(uint32_t a) { return ((uint32_t(rd16(false, a + 2)) << 4) + rd16(false, a)) & 0xFFFFF; }

    void startUp();
    void command(Channel& k, int ch);
    void controlField(Channel& k, int ch, uint8_t ccw);
    void stop(Channel& k);
    bool canRun(const Channel& k) const;
    int rank(const Channel& k) const;
    int pick() const;
    int step(int ch);
    int instruction(Channel& k, int ch);
    int moveStep(Channel& k);
    void finishTransfer(Channel& k, int sel);

    // register access by instruction number
    uint32_t get(const Channel& k, int r) const;
    void put(Channel& k, int r, uint32_t v, bool load);
    Ptr* pointer(Channel& k, int r);
};
