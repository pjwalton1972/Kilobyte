// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 80386/80486 CPU: the full 32-bit integer instruction set with real,
// protected and virtual-8086 modes, segmentation with limit and privilege
// checks, paging (with a small TLB), exceptions and double faults, call gates,
// hardware task switching and the I/O permission bitmap. The 486 additions
// (BSWAP, XADD, CMPXCHG, INVLPG, INVD/WBINVD, CR0.WP/AM/NE, EFLAGS.AC, CPUID)
// are switched on by the model. The x87 FPU of the 486DX lives in i387.cpp.
// Model M586 is a Pentium MMX (P55C): time-stamp counter and other MSRs,
// CMPXCHG8B, CR4 with virtual-8086 mode extensions, protected-mode virtual
// interrupts and 4 MB pages, hardware breakpoints, alignment checks and MMX
// (mmx.cpp), with its own FPU (i587.cpp).
//
// Instruction-level emulation: cycle counts approximate the 486's or the
// Pentium's, without instruction pairing.
#pragma once
#include "i587.h"
#include "stateio.h"
#include "x86jit.h"
#include <cstdint>
#include <cstring>

class BusX86 {
public:
    virtual ~BusX86() = default;
    // Physical memory that the CPU's page map does not point straight at
    // (devices, ROM writes, unmapped space).
    virtual uint8_t memRead8(uint32_t pa) = 0;
    virtual void memWrite8(uint32_t pa, uint8_t v) = 0;
    virtual uint16_t memRead16(uint32_t pa) { return uint16_t(memRead8(pa) | (memRead8(pa + 1) << 8)); }
    virtual uint32_t memRead32(uint32_t pa) { return memRead16(pa) | (uint32_t(memRead16(pa + 2)) << 16); }
    virtual void memWrite16(uint32_t pa, uint16_t v) { memWrite8(pa, uint8_t(v)); memWrite8(pa + 1, uint8_t(v >> 8)); }
    virtual void memWrite32(uint32_t pa, uint32_t v) { memWrite16(pa, uint16_t(v)); memWrite16(pa + 2, uint16_t(v >> 16)); }
    virtual uint8_t in8(uint16_t port) = 0;
    virtual uint16_t in16(uint16_t port) { return uint16_t(in8(port) | (in8(uint16_t(port + 1)) << 8)); }
    virtual uint32_t in32(uint16_t port) { return in16(port) | (uint32_t(in16(uint16_t(port + 2))) << 16); }
    virtual void out8(uint16_t port, uint8_t v) = 0;
    virtual void out16(uint16_t port, uint16_t v) { out8(port, uint8_t(v)); out8(uint16_t(port + 1), uint8_t(v >> 8)); }
    virtual void out32(uint16_t port, uint32_t v) { out16(port, uint16_t(v)); out16(uint16_t(port + 2), uint16_t(v >> 16)); }
    // Interrupt controller: is INTR asserted, and the vector on acknowledge.
    virtual bool intr() = 0;
    virtual uint8_t inta() = 0;
    // Host memory behind a physical page beyond the CPU's page map (a video
    // card's linear framebuffer, say), or null to go through memRead/memWrite.
    virtual uint8_t* hostPage(uint32_t pa, bool write) { (void)pa; (void)write; return nullptr; }
    // A triple fault: a real PC's chipset turns the shutdown cycle into a reset.
    virtual void shutdown() {}
    // The FPU reports an error with FERR# (IRQ 13 on a PC, when CR0.NE is clear).
    virtual void fpuError() {}
};

class I387;

class CpuX86 {
public:
    explicit CpuX86(BusX86* b);
    ~CpuX86();

    enum Model { M386 = 0, M486 = 1, M586 = 2 };
    void setModel(int m, bool fpu);
    int model = M486;

    // Physical memory map: one host pointer per 4K page (null = through the
    // bus). The machine owns the arrays; call flushTlb() after changing them.
    uint8_t** rdMap = nullptr;
    uint8_t** wrMap = nullptr;
    uint32_t mapPages = 0;
    uint32_t a20Mask = 0xFFFFFFFF;       // 0xFFEFFFFF with the A20 gate closed

