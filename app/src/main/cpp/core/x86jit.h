// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Dynamic translator for CpuX86: turns blocks of guest code into host code
// (x86-64 or ARM64). Anything it doesn't translate, and every fault, goes to
// the interpreter (CpuX86::step), which defines the behaviour.
//
// - A block is straight-line code inside one physical page, keyed by physical
//   address, EIP and a mode word (code size, privilege, segment classes).
// - Guest registers live in host registers; EFLAGS are kept lazily as the last
//   result and operand (ccD, ccS) and only made when something needs them.
// - Guest memory goes through a table of pages (js.tlb) inline; misses, devices
//   and pages holding translated code take a call.
// - An instruction changes nothing until all its memory accesses have worked,
//   so a problem part way simply hands the whole instruction to the interpreter.
#pragma once
#include <cstdint>
#include <cstddef>

class CpuX86;
class X86Jit;

// The translator's part of the CPU object, addressed directly by its code.
struct JitState {
    static constexpr int TLB_BITS = 10;
    int32_t cycles = 0;                  // clocks left in this slice
    int32_t sliceTotal = 0;              // ...of this many
    uint32_t ccOp = 0, ccD = 0, ccS = 0;
    uint32_t tmp = 0, tmp2 = 0, tmpLin = 0;
    uint32_t mode = 0;                   // mode word of the running code, with the generation
    uint32_t segLim[6] = {};             // last offset an 8-byte access may start at
    void* tlbPtr = nullptr;
    struct Page { uint32_t tagR, tagW; uint64_t adj; };       // linear page (1 = none), host address - linear page
    struct Jump { uint32_t lin, eip, mode, pad; uint64_t code, pad2; };
    static constexpr int JUMP_BITS = 12;
    alignas(8) uint8_t threaded[128];    // the steps' registers
    Page tlb[2][1 << TLB_BITS];          // supervisor, user
    Jump jump[1 << JUMP_BITS];
};

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#ifndef KILOBYTE_NO_JIT
#define X86JIT_SUPPORTED 1
// Where an app can't make machine code (iPhone, iPad), or there's no back end
// for the processor, blocks become lists of ready-compiled steps instead
// (threaded_host.h): slower than machine code, much faster than interpreting.
#if defined(KILOBYTE_THREADED) || (defined(__APPLE__) && TARGET_OS_IPHONE) || !(defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__))
#define JIT_THREADED 1
#endif
#endif

class X86Jit {
public:
    // Null if this host can't run generated code (no executable memory).
    static X86Jit* create(CpuX86* cpu);
    static void destroy(X86Jit* j);
    static int run(X86Jit* j, int cycles);
    // The guest's page mappings changed (all, or one linear page).
    static void flushTlb(X86Jit* j);
    static void flushPage(X86Jit* j, uint32_t lin);
    // Memory was written by something other than generated code.
    static void written(X86Jit* j, uint32_t pa, uint32_t len);
    static bool isCode(X86Jit* j, uint32_t page);
    static void reset(X86Jit* j);        // drop every translation (state loads, map changes)
    static int blockMax;                 // instructions in a block (tests try 1)
    static int threshold;                // times code is interpreted before it is translated (tests set 0)
    static void stats(X86Jit* j, uint64_t out[8]);
};
