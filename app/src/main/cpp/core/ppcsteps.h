// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The G3's fast engine. No machine code is made (iPhones and iPads don't allow
// it): a block of the program becomes a list of ready-compiled steps, one for
// each instruction or common pair, and each goes straight on to the next.
// Whatever has no step of its own, and every fault, is done by the interpreter
// (Ppc750::exec), which defines the behaviour.
//
// The processor's instruction cache isn't kept in step with memory by the
// hardware, so programs must say when they change code (icbi): that is what
// throws blocks away here too.
#pragma once
#include "ppc750.h"
#include <unordered_map>
#include <vector>

class PpcSteps {
public:
    typedef uint64_t W;
    explicit PpcSteps(Ppc750& cpu);
    ~PpcSteps();
    void run(const uint8_t* page, int stop);           // from cpu.pc, whose page of memory this is, until cpu.left reaches stop or something happens
    void forget(uint32_t pa, uint32_t len);
    void forgetAll();
    static int blockMax;                 // instructions in a block (tests try 1)
    uint64_t made = 0, fallbacks = 0;

    struct Block {
        uint32_t pa, pc, len;            // len in bytes
        bool fp;
        W* code;
        std::vector<W*> in;              // the links that come here
    };
    struct Jump { uint32_t pc = 1, gen = 0; const W* code = nullptr; uint32_t mode = 0; };
    static constexpr int JUMP_BITS = 12;
    Jump jump[1 << JUMP_BITS];
    W* linkFrom = nullptr;               // the link that was left by, to be joined up
private:
    struct Ops;                          // the steps
    friend struct Ops;
    Ppc750& c;
    std::vector<W> buf; size_t used = 0;
    std::unordered_map<uint64_t, Block*> blocks;       // by physical address, and the program's own
    std::unordered_map<uint32_t, std::vector<Block*>> pages;
    Block* find(uint32_t pa);
    Block* make(uint32_t pa, const uint8_t* page);
    static void unlink(W* at);
};