    void reset();
    // Run until about `cycles` clocks have passed (or the CPU halts with
    // interrupts off); returns the clocks used.
    int run(int cycles);
    // Execute exactly one instruction (or take one interrupt); returns clocks.
    int step();
    void nmi() { nmiPending = true; }
    void flushTlb();
    void setA20(bool on) { uint32_t m = on ? 0xFFFFFFFFu : 0xFFEFFFFFu; if (m != a20Mask) { a20Mask = m; flushTlb(); } }

    // The translator (x86jit.h) in place of the interpreter in run(). Returns
    // whether it is in use: not every host can.
    bool useJit(bool on);
    bool jitOn() const { return jit != nullptr; }
    // The machine wrote to RAM behind the CPU's back (DMA, loading).
    void ramWritten(uint32_t pa, uint32_t len) { if (jit) X86Jit::written(jit, pa, len); }
    // Clocks used so far in the current run() of the translator (devices' clocks).
    int sliceUsed() const { return jit ? js.sliceTotal - js.cycles : 0; }
    const bool* stopFlag = nullptr;      // set by the machine to end a run() early
    void jitStats(uint64_t out[8]) { if (jit) X86Jit::stats(jit, out); }

    enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };
    enum { ES, CS, SS, DS, FS, GS };
    enum : uint32_t {
        CF = 1u << 0, PF = 1u << 2, AF = 1u << 4, ZF = 1u << 6, SF = 1u << 7, TF = 1u << 8,
        IF = 1u << 9, DF = 1u << 10, OF = 1u << 11, IOPL = 3u << 12, NT = 1u << 14,
        RF = 1u << 16, VM = 1u << 17, AC = 1u << 18, VIF = 1u << 19, VIP = 1u << 20, ID = 1u << 21
    };
    enum : uint32_t { CR0_PE = 1, CR0_MP = 2, CR0_EM = 4, CR0_TS = 8, CR0_ET = 16, CR0_NE = 32,
                      CR0_WP = 1u << 16, CR0_AM = 1u << 18, CR0_NW = 1u << 29, CR0_CD = 1u << 30, CR0_PG = 1u << 31 };
    enum : uint32_t { CR4_VME = 1, CR4_PVI = 2, CR4_TSD = 4, CR4_DE = 8, CR4_PSE = 16, CR4_MCE = 64, CR4_PCE = 256 };

    struct Seg {
        uint16_t sel = 0;
        uint32_t base = 0, limit = 0xFFFF;
        uint32_t lo = 0, hi = 0xFFFF;    // valid offsets [lo, hi]
        uint8_t acc = 0x93;              // access byte
        bool big = false;                // D/B
        bool g = false;
        bool rd = true, wr = true;       // reads / writes allowed through it
        bool valid = true;
    };
    struct Table { uint16_t sel = 0; uint32_t base = 0, limit = 0xFFFF; uint8_t acc = 0; };

    uint32_t r[8] = {};
    uint32_t eip = 0, eflags = 2;
    Seg seg[6];
    Table gdtr, idtr, ldtr, tr;
    uint32_t cr0 = 0, cr2 = 0, cr3 = 0, cr4 = 0;
    uint32_t dr[8] = {};
    int cpl = 0;
    bool halted = false;
    bool nmiPending = false;
    bool nmiBlocked = false;
    I387* fpu = nullptr;
    uint64_t totalCycles = 0;            // clocks run so far; every step() adds what it returns
    bool shutdownFlag = false;           // set by a triple fault (tests)

    // Pentium (M586): the FPU and MMX registers, laid out for translated code.
    X87State x87 = {};
    I587* fpu5 = nullptr;                // works on x87; null for the other models
    uint64_t tscBase = 0;                // TSC = tscBase + totalCycles
    uint64_t tsc() const { return tscBase + totalCycles + uint64_t(cyc); }
    // Time that passes with the CPU halted and step() not called.
    void idle(uint64_t cycles) { totalCycles += cycles; }
    // Must the next instruction go through step()? Single-stepping, a debug
    // register in use, or alignment checks: translated code must not run.
    // It can become true by a change to EFLAGS, CR0, CPL or DR7.
    bool special() const {
        return (eflags & (TF | RF)) || dbgOn || ((eflags & AC) && (cr0 & CR0_AM) && cpl == 3);
    }
    bool dbgOn = false;                  // DR7 enables a breakpoint
    void flushPage(uint32_t lin);        // INVLPG

    bool pmode() const { return (cr0 & CR0_PE) != 0; }
    bool v86() const { return (eflags & VM) != 0; }
    int iopl() const { return int((eflags >> 12) & 3); }

    void serialize(StateIO& s);
    // Real-mode style segment load (used by tests and reset).
    void setRealSeg(int s, uint16_t sel);
    // Load a segment cache directly (tests, state loading).
    void setSegCache(int s, uint16_t sel, uint32_t base, uint32_t limit, uint8_t acc, bool big, bool gran);
    void setCpl(int c) { cpl = c; updateUserTag(); }
    int lastVector = -1;                 // last interrupt/exception delivered (debugging)
    void fpuIrq() { bus->fpuError(); }

    // Memory access for helpers outside the core (FPU, debugger).
    uint8_t rd8(int s, uint32_t off);
    uint16_t rd16(int s, uint32_t off);
    uint32_t rd32(int s, uint32_t off);
    void wr8(int s, uint32_t off, uint8_t v);
    void wr16(int s, uint32_t off, uint16_t v);
    void wr32(int s, uint32_t off, uint32_t v);
    uint64_t rd64(int s, uint32_t off);
    void wr64(int s, uint32_t off, uint64_t v);
    // Read the physical memory as the CPU sees it (no side effects on the TLB).
    uint8_t physRead8(uint32_t pa);

    struct Fault { int vec; bool hasErr; uint32_t err; };
    [[noreturn]] void fault(int vec, uint32_t err = 0);
    [[noreturn]] void faultNoErr(int vec);

    // State of the instruction being decoded (public for the FPU).
    int segOv = -1;
    bool os32 = false, as32 = false;
    int mod = 0, reg = 0, rm = 0;
    int eaSeg = DS;
    uint32_t eaOff = 0;
    uint32_t startEip = 0;
    uint16_t fpuLastCs = 0; uint32_t fpuLastIp = 0; uint16_t fpuLastDs = 0; uint32_t fpuLastDp = 0; uint16_t fpuLastOp = 0;

    // Interrupt/exception entry (also used by machines that trap BIOS calls).
    void interrupt(int vec, int kind, bool hasErr, uint32_t err, uint32_t retEip);
    enum { INT_EXT = 0, INT_SOFT = 1, INT_EXC = 2, INT_ICEBP = 3 };
    // If an interrupt can be taken now, abandon this instruction (as if it
    // hadn't started) so that it is: FERR# through IRQ 13.
    void restartIfIntr();
    // Clocks of the instruction just executed on a Pentium, in place of what
    // execute() returned (cyc is adjusted for the string and slow ones).
    int p5Cycles(int c);
    uint16_t curOp = 0;                  // opcode being executed; 0x100 + the second byte after 0F

