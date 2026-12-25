// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// PowerPC 750 (G3): the user and supervisor instruction set, the FPU, block
// address translation, segments and the hashed page table, and the exceptions
// an operating system uses. Written from Freescale's PowerPC programming
// environments and 750 user's manuals.
#pragma once
#include "stateio.h"
#include <cstdint>
#include <cstring>

class PpcSteps;

class Ppc750 {
public:
    // The board: anything that isn't RAM. Values are as the processor sees them (big-endian).
    struct Bus {
        virtual ~Bus() = default;
        virtual uint32_t busRead(uint32_t pa, int size) = 0;
        virtual void busWrite(uint32_t pa, uint32_t v, int size) = 0;
        virtual const uint8_t* romAt(uint32_t pa) { (void)pa; return nullptr; }   // the 4K page of ROM (or such memory) at pa, to run code from
        virtual uint8_t* memAt(uint32_t pa) { (void)pa; return nullptr; }          // the 4K page of plain memory outside RAM at pa (a picture's)
    };
    enum : uint32_t { MSR_POW = 0x40000, MSR_ILE = 0x10000, MSR_EE = 0x8000, MSR_PR = 0x4000, MSR_FP = 0x2000, MSR_ME = 0x1000, MSR_FE0 = 0x800, MSR_SE = 0x400, MSR_BE = 0x200, MSR_FE1 = 0x100, MSR_IP = 0x40, MSR_IR = 0x20, MSR_DR = 0x10, MSR_RI = 2 };
    enum { V_RESET = 0x100, V_MCHECK = 0x200, V_DSI = 0x300, V_ISI = 0x400, V_EXT = 0x500, V_ALIGN = 0x600, V_PROGRAM = 0x700, V_FPU = 0x800, V_DEC = 0x900, V_SC = 0xC00, V_TRACE = 0xD00 };

    uint32_t r[33] = {};                 // and a nought, for the instructions where register 0 means that
    uint64_t f[32] = {};                 // the bits of doubles
    uint32_t pc = 0, npc = 0, lr = 0, ctr = 0;
    uint8_t cr[8] = {};                  // each field's LT GT EQ SO, as 8 4 2 1
    uint32_t ca = 0;                     // XER's carry, 0 or 1
    uint32_t xer = 0;                    // the rest of XER: SO, OV and the string count
    uint32_t msr = 0, fpscr = 0;
    uint32_t srr0 = 0, srr1 = 0, dar = 0, dsisr = 0, sdr1 = 0, sprg[4] = {}, sr[16] = {};
    uint32_t ibat[8] = {}, dbat[8] = {}; // upper, lower, upper, lower...
    uint32_t hid0 = 0, hid1 = 0, l2cr = 0, pvr = 0x00080301;
    uint32_t spr[1024] = {};             // those only read back
    uint64_t cycles = 0;                 // since power-on, as of the last run()
    uint64_t nowCycles() const { return runEnd - uint64_t(int64_t(left)); }    // ...as of now
    bool irq = false;                    // the interrupt input
    bool asleep() const { return napping; }

    void init(Bus* b, uint8_t* ram, uint32_t ramSize, uint32_t cpuHz, uint32_t tbHz);
    void setClock(uint32_t cpuHz);
    void reset();
    bool quick = true;                   // run through the block engine (ppcsteps.cpp), not one instruction at a time
    ~Ppc750();
    int run(int n);                      // about n cycles; returns those done
    void setIrq(bool on) { irq = on; if (on) event = true; }
    void charge(int cyclesTaken) { left -= cyclesTaken; }   // from a bus access: how long it kept the processor waiting
    void stopSoon() { stopNow = true; event = true; }     // from a bus access: end run() after this instruction
    void ramWritten(uint32_t pa, uint32_t len) { (void)pa; (void)len; }   // by DMA
    void flushTlb();
    void serialize(StateIO& s);

    uint32_t getCr() const { uint32_t v = 0; for (int i = 0; i < 8; i++) v = v << 4 | cr[i]; return v; }
    void setCr(uint32_t v) { for (int i = 7; i >= 0; i--) { cr[i] = v & 15; v >>= 4; } }
    uint32_t getXer() const { return xer | ca << 29; }
    void setXer(uint32_t v) { ca = v >> 29 & 1; xer = v & 0xC000007F; }
    uint64_t timebase() const { return tbBase + ticks(); }
    // The physical address of an effective one, for tests and debuggers: false if it isn't mapped.
    bool probe(uint32_t ea, uint32_t& pa);
    uint32_t illegalAt = 0, illegalOp = 0;     // the last instruction that wasn't one

private:
    friend class PpcSteps;
    PpcSteps* steps = nullptr;
    uint32_t curPage = 0;                // the engine's: the page (as the program sees it) of the running block
    int stopAt = 0;                      // where the count of cycles left is to stop
    uint32_t itlbPhys(uint32_t ea) const { return it[(ea >> 12) & 255].phys | (ea & 0xFFC); }     // just after fetchPage
    uint32_t mapGen = 1;                 // changes whenever the memory map may have
    uint64_t lastFp = 0; bool lastFpSet = false;      // a result whose class hasn't been put in FPSCR yet
    void syncFp() { if (lastFpSet) { lastFpSet = false; fpscr &= ~0x60000u; fpClass(lastFp); } }
    struct Entry { uint32_t rd, wr; uintptr_t adj; };           // tags: the page + 1 when it's RAM and allowed
    static constexpr int TLB_BITS = 10;
    Entry dtlb[4][1 << TLB_BITS];
    struct IEntry { uint32_t tag; const uint8_t* host; uint32_t phys; };
    IEntry itlb[4][256];
    Entry* dt = dtlb[0];
    IEntry* it = itlb[0];
    Bus* bus = nullptr; uint8_t* ram = nullptr; uint32_t ramSize = 0;
    uint32_t cpuHz = 1, tbHz = 1;
    bool fault = false, event = false, stopNow = false, napping = false;
    bool decPending = false;
    bool resv = false; uint32_t resvAt = 0;
    void icbi(uint32_t ea);
    bool mapStale = false;               // segments have changed: flushTlb is due
    void setSr(uint32_t n, uint32_t v);
    uint64_t tbBase = 0;                 // the time base = tbBase + ticks()
    uint64_t tickBase = 0, cycleBase = 0;      // ticks counted up to the last change of clock
    uint32_t decValue = 0; uint64_t decAt = 0;  // the decrementer when it was written, and ticks() then
    uint64_t decCycle = ~0ull;           // when it next passes zero
    int left = 0; uint64_t runEnd = 0;