private:
    friend class JitCore;
    X86Jit* jit = nullptr;
    JitState js;
    void dropWriteEntries();             // pages got or lost translated code
    void codeWritten(uint32_t pa, uint32_t n) { if (jit) X86Jit::written(jit, pa, n); }
    BusX86* bus;
    int cyc = 0;
    int rep = 0;                         // 0, 0xF2, 0xF3
    bool lockPf = false;
    bool inhibitIrq = false;
    int excDepth = -1;                   // vector being delivered, for double faults
    uint32_t eflagsMask = 0;             // writable EFLAGS bits for this model
    uint32_t startEsp = 0;
    uint32_t startFlags = 0;

    // Pentium
    bool acOn = false;                   // check alignment in this instruction
    bool dataBp = false;                 // a data breakpoint is enabled
    bool tlb4M = false;                  // the TLB may hold parts of 4 MB pages
    bool tookInt = false;                // the instruction entered an interrupt handler
    uint32_t dbgPend = 0;                // data breakpoints met by this instruction (DR6 bits)
    uint32_t faultRf = 0;                // RF in the flags a fault pushes
    uint64_t mcAddr = 0, mcType = 0;     // machine check address and type
    uint32_t cesr = 0; uint64_t ctr[2] = {}, ctrStart[2] = {};   // event counters (clocks only)
    int execSpecial();
    void updateDebug();
    void watchIo(uint16_t port, int size);
    void watchMem(uint32_t lin, int size, bool write);
    void rdmsr();
    void wrmsr();
    uint64_t readCtr(int i) const;
    void cmpxchg8b();
    int mmxOp(uint8_t op);
    uint64_t getMMq() { return mod == 3 ? x87.man[rm] : rd64(eaSeg, eaOff); }
    void setMM(int i, uint64_t v) { x87.man[i] = v; x87.tag[i] = X87State::KIND_MMX; }
    void softIntV86(uint8_t vec);        // INT n in virtual-8086 mode
    bool vme() const { return (cr4 & CR4_VME) != 0; }
    void loadCr4(uint32_t v);
    void moveDebugReg(bool write);
    void serialize586(StateIO& s);

    // TLB: direct-mapped, separate read and write, tagged with the user bit.
    struct Tlb { uint32_t tag; uint32_t phys; uint8_t* host; };
    static constexpr int TLB_BITS = 10, TLB_SIZE = 1 << TLB_BITS;
    Tlb tlbR[TLB_SIZE], tlbW[TLB_SIZE];
    uint32_t userTag = 2;                // 2 | (CPL==3 ? 1 : 0)
    bool sysAccess = false;              // descriptor/TSS accesses are supervisor
    void updateUserTag() { userTag = 2u | ((cpl == 3 && !sysAccess) ? 1u : 0u); }

    uint32_t translate(uint32_t lin, bool write, bool user);
    Tlb* fill(uint32_t lin, bool write, int size = 0);   // size: a data access of so many bytes
    uint8_t lrd8(uint32_t lin);
    uint16_t lrd16(uint32_t lin);
    uint32_t lrd32(uint32_t lin);
    uint64_t lrd64(uint32_t lin);
    void lwr64(uint32_t lin, uint64_t v);
    void lwr8(uint32_t lin, uint8_t v);
    void lwr16(uint32_t lin, uint16_t v);
    void lwr32(uint32_t lin, uint32_t v);
    uint8_t prd8(uint32_t pa);
    void pwr8(uint32_t pa, uint8_t v);
    // Supervisor-level linear access (descriptor tables, TSS).
    uint8_t srd8(uint32_t lin) { bool s = sysAccess; sysAccess = true; updateUserTag(); uint8_t v = lrd8(lin); sysAccess = s; updateUserTag(); return v; }
    uint16_t srd16(uint32_t lin) { bool s = sysAccess; sysAccess = true; updateUserTag(); uint16_t v = lrd16(lin); sysAccess = s; updateUserTag(); return v; }
    uint32_t srd32(uint32_t lin) { bool s = sysAccess; sysAccess = true; updateUserTag(); uint32_t v = lrd32(lin); sysAccess = s; updateUserTag(); return v; }
    void swr8(uint32_t lin, uint8_t v) { bool s = sysAccess; sysAccess = true; updateUserTag(); lwr8(lin, v); sysAccess = s; updateUserTag(); }
    void swr16(uint32_t lin, uint16_t v) { bool s = sysAccess; sysAccess = true; updateUserTag(); lwr16(lin, v); sysAccess = s; updateUserTag(); }
    void swr32(uint32_t lin, uint32_t v) { bool s = sysAccess; sysAccess = true; updateUserTag(); lwr32(lin, v); sysAccess = s; updateUserTag(); }

    uint32_t chk(int s, uint32_t off, int size, bool write);

    // Instruction stream
    uint8_t fetch8();
    uint16_t fetch16();
    uint32_t fetch32();
    uint32_t fetchOp() { return os32 ? fetch32() : fetch16(); }
    uint32_t fetchSimm8() { return uint32_t(int32_t(int8_t(fetch8()))); }
    uint32_t fetchCodePageTag = 1; const uint8_t* fetchHost = nullptr;

    // Registers
    uint8_t r8(int i) const { return i < 4 ? uint8_t(r[i]) : uint8_t(r[i - 4] >> 8); }
    void setR8(int i, uint8_t v) {
        if (i < 4) r[i] = (r[i] & 0xFFFFFF00u) | v;
        else r[i - 4] = (r[i - 4] & 0xFFFF00FFu) | (uint32_t(v) << 8);
    }
    uint32_t getReg(int sz, int i) const { return sz == 1 ? r8(i) : sz == 2 ? (r[i] & 0xFFFF) : r[i]; }
    void setReg(int sz, int i, uint32_t v) {
        if (sz == 1) setR8(i, uint8_t(v));
        else if (sz == 2) r[i] = (r[i] & 0xFFFF0000u) | (v & 0xFFFF);
        else r[i] = v;
    }

    // ModR/M
    void decodeModrm();
    void modrm() { uint8_t b = fetch8(); mod = b >> 6; reg = (b >> 3) & 7; rm = b & 7; if (mod != 3) decodeModrm(); }
    int sdef(int d) const { return segOv >= 0 ? segOv : d; }
    uint32_t rdSz(int s, uint32_t off, int sz) { return sz == 1 ? rd8(s, off) : sz == 2 ? rd16(s, off) : rd32(s, off); }
    void wrSz(int s, uint32_t off, int sz, uint32_t v) { if (sz == 1) wr8(s, off, uint8_t(v)); else if (sz == 2) wr16(s, off, uint16_t(v)); else wr32(s, off, v); }
    uint32_t getRM(int sz) { return mod == 3 ? getReg(sz, rm) : rdSz(eaSeg, eaOff, sz); }
    void setRM(int sz, uint32_t v) { if (mod == 3) setReg(sz, rm, v); else wrSz(eaSeg, eaOff, sz, v); }
    int osz() const { return os32 ? 4 : 2; }

    // Stack
    uint32_t spMask() const { return seg[SS].big ? 0xFFFFFFFFu : 0xFFFFu; }
    uint32_t sp() const { return r[ESP] & spMask(); }
    void setSp(uint32_t v) { if (seg[SS].big) r[ESP] = v; else r[ESP] = (r[ESP] & 0xFFFF0000u) | (v & 0xFFFF); }
    void push(uint32_t v, int sz);
    uint32_t pop(int sz);
    uint32_t peek(int sz, uint32_t at);

    // Flags
    void setF(uint32_t f, bool on) { if (on) eflags |= f; else eflags &= ~f; }
    bool getF(uint32_t f) const { return (eflags & f) != 0; }
    void szp(uint32_t v, int sz);
    uint32_t alu(int op, uint32_t a, uint32_t b, int sz);
    uint32_t incdec(uint32_t v, bool dec, int sz);
    uint32_t shift(int op, uint32_t v, unsigned count, int sz);
    uint32_t shld(uint32_t a, uint32_t b, unsigned count, int sz, bool right);
    bool cond(int c) const;
    void setFlags(uint32_t v, uint32_t mask);
    uint32_t readFlags() const { return (eflags & 0x003F7FD5u) | 2u; }

    // Instruction groups
    int execute();
    // The end of a step: count its clocks (and leave tsc() right in between).
    int ran(int n) { totalCycles += uint64_t(n); cyc = 0; return n; }
    int execute0F();
    void group3(int sz);
    void group5();
    void stringOp(uint8_t op);
    bool stringStep(uint8_t op, int sz, uint32_t amask);
    void bcd(uint8_t op);
    void doEnter();
    void bitOp(int kind, bool immediate);

    // Segments and protected mode
    void loadSeg(int s, uint16_t sel);
    void loadSegRaw(int s, uint16_t sel, const uint8_t* d);
    void segFromDesc(Seg& sg, uint16_t sel, uint32_t lo, uint32_t hi);
    bool readDesc(uint16_t sel, uint32_t& lo, uint32_t& hi);
    uint32_t descAddr(uint16_t sel);
    void setAccessed(uint16_t sel, uint32_t hi);
    void farJump(uint16_t sel, uint32_t off, bool call, int sz);
    void farReturn(int sz, uint32_t extra);
    void iret(int sz);
    void taskSwitch(uint16_t sel, uint32_t lo, uint32_t hi, int reason, bool hasErr = false, uint32_t err = 0);
    enum { TS_JMP, TS_CALL, TS_IRET, TS_INT };
    void tssStack(int dpl, uint16_t& ss, uint32_t& esp);
    bool ioAllowed(uint16_t port, int size);
    void checkIo(uint16_t port, int size) { if (pmode() && (cpl > iopl() || v86()) && !ioAllowed(port, size)) fault(13, 0); }
    uint32_t ioIn(uint16_t port, int sz);
    void ioOut(uint16_t port, uint32_t v, int sz);
    void deliver(int vec, int kind, bool hasErr, uint32_t err, uint32_t retEip);
    void raise(const Fault& f);
    void loadCr0(uint32_t v);
    void clearDataSegsForCpl();
    void descTable(int which);           // group 7 helpers
    void group6();
    void group7();
    void larLsl(bool lsl);
    void lxs(int s);
    void fpuOp(uint8_t op);
    void cpuid();
    void checkPriv() { if (cpl != 0) fault(13, 0); }
    void needPmode() { if (!pmode() || v86()) faultNoErr(6); }
};