    uint64_t ticks() const { return tickBase + uint64_t(double(nowCycles() - cycleBase) * ratio); }
    double ratio = 0.25;
    void setDec(uint32_t v);
    void aimDec();
    void setMsr(uint32_t v);
    void raise(uint32_t vector, uint32_t bits, uint32_t at);
    void program(uint32_t bits) { raise(V_PROGRAM, bits, pc); }
    enum Kind { READ, WRITE, EXEC };
    // 0 and pa, or the DSISR/SRR1 bits of the fault. changed: may be written without marking the page.
    uint32_t translate(uint32_t ea, Kind k, uint32_t& pa, bool& canWrite, bool quiet = false);
    const uint8_t* fetchPage(uint32_t ea);
    uint32_t loadSlow(uint32_t ea, int size);
    void storeSlow(uint32_t ea, uint32_t v, int size);
    void dataFault(uint32_t ea, uint32_t bits, bool write);
    static uint32_t be32(const void* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
    template <int S> uint32_t load(uint32_t ea) {
        const Entry& e = dt[(ea >> 12) & ((1 << TLB_BITS) - 1)];
        if (((ea + (S - 1)) & ~0xFFFu) + 1 != e.rd || ((ea ^ (ea + (S - 1))) & ~0xFFFu)) return loadSlow(ea, S);
        const uint8_t* p = reinterpret_cast<const uint8_t*>(e.adj + ea);
        if (S == 1) return *p;
        if (S == 2) { uint16_t v; memcpy(&v, p, 2); return __builtin_bswap16(v); }
        return be32(p);
    }
    template <int S> void store(uint32_t ea, uint32_t v) {
        const Entry& e = dt[(ea >> 12) & ((1 << TLB_BITS) - 1)];
        if (((ea + (S - 1)) & ~0xFFFu) + 1 != e.wr || ((ea ^ (ea + (S - 1))) & ~0xFFFu)) { storeSlow(ea, v, S); return; }
        uint8_t* p = reinterpret_cast<uint8_t*>(e.adj + ea);
        if (S == 1) *p = uint8_t(v);
        else if (S == 2) { uint16_t x = __builtin_bswap16(uint16_t(v)); memcpy(p, &x, 2); }
        else { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
    }
    uint64_t load64(uint32_t ea) { uint64_t h = load<4>(ea); if (fault) return 0; return h << 32 | load<4>(ea + 4); }
    void store64(uint32_t ea, uint64_t v);

    void exec(uint32_t op);
    void exec19(uint32_t op);
    void exec31(uint32_t op);
    void exec59(uint32_t op);
    void exec63(uint32_t op);
    void strings(uint32_t op, uint32_t ea, uint32_t n, bool store);
    uint32_t readSpr(int n);
    void writeSpr(int n, uint32_t v);
    void cmpTo(int crf, bool lt, bool gt) { cr[crf] = uint8_t((lt ? 8 : gt ? 4 : 2) | xer >> 31); }
    void rc(uint32_t v) { cmpTo(0, int32_t(v) < 0, int32_t(v) > 0); }
    void setOv(bool o) { if (o) xer |= 0xC0000000u; else xer &= ~0x40000000u; }
    bool branchTaken(uint32_t bo, uint32_t bi);

    // FPU
    double fd(int i) const { double d; memcpy(&d, &f[i], 8); return d; }
    static double toD(uint64_t v) { double d; memcpy(&d, &v, 8); return d; }
    static uint64_t bits(double d) { uint64_t v; memcpy(&v, &d, 8); return v; }
    static uint64_t widen(uint32_t s);
    static uint32_t narrow(uint64_t d);
    void fpFlags(uint32_t set);          // raise exception bits in FPSCR
    void fpClass(uint64_t v);
    bool fpEnd(uint32_t op, int d, uint64_t v, uint32_t ex);       // result, status and CR1; false if an enabled exception stopped it
    void fpArith(uint32_t op, int kind, bool single);
    void fcmp(uint32_t op, bool ordered);
    void fctiw(uint32_t op, bool zero);
    void setRounding();
    void cr1() { cr[1] = uint8_t(fpscr >> 28); }
    void fpscrSummary();
    bool fpTrap();
};
