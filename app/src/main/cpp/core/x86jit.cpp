// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Dynamic translator for the Pentium: see x86jit.h.
#include "x86jit.h"
#include "i386.h"
#include "mmx.h"

#ifdef X86JIT_SUPPORTED
#include <algorithm>
#include <deque>
#include <functional>
#include <vector>
#if defined(JIT_THREADED)
#include "threaded_host.h"
#elif defined(__aarch64__)
#include "x86jit_a64.h"
#define JIT_A64 1
#else
#include "x86jit_x64.h"
#endif
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <pthread.h>
#endif

typedef AsmHost::Reg Reg;
typedef AsmHost::Label Label;
typedef AsmHost::Cond Cond;

namespace {
// Lazy flag states: op << 2 | log2(size).
enum { CC_FLAGS = 0, CC_ADD, CC_SUB, CC_LOGIC, CC_INC, CC_DEC, CC_CO };   // CC_CO: ccS = CF | OF<<1 | AF<<2
constexpr uint32_t F_C = 1, F_P = 4, F_A = 16, F_Z = 64, F_S = 128, F_O = 0x800, F_ALL = 0x8D5;

// Mode word
enum : uint32_t { M_CS32 = 1, M_SS32 = 2, M_USER = 4, M_CSLIM = 8, M_SEGS = 4, M_FPU = 1u << 16, M_TOP = 17, M_MMX = 1u << 20, M_FAST = 21, M_GEN = 24 };
// M_FAST: 0 the interpreter does the FPU, 1 doubles, 2 rounded to single, 3 rounding towards zero (loads, stores, FIST)
enum { SEG_GEN = 0, SEG_FLAT = 1, SEG_BAD = 2, SEG_RO = 3 };

enum Kind : uint8_t {
    K_FALL, K_ALU, K_MOV, K_TEST, K_LEA, K_MOVZX, K_MOVSX, K_XCHG, K_INC, K_DEC, K_NOT, K_NEG, K_SHIFT, K_SHXD,
    K_IMUL, K_MUL, K_DIV, K_PUSH, K_POP, K_LEAVE, K_CALL, K_JMP, K_JCC, K_RET, K_CALLI, K_JMPI, K_SETCC, K_LOOP,
    K_CWDE, K_CDQ, K_BT, K_BSWAP, K_BSF, K_BSR, K_STR, K_CF, K_DF, K_NOP, K_PUSHSEG, K_MOVSEG, K_SAHF, K_FPU, K_MMX, K_PUSHF, K_PUSHA, K_POPA, K_LOADSEG, K_POPSEG, K_LXS, K_IN, K_OUT, K_CLI, K_RDTSC, K_BTMEM, K_CMPXCHG, K_XADD, K_ENDFALL
};
enum Opnd : uint8_t { O_NONE, O_REG, O_MEM, O_IMM };

struct Insn {
    Kind kind = K_FALL;
    uint8_t sz = 4, srcSz = 4;           // operand size in bytes
    Opnd dst = O_NONE, src = O_NONE;
    uint8_t dreg = 0, sreg = 0;
    uint8_t op = 0;                      // ALU operation, condition...
    bool as16 = false, modeChange = false, rep = false;
    int8_t seg = 3, base = -1, index = -1; uint8_t scale = 0;
    uint32_t disp = 0;
    uint32_t imm = 0;
    uint32_t eip = 0, next = 0;
    uint32_t use = 0, def = 0, live = F_ALL;
    uint8_t cost = 1;
    bool ends = false;                   // last instruction of a block
    bool decoded = false;
    uint8_t dispAt = 0, immAt = 0;       // where a 32-bit displacement and immediate sit in the instruction
    const uint8_t *softDisp = nullptr, *softImm = nullptr;     // read when run: the program keeps patching them
    bool keep = false;                   // handed to the interpreter, but leaves the flags alone
    bool fp = false, fmem = false;       // FPU or MMX: ESC opcode, its fields, and what it adds to TOP
    uint8_t fop = 0, freg = 0, frm = 0; int8_t fdelta = 0;
};

struct Block;
struct Link { uint8_t* site; uint8_t* stub; Block* from; Block* to; uint32_t eip; };
struct Block {
    uint32_t phys, eip, mode;
    uint8_t* code;
    uint8_t* deadStub;                   // leaves with EIP at the block's start
    uint64_t chunks;                     // 64-byte pieces of its page it was made from
    std::vector<uint32_t> in;            // links that jump here
    bool dead = false;
    int32_t cost = 1;
    struct Range { uint16_t at, len; };
    std::vector<Range> made;             // the bytes it was made from (its own, and any looked at beyond)
    std::vector<Range> soft;             // operands among them that it reads as it runs
    bool hit(uint32_t o, uint32_t n) const {
        for (auto& s : soft) if (o >= s.at && o + n <= uint32_t(s.at + s.len)) return false;
        for (auto& m : made) if (o < uint32_t(m.at + m.len) && m.at < o + n) return true;
        return false;
    }
};
struct PageInfo {
    uint64_t chunks = 0; std::vector<Block*> blocks;
    std::vector<uint8_t> patched;        // how often each byte has been changed under translated code
    uint64_t bytes[64] = {};             // a bit for each byte that matters: in code, and not an operand read as it runs
    bool hit(uint32_t o, uint32_t n) const { for (uint32_t k = o; k < o + n; k++) if ((bytes[k >> 6] >> (k & 63)) & 1) return true; return false; }
    void add(const Block& b) {
        uint8_t mark[0x1000] = {};
        for (auto& m : b.made) for (uint32_t k = m.at; k < uint32_t(m.at + m.len) && k < 0x1000; k++) mark[k] = 1;
        for (auto& s : b.soft) for (uint32_t k = s.at; k < uint32_t(s.at + s.len) && k < 0x1000; k++) mark[k] = 0;
        for (auto& m : b.made) for (uint32_t k = m.at; k < uint32_t(m.at + m.len) && k < 0x1000; k++) if (mark[k]) bytes[k >> 6] |= 1ull << (k & 63);
    }
};
struct Hot { uint32_t phys; uint16_t n; uint16_t cool; };
}

typedef uint32_t (*EnterFn)(CpuX86*, const uint8_t*);

class JitCore {
public:
    CpuX86& c;
    JitState& js;
    AsmHost a;
    uint8_t* buf = nullptr; size_t bufSize = 0; uint8_t* low = nullptr;
    static constexpr int HASH = 1 << 16;
    std::vector<std::vector<Block*>> table;
    std::vector<PageInfo*> pages;
    std::vector<Link> links;
    std::vector<Block*> all;
    std::vector<Hot> hot;
    uint32_t gen = 1;
    Block* running = nullptr;            // the block whose code is executing (only roughly after chaining)
    uint64_t nBlocks = 0, nBytes = 0, nKills = 0, nFalls = 0, nBails = 0, nDisp = 0, nFlush = 0, nInsns = 0;
    int budget = 0;

    explicit JitCore(CpuX86& cpu) : c(cpu), js(cpu.js), table(HASH), hot(1 << 14) {}

    // ------------------------------------------------ offsets from the CPU object
    template <class T> int32_t off(const T& m) const { return int32_t(reinterpret_cast<const char*>(&m) - reinterpret_cast<const char*>(&c)); }

    // ------------------------------------------------ executable memory
    bool alloc() {
        bufSize = 32u << 20;
#ifdef JIT_THREADED
        buf = static_cast<uint8_t*>(malloc(bufSize));
        return buf != nullptr;
#else
#if defined(__APPLE__) && TARGET_OS_IPHONE
        return false;
#elif defined(_WIN32)
        buf = static_cast<uint8_t*>(VirtualAlloc(nullptr, bufSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!buf) return false;
#else
        int fl = MAP_PRIVATE | MAP_ANONYMOUS;
#if defined(__APPLE__) && defined(MAP_JIT)
        fl |= MAP_JIT;
#endif
        void* m = mmap(nullptr, bufSize, PROT_READ | PROT_WRITE | PROT_EXEC, fl, -1, 0);
        if (m == MAP_FAILED) return false;
        buf = static_cast<uint8_t*>(m);
#endif
        return true;
#endif
    }
    void release() {
        if (!buf) return;
#if defined(JIT_THREADED)
        free(buf);
#elif defined(_WIN32)
        VirtualFree(buf, 0, MEM_RELEASE);
#else
        munmap(buf, bufSize);
#endif
        buf = nullptr;
    }
    // Apple silicon: a thread may write to generated code or run it, not both.
    static void writable(bool on) {
#if defined(__APPLE__) && defined(__aarch64__) && !defined(JIT_THREADED)
        if (__builtin_available(macOS 11.0, *)) pthread_jit_write_protect_np(on ? 0 : 1);
#else
        (void)on;
#endif
    }
    ~JitCore() { clearBlocks(); for (auto* p : pages) delete p; release(); }

    // ------------------------------------------------ modes
    int segClass(int s) const {
        const CpuX86::Seg& g = c.seg[s];
        if (!g.valid || !g.rd || g.lo != 0 || g.hi < 7) return SEG_BAD;
        if (!g.wr) return SEG_RO;
        if (g.base == 0 && g.hi == 0xFFFFFFFFu) return SEG_FLAT;
        return SEG_GEN;
    }
    uint32_t calcMode() {
        uint32_t m = 0;
        const CpuX86::Seg& cs = c.seg[CpuX86::CS];
        if (cs.big) { m |= M_CS32; if (cs.hi != 0xFFFFFFFFu) m |= M_CSLIM; } else if (cs.hi < 0xFFFF) m |= M_CSLIM;
        if (c.seg[CpuX86::SS].big) m |= M_SS32;
        if (c.cpl == 3) m |= M_USER;
        for (int s = 0; s < 6; s++) { m |= uint32_t(segClass(s)) << (M_SEGS + 2 * s); js.segLim[s] = c.seg[s].hi - 7; }
        if (!(c.cr0 & (CpuX86::CR0_EM | CpuX86::CR0_TS)) && c.fpu5) {
            const X87State& x = c.x87;
            m |= M_FPU | (uint32_t(x.top & 7) << M_TOP);
            if (x.mmx) m |= M_MMX;
            else if (x.fast) m |= uint32_t(x.fast) << M_FAST;
            else if (x.masked && (x.cw & 0x0C00) == 0x0C00) m |= 3u << M_FAST;
        }
        return m | (gen << M_GEN);
    }

    // ------------------------------------------------ lazy flags
    static uint32_t ccEval(uint32_t op, uint32_t d, uint32_t s, uint32_t old) {
        static const uint32_t MASKS[3] = { 0xFF, 0xFFFF, 0xFFFFFFFFu };
        if (op == CC_FLAGS) return old;
        uint32_t m = MASKS[op & 3], sb = (m >> 1) + 1;
        d &= m;
        uint32_t f = 0;
        if (!d) f |= F_Z;
        if (d & sb) f |= F_S;
        uint32_t t = d ^ (d >> 4);
        if (!((0x6996u >> (t & 15)) & 1)) f |= F_P;
        switch (op >> 2) {
        case CC_ADD: { s &= m; uint32_t x = (d - s) & m; if (d < s) f |= F_C; if (~(x ^ s) & (x ^ d) & sb) f |= F_O; f |= (x ^ s ^ d) & F_A; break; }
        case CC_SUB: { s &= m; uint32_t x = (d + s) & m; if (x < s) f |= F_C; if ((x ^ s) & (x ^ d) & sb) f |= F_O; f |= (x ^ s ^ d) & F_A; break; }
        case CC_LOGIC: break;
        case CC_INC: if (s & 1) f |= F_C; if (d == sb) f |= F_O; if (!(d & 15)) f |= F_A; break;
        case CC_DEC: if (s & 1) f |= F_C; if (d == sb - 1) f |= F_O; if ((d & 15) == 15) f |= F_A; break;
        default: if (s & 1) f |= F_C; if (s & 2) f |= F_O; if (s & 4) f |= F_A; break;
        }
        return (old & ~F_ALL) | f;
    }
    void materialise() { if (js.ccOp != CC_FLAGS) { c.eflags = ccEval(js.ccOp, js.ccD, js.ccS, c.eflags); js.ccOp = CC_FLAGS; } }

    // ------------------------------------------------ helpers called by generated code
    static JitCore* self(CpuX86* c);

    JitState::Page& tlbEntry(uint32_t lin) { return js.tlb[(c.userTag & 1)][(lin >> 12) & ((1 << JitState::TLB_BITS) - 1)]; }
    void fillR(uint32_t lin) {           // after a successful interpreter read: copy its page entry
        const CpuX86::Tlb& t = c.tlbR[(lin >> 12) & (CpuX86::TLB_SIZE - 1)];
        if (t.tag != ((lin & 0xFFFFF000u) | c.userTag) || !t.host) return;
        JitState::Page& e = tlbEntry(lin);
        uint32_t page = lin & 0xFFFFF000u;
        if (e.tagW != page) e.tagW = 1;
        e.tagR = page;
        e.adj = uint64_t(uintptr_t(t.host)) - page;
    }
    static uint64_t slowLoad(CpuX86* cp, uint32_t lin, uint32_t sz) {
        JitCore& j = *self(cp); CpuX86& c = *cp;
        try {
            uint32_t v = sz == 1 ? c.lrd8(lin) : sz == 2 ? c.lrd16(lin) : c.lrd32(lin);
            j.fillR(lin);
            if (j.tlbEntry(lin).tagR != (lin & 0xFFFFF000u)) c.js.cycles -= 60;      // a device
            return v;
        } catch (const CpuX86::Fault&) { j.nBails++; return 1ull << 32; }
    }
    static uint64_t slowLoad8(CpuX86* cp, uint32_t lin) {      // eight bytes, into js.tmp/tmp2
        JitCore& j = *self(cp); CpuX86& c = *cp;
        try {
            c.js.tmp = c.lrd32(lin); c.js.tmp2 = c.lrd32(lin + 4);
            j.fillR(lin);
            return 0;
        } catch (const CpuX86::Fault&) { return 1ull << 32; }
    }
    // Host adjustment for a write of sz bytes at lin, or 0: let the interpreter do it.
    static uint64_t probeWrite(CpuX86* cp, uint32_t lin, uint32_t sz) {
        JitCore& j = *self(cp); CpuX86& c = *cp;
        uint32_t page = lin & 0xFFFFF000u;
        if (((lin + sz - 1) & 0xFFFFF000u) != page) return 0;
        CpuX86::Tlb* t = &c.tlbW[(lin >> 12) & (CpuX86::TLB_SIZE - 1)];
        if (t->tag != (page | c.userTag)) {
            try { t = c.fill(lin, true); } catch (const CpuX86::Fault&) { j.nBails++; return 0; }
        }
        uint8_t* h = t->host;
        if (!h) {
            uint32_t pg = t->phys >> 12;
            if (pg >= c.mapPages || !c.wrMap[pg]) return 0;                 // a device
            PageInfo* pi = pg < j.pages.size() ? j.pages[pg] : nullptr;
            uint32_t o = lin & 0xFFF;
            if (pi && (pi->chunks & ((1ull << (o >> 6)) | (1ull << ((o + sz - 1) >> 6)))) && pi->hit(o, sz)) return 0;   // into code
            return uint64_t(uintptr_t(c.wrMap[pg])) - page;
        }
        JitState::Page& e = j.tlbEntry(lin);
        if (e.tagR != page) e.tagR = 1;
        e.tagW = page;
        e.adj = uint64_t(uintptr_t(h)) - page;
        return e.adj;
    }
    static uint64_t slowStore(CpuX86* cp, uint32_t lin, uint32_t v, uint32_t sz) {
        CpuX86& c = *cp;
        {   // a device (video memory, mostly) seen before
            const CpuX86::Tlb& t = c.tlbW[(lin >> 12) & (CpuX86::TLB_SIZE - 1)];
            if (t.tag == ((lin & 0xFFFFF000u) | c.userTag) && !t.host && (lin & 0xFFF) + sz <= 0x1000) {
                const uint32_t pg = t.phys >> 12;
                if (pg >= c.mapPages || !c.wrMap[pg]) { deviceWrite(c, t.phys | (lin & 0xFFF), v, sz); return 0; }
            }
        }
        uint64_t adj = probeWrite(cp, lin, sz);
        if (adj) { memcpy(reinterpret_cast<uint8_t*>(uintptr_t(adj + lin)), &v, sz); return 0; }
        // Devices take the write here; code and faults go to the interpreter.
        const CpuX86::Tlb& t = c.tlbW[(lin >> 12) & (CpuX86::TLB_SIZE - 1)];
        if (t.tag != ((lin & 0xFFFFF000u) | c.userTag) || t.host || ((lin & 0xFFF) + sz) > 0x1000) return 1;
        uint32_t pg = t.phys >> 12;
        if (pg < c.mapPages && c.wrMap[pg]) return 1;
        uint32_t pa = t.phys | (lin & 0xFFF);
        deviceWrite(c, pa, v, sz);
        return 0;
    }
    // Over the PCI bus: 33 MHz clocks, so some 25 of the processor's for a write and 60 for a read.
    static void deviceWrite(CpuX86& c, uint32_t pa, uint32_t v, uint32_t sz) {
        c.js.cycles -= 25;
        if (sz == 1) c.bus->memWrite8(pa, uint8_t(v)); else if (sz == 2) c.bus->memWrite16(pa, uint16_t(v)); else c.bus->memWrite32(pa, v);
    }
    // Interpret one instruction in the middle of a block; 0 = carry on after it.
    static bool js_left(const CpuX86& c) { return c.js.cycles > 0; }
    // flags: 1 = the mode may have changed, 2 = the lazy flags survive (FPU and
    // MMX), 4 = REP MOVS or STOS, described in js.tmp2, and from bit 4 the FPU stack top expected afterwards.
    static uint64_t fallOne(CpuX86* cp, uint32_t next, uint32_t flags) {
        JitCore& j = *self(cp); CpuX86& c = *cp;
        j.nFalls++;
#ifdef JIT_HIST
        { uint32_t l=c.seg[1].base+c.eip; const uint8_t*h=nullptr; CpuX86::Tlb&t=c.tlbR[(l>>12)&(CpuX86::TLB_SIZE-1)]; if((t.tag&~3u)==(l&0xFFFFF000u)&&t.host)h=t.host+(l&0xFFF); if(h){int k=0;while(h[k]==0x66||h[k]==0x2E||h[k]==0x3E||h[k]==0xF0||h[k]==0xF2||h[k]==0xF3||h[k]==0x26||h[k]==0x36)k++; extern uint64_t jitHist[65536]; jitHist[h[k]==0x0F?0x100*h[k+1]+0x0F:h[k]|((h[k]>=0xD8&&h[k]<0xE0)||h[k]==0xFF?h[k+1]<<8:0)]++;} }
#endif
        if ((flags & 4) && j.fastString(next)) return c.eip == next && js_left(c) ? 0 : 1;
        const uint32_t cc = c.js.ccOp;
        j.materialise();
        uint32_t g = j.gen; uint64_t k = j.nKills;
        c.totalCycles += uint64_t(j.budget - c.js.cycles);
        c.js.cycles -= c.step();             // (step adds its own clocks to the total)
        j.budget = c.js.cycles;
        if (c.eip != next || c.halted || c.inhibitIrq || g != j.gen || k != j.nKills) return 1;
        if (((c.eflags & CpuX86::IF) && c.bus->intr()) || (c.stopFlag && *c.stopFlag)) return 1;
        if ((flags & 1) && j.calcMode() != ((c.js.mode & ~(7u << M_TOP)) | ((c.js.mode & M_FPU) ? ((flags >> 4) & 7) << M_TOP : 0))) return 1;
        if (flags & 2) c.js.ccOp = cc;
        return 0;
    }
    // REP MOVS and STOS, a page at a time. False: the interpreter must do it
    // (backwards, devices, code, faults).
    bool fastString(uint32_t next) {
        const uint32_t k = js.tmp2, op = k & 0xFF, sz = (k >> 8) & 0xFF, am = (k >> 16) & 1 ? 0xFFFFu : 0xFFFFFFFFu;
        const int ss = int(k >> 24);
        const bool movs = op < 0xA6;
        if ((c.eflags & CpuX86::DF) || c.special()) return false;
        const CpuX86::Seg& d = c.seg[CpuX86::ES]; const CpuX86::Seg& s = c.seg[ss];
        if (!d.wr || d.lo || (movs && (!s.rd || s.lo))) return false;
        bool any = false;
        js.cycles -= movs ? 13 : 9;
        for (;;) {
            const uint32_t n = c.r[CpuX86::ECX] & am;
            if (!n) { c.eip = next; return true; }
            if (any && js.cycles <= 0) return true;                       // the rest after the interrupts
            const uint32_t di = c.r[CpuX86::EDI] & am, si = c.r[CpuX86::ESI] & am, dl = d.base + di, sl = s.base + si;
            uint32_t run = std::min<uint32_t>(0x1000 - (dl & 0xFFF), movs ? 0x1000 - (sl & 0xFFF) : 0x1000) / sz;
            run = std::min(run, n);
            if (!run) return any;
            const uint32_t len = run * sz;
            if (di > d.hi || d.hi - di < len - 1 || (am == 0xFFFF && di + len > 0x10000)) return any;
            if (movs && (si > s.hi || s.hi - si < len - 1 || (am == 0xFFFF && si + len > 0x10000))) return any;
            const uint8_t* from = nullptr;
            CpuX86::Tlb* w = &c.tlbW[(dl >> 12) & (CpuX86::TLB_SIZE - 1)];
            try {
                if (movs) {
                    CpuX86::Tlb* r = &c.tlbR[(sl >> 12) & (CpuX86::TLB_SIZE - 1)];
                    if (r->tag != ((sl & 0xFFFFF000u) | c.userTag)) r = c.fill(sl, false);
                    if (!r->host) return any;
                    from = r->host + (sl & 0xFFF);
                }
                if (w->tag != ((dl & 0xFFFFF000u) | c.userTag)) w = c.fill(dl, true);
            } catch (const CpuX86::Fault&) { return any; }
            uint8_t* to = w->host;
            if (!to) {                                                    // a device, or a page with code in it
                const uint32_t pg = w->phys >> 12, o = dl & 0xFFF, a0 = o >> 6, a1 = (o + len - 1) >> 6;
                if (pg >= c.mapPages || !c.wrMap[pg] || pg >= pages.size() || !pages[pg]) return any;
                const uint64_t m = a1 - a0 == 63 ? ~0ull : ((1ull << (a1 - a0 + 1)) - 1) << a0;
                if (pages[pg]->chunks & m) return any;
                to = c.wrMap[pg];
            }
            to += dl & 0xFFF;
            if (movs) {
                if (to > from && to < from + len) for (uint32_t i = 0; i < len; i += sz) memcpy(to + i, from + i, sz);     // repeats what it has just written
                else memmove(to, from, len);
                c.r[CpuX86::ESI] = (c.r[CpuX86::ESI] & ~am) | ((si + len) & am);
            } else if (sz == 1) memset(to, int(c.r[CpuX86::EAX] & 0xFF), len);
            else for (uint32_t i = 0; i < len; i += sz) memcpy(to + i, &c.r[CpuX86::EAX], sz);
            c.r[CpuX86::EDI] = (c.r[CpuX86::EDI] & ~am) | ((di + len) & am);
            c.r[CpuX86::ECX] = (c.r[CpuX86::ECX] & ~am) | ((n - run) & am);
            js.cycles -= int(run); any = true;
        }
    }
    static uint64_t matHelper(CpuX86* cp) { self(cp)->materialise(); return 0; }
    // These answer in the high half: 1 = nothing done, let the interpreter have
    // it; 2 = done, but the block must be left (another mode, an interrupt).
    static uint64_t loadSegment(CpuX86* cp, uint32_t sel, uint32_t s) {
        JitCore& j = *self(cp); CpuX86& c = *cp;
        if (c.dbgOn) return 1ull << 32;
        const uint32_t g = j.gen; const uint64_t k = j.nKills;
        try { c.loadSeg(int(s), uint16_t(sel)); } catch (const CpuX86::Fault&) { return 1ull << 32; }
        const uint32_t keep = 7u << M_TOP;                                // (the block knows its own FPU stack top)
        return g != j.gen || k != j.nKills || ((j.calcMode() ^ c.js.mode) & ~keep) ? 2ull << 32 : 0;
    }
    uint64_t afterIo() { return ((c.eflags & CpuX86::IF) && c.bus->intr()) || (c.stopFlag && *c.stopFlag) || c.halted ? 2ull << 32 : 0; }
    static uint64_t portIn(CpuX86* cp, uint32_t port, uint32_t sz) {
        JitCore& j = *self(cp); CpuX86& c = *cp;
        if (c.dbgOn) return 1ull << 32;
        try { c.checkIo(uint16_t(port), int(sz)); } catch (const CpuX86::Fault&) { return 1ull << 32; }
        c.totalCycles += uint64_t(j.budget - c.js.cycles); j.budget = c.js.cycles;
        const uint16_t p = uint16_t(port);
        const uint32_t v = sz == 1 ? c.bus->in8(p) : sz == 2 ? c.bus->in16(p) : c.bus->in32(p);
        return v | j.afterIo();
    }
    static uint64_t portOut(CpuX86* cp, uint32_t port, uint32_t v, uint32_t sz) {
        JitCore& j = *self(cp); CpuX86& c = *cp;
        if (c.dbgOn) return 1ull << 32;
        try { c.checkIo(uint16_t(port), int(sz)); } catch (const CpuX86::Fault&) { return 1ull << 32; }
        c.totalCycles += uint64_t(j.budget - c.js.cycles); j.budget = c.js.cycles;
        const uint16_t p = uint16_t(port);
        const uint32_t g = j.gen; const uint64_t k = j.nKills;
        if (sz == 1) c.bus->out8(p, uint8_t(v)); else if (sz == 2) c.bus->out16(p, uint16_t(v)); else c.bus->out32(p, v);
        return g != j.gen || k != j.nKills ? 2ull << 32 : j.afterIo();
    }
    // Shift by CL with its flags, which are in EFLAGS.
    static uint64_t shiftCl(CpuX86* cp, uint32_t v, uint32_t k) { return cp->shift(int(k & 15), v, cp->r[CpuX86::ECX] & 0xFF, int(k >> 4)); }
    static uint64_t readTsc(CpuX86* cp) {
        CpuX86& c = *cp;
        if ((c.cr4 & 4) && c.cpl) return 1;                               // TSD: the interpreter faults
        const uint64_t t = c.tsc() + uint64_t(self(cp)->budget - c.js.cycles);
        c.r[CpuX86::EAX] = uint32_t(t); c.r[CpuX86::EDX] = uint32_t(t >> 32);
        return 0;
    }
    static uint64_t divide(CpuX86* cp, uint32_t b, uint32_t kind) {
        CpuX86& c = *cp;
        uint32_t& ax = c.r[CpuX86::EAX]; uint32_t& dx = c.r[CpuX86::EDX];
        int sz = kind & 7; bool sg = (kind & 8) != 0;
        if (!b) return 1;
        if (!sg) {
            if (sz == 4) { uint64_t n = (uint64_t(dx) << 32) | ax, q = n / b; if (q >> 32) return 1; ax = uint32_t(q); dx = uint32_t(n % b); }
            else if (sz == 2) { uint32_t n = ((dx & 0xFFFF) << 16) | (ax & 0xFFFF), q = n / b; if (q > 0xFFFF) return 1; ax = (ax & 0xFFFF0000u) | q; dx = (dx & 0xFFFF0000u) | (n % b); }
            else { uint32_t n = ax & 0xFFFF, q = n / b; if (q > 0xFF) return 1; ax = (ax & 0xFFFF0000u) | ((n % b) << 8) | q; }
            return 0;
        }
        int64_t n = sz == 4 ? int64_t((uint64_t(dx) << 32) | ax) : sz == 2 ? int64_t(int32_t(((dx & 0xFFFF) << 16) | (ax & 0xFFFF))) : int64_t(int16_t(ax));
        int64_t dv = sz == 4 ? int32_t(b) : sz == 2 ? int16_t(b) : int8_t(b);
        if (dv == -1 && n == INT64_MIN) return 1;
        int64_t q = n / dv, m = n % dv;
        if (sz == 4) { if (q != int32_t(q)) return 1; ax = uint32_t(q); dx = uint32_t(m); }
        else if (sz == 2) { if (q != int16_t(q)) return 1; ax = (ax & 0xFFFF0000u) | (uint32_t(q) & 0xFFFF); dx = (dx & 0xFFFF0000u) | (uint32_t(m) & 0xFFFF); }
        else { if (q != int8_t(q)) return 1; ax = (ax & 0xFFFF0000u) | ((uint32_t(m) & 0xFF) << 8) | (uint32_t(q) & 0xFF); }
        return 0;
    }

    // ------------------------------------------------ stubs
    uint8_t *stEnter = nullptr, *stExit = nullptr, *stLoad[5] = {}, *stStore[5] = {}, *stProbeW = nullptr, *stFall = nullptr,
            *stMat = nullptr, *stDiv = nullptr, *stLookup = nullptr, *stTsc = nullptr, *stSeg = nullptr, *stIn = nullptr, *stOut = nullptr, *stShift = nullptr, *stLoad8 = nullptr;
    enum Exit { X_DISPATCH = 0, X_INTERPRET = 1, X_LINK = 2 };

#ifdef JIT_THREADED
    typedef AsmHost::W W;
    typedef AsmHost::Fn Fn;
    ThreadedRegs& th() { return *reinterpret_cast<ThreadedRegs*>(js.threaded); }
    uint32_t enter(const uint8_t* code) {
        ThreadedRegs& t = th();
        memcpy(t.r, c.r, 32); t.r[AsmHost::CCD] = js.ccD; t.r[AsmHost::CCS] = js.ccS;
        return AsmHost::run(&t, code);
    }
    void spill() { a.spill(off(c.r[0]), off(js.ccD), off(js.ccS)); }
    void reload() { a.reload(off(c.r[0]), off(js.ccD), off(js.ccS)); }
    // Jump to EIP in T0.
    TH_FN(lookup) {
        CpuX86& c = *reinterpret_cast<CpuX86*>(reinterpret_cast<char*>(v) + int32_t(p[1]));
        const uint32_t eip = v->r[AsmHost::T0], lin = eip + c.seg[CpuX86::CS].base;
        c.eip = eip;
        const JitState::Jump& e = c.js.jump[lin & ((1u << JitState::JUMP_BITS) - 1)];
        if (e.lin == lin && e.eip == eip && e.mode == c.js.mode) TH_GO(reinterpret_cast<const W*>(uintptr_t(e.code)));
        v->r[AsmHost::T0] = X_DISPATCH;
        TH_NEXT(2);
    }
    void makeStubs() {
        a.setBase(&c, &th());
        a.p = align(buf);
        const Reg T1 = AsmHost::T1, T2 = AsmHost::T2;
        stExit = a.p; spill(); a.leave();
        for (int sz = 1; sz <= 4; sz *= 2) { stLoad[sz] = a.p; a.movi(T1, uint32_t(sz)); a.helper(0, 0, &slowLoad); a.ret(); }
        stLoad8 = a.p; a.helper(0, 0, &slowLoad8); a.ret();
        for (int sz = 1; sz <= 4; sz *= 2) { stStore[sz] = a.p; a.mov(T1, AsmHost::T3); a.movi(T2, uint32_t(sz)); a.helper(1, 0, &slowStore); a.ret(); }
        stProbeW = a.p; a.helper(2, 0, &probeWrite); a.ret();
        auto whole = [&](uint8_t*& st, int answer, auto* f) { st = a.p; spill(); a.helper(answer, 0, f); reload(); a.ret(); };
        whole(stFall, 3, &fallOne); whole(stMat, 4, &matHelper); whole(stTsc, 3, &readTsc); whole(stShift, 3, &shiftCl); whole(stDiv, 3, &divide);
        stSeg = a.p; a.helper(0, 0, &loadSegment); a.ret();
        stIn = a.p; a.helper(0, 0, &portIn); a.ret();
        stOut = a.p; a.helper(0, 0, &portOut); a.ret();
        stLookup = a.p; a.fn(&lookup); a.q(a.rel(0)); a.jmpAbs(stExit);
        low = a.p = align(a.p);
    }
#else
    uint32_t enter(const uint8_t* code) { return reinterpret_cast<EnterFn>(stEnter)(&c, code); }
    void spill(bool allRegs) {           // registers a call may destroy (or all of them)
#ifdef JIT_A64
        if (allRegs) for (int i = 0; i < 8; i++) a.st32(off(c.r[i]), AsmHost::guest(i));
        a.st32(off(js.ccD), AsmHost::CCD);
#else
        for (int i = 0; i < (allRegs ? 8 : 4); i++) a.st32(off(c.r[i]), AsmHost::guest(i));
        if (allRegs) a.st32(off(js.ccD), AsmHost::CCD);
#endif
        a.st32(off(js.ccS), AsmHost::CCS);
    }
    void reload(bool allRegs) {
#ifdef JIT_A64
        if (allRegs) for (int i = 0; i < 8; i++) a.ld32(AsmHost::guest(i), off(c.r[i]));
        a.ld32(AsmHost::CCD, off(js.ccD));
#else
        for (int i = 0; i < (allRegs ? 8 : 4); i++) a.ld32(AsmHost::guest(i), off(c.r[i]));
        if (allRegs) a.ld32(AsmHost::CCD, off(js.ccD));
#endif
        a.ld32(AsmHost::CCS, off(js.ccS));
    }
    void stubIn() {
#ifdef JIT_A64
        a.w(0xF81F0FFEu);                // str x30, [sp, #-16]!
#else
        a.subsp(8 + AsmHost::SHADOW);
#endif
    }
    void stubOut() {
#ifdef JIT_A64
        a.w(0xF84107FEu);                // ldr x30, [sp], #16
#else
        a.addsp(8 + AsmHost::SHADOW);
#endif
        a.ret();
    }
    // T0, T1 (and T2) hold the arguments after BASE; the result lands in rax/x0.
    void argsFromT(int n) {
#ifdef JIT_A64
        if (n > 2) a.mov(3, 2);
        if (n > 1) a.mov(2, 1);
        if (n > 0) a.mov(1, 0);
        a.movp(0, AsmHost::BASE);
#elif defined(_WIN32)
        // rax, rcx, rdx -> rdx, r8, r9; rbp -> rcx
        if (n > 2) a.mov(9, 2);
        if (n > 1) a.mov(8, 1);
        if (n > 0) a.mov(2, 0);
        a.movp(1, AsmHost::BASE);
#else
        // rax, rcx, rdx -> rsi, rdx, rcx; rbp -> rdi
        if (n > 2) a.mov(8, 2);
        if (n > 1) a.mov(2, 1);
        if (n > 2) a.mov(1, 8);
        if (n > 0) a.mov(6, 0);
        a.movp(7, AsmHost::BASE);
#endif
    }
    // 64-bit result: low half to T1, high half to T2
    void splitResult() {
#ifdef JIT_A64
        a.w(0xD360FC00u | (0 << 5) | 2);     // lsr x2, x0, #32
        a.mov(1, 0);
#else
        a.mov(1, 0);
        a.b(0x48); a.b(0xC1); a.b(0xE8); a.b(32);   // shr rax, 32
        a.mov(2, 0);
#endif
    }
    void makeStubs() {
        a.p = buf;
        // enter(cpu, code)
        stEnter = a.p;
#ifdef JIT_A64
        a.w(0xA9BA7BFDu);                    // stp x29, x30, [sp, #-96]!
        a.w(0x910003FDu);                    // mov x29, sp
        for (int i = 0; i < 5; i++) a.w(0xA9000000u | (uint32_t(2 + 2 * i) << 15) | (uint32_t(20 + 2 * i) << 10) | (31u << 5) | uint32_t(19 + 2 * i));   // stp x19.., [sp, #16+16i]
        a.movp(19, 0); a.movp(16, 1);
        a.ldp(AsmHost::TLB, off(js.tlbPtr));
#else
        a.pushr(3); a.pushr(5); a.pushr(6); a.pushr(7); for (int i = 12; i < 16; i++) a.pushr(i);
        a.subsp(8 + AsmHost::SHADOW);        // 8 pushes + return address + 8: aligned
        a.movp(5, AsmHost::A0); a.movp(0, AsmHost::A1);
#endif
        reload(true);
#ifdef JIT_A64
        a.jmpReg(16);
#else
        a.jmpReg(0);
#endif
        // exit: reason in T0
        stExit = a.p;
        spill(true);
#ifdef JIT_A64
        for (int i = 0; i < 5; i++) a.w(0xA9400000u | (uint32_t(2 + 2 * i) << 15) | (uint32_t(20 + 2 * i) << 10) | (31u << 5) | uint32_t(19 + 2 * i));
        a.w(0xA8C67BFDu);                    // ldp x29, x30, [sp], #96
#else
        a.addsp(8 + AsmHost::SHADOW);
        for (int i = 15; i >= 12; i--) a.popr(i);
        a.popr(7); a.popr(6); a.popr(5); a.popr(3);
#endif
        a.ret();
        // load sz bytes at T0: T1 = value, T2 = nonzero to give up; T0 kept
        for (int sz = 1; sz <= 4; sz *= 2) {
            stLoad[sz] = a.p;
            stubIn(); a.st32(off(js.tmpLin), AsmHost::T0); spill(false);
            a.movi(AsmHost::T1, uint32_t(sz)); argsFromT(2); a.callFn(reinterpret_cast<const void*>(&slowLoad));
            splitResult(); reload(false); a.ld32(AsmHost::T0, off(js.tmpLin)); stubOut();
        }
        stLoad8 = a.p;
        stubIn(); a.st32(off(js.tmpLin), AsmHost::T0); spill(false);
        argsFromT(1); a.callFn(reinterpret_cast<const void*>(&slowLoad8));
        splitResult(); reload(false); a.ld32(AsmHost::T0, off(js.tmpLin)); stubOut();
        // store T3 at T0: T2 = nonzero to give up
        for (int sz = 1; sz <= 4; sz *= 2) {
            stStore[sz] = a.p;
            stubIn(); a.st32(off(js.tmpLin), AsmHost::T0); spill(false);
            a.mov(AsmHost::T1, AsmHost::T3); a.movi(AsmHost::T2, uint32_t(sz)); argsFromT(3); a.callFn(reinterpret_cast<const void*>(&slowStore));
            a.mov(AsmHost::T2, 0); reload(false); a.ld32(AsmHost::T0, off(js.tmpLin)); stubOut();
        }
        // write probe of T1 bytes at T0: T1 (64 bits) = host adjustment, 0 to give up
        stProbeW = a.p;
        stubIn(); a.st32(off(js.tmpLin), AsmHost::T0); spill(false);
        argsFromT(2); a.callFn(reinterpret_cast<const void*>(&probeWrite));
        a.movp(AsmHost::T1, 0); reload(false); a.ld32(AsmHost::T0, off(js.tmpLin)); stubOut();
        // interpret one: T0 = next EIP, T1 = mode may change; T0 = nonzero to leave
        stFall = a.p;
        stubIn(); spill(true); argsFromT(2); a.callFn(reinterpret_cast<const void*>(&fallOne)); reload(true); stubOut();
        stMat = a.p;
        stubIn(); spill(true); argsFromT(0); a.callFn(reinterpret_cast<const void*>(&matHelper)); reload(true); stubOut();
        stTsc = a.p;
        stubIn(); spill(true); argsFromT(0); a.callFn(reinterpret_cast<const void*>(&readTsc)); reload(true); stubOut();
        // T0 = selector or port, T1 = segment, size or value (T2 = size): T1 = value, T2 = 1 or 2 as above
        stSeg = a.p;
        stubIn(); spill(false); argsFromT(2); a.callFn(reinterpret_cast<const void*>(&loadSegment)); splitResult(); reload(false); stubOut();
        stIn = a.p;
        stubIn(); spill(false); argsFromT(2); a.callFn(reinterpret_cast<const void*>(&portIn)); splitResult(); reload(false); stubOut();
        stOut = a.p;
        stubIn(); spill(false); argsFromT(3); a.callFn(reinterpret_cast<const void*>(&portOut)); splitResult(); reload(false); stubOut();
        // T0 shifted by CL, T1 = operation | size << 4
        stShift = a.p;
        stubIn(); spill(true); argsFromT(2); a.callFn(reinterpret_cast<const void*>(&shiftCl)); reload(true); stubOut();
        // divide by T0, T1 = kind; T0 = nonzero for a divide error
        stDiv = a.p;
        stubIn(); spill(true); argsFromT(2); a.callFn(reinterpret_cast<const void*>(&divide)); reload(true); stubOut();
        // jump to EIP in T0
        stLookup = a.p;
        {
            Label miss;
            a.st32(off(c.eip), AsmHost::T0);
            a.mov(AsmHost::T1, AsmHost::T0); a.addm(AsmHost::T1, off(c.seg[CpuX86::CS].base));
            a.andi(AsmHost::T2, AsmHost::T1, (1u << JitState::JUMP_BITS) - 1);
            a.shli(AsmHost::T2, AsmHost::T2, 5);
            int32_t jo = off(js.jump[0]);
#ifdef JIT_A64
            a.movip(16, uint64_t(int64_t(jo)));
            a.w(0x8B000000u | (16u << 16) | (19u << 5) | 16);       // add x16, x19, x16
            a.w(0x8B000000u | (2u << 16) | (16u << 5) | 16);        // add x16, x16, x2
            a.w(0x29400000u | (10u << 10) | (16u << 5) | 9);        // ldp w9, w10, [x16]
            a.w(0xB9400000u | (2u << 10) | (16u << 5) | 11);        // ldr w11, [x16, #8]
            a.cmp(9, 1); a.jcc(AsmHost::NE, miss);
            a.cmp(10, 0); a.jcc(AsmHost::NE, miss);
            a.ld32(12, off(js.mode)); a.cmp(11, 12); a.jcc(AsmHost::NE, miss);
            a.w(0xF9400000u | (2u << 10) | (16u << 5) | 16);        // ldr x16, [x16, #16]
            a.jmpReg(16);
#else
            auto cmpJ = [&](Reg r, int f) { a.b(0x3B); a.b(uint8_t(0x84 | (r << 3))); a.b(uint8_t((2 << 3) | 5)); a.d(uint32_t(jo + f)); a.jcc(AsmHost::NE, miss); };
            cmpJ(1, 0); cmpJ(0, 4);
            a.ld32(1, off(js.mode)); cmpJ(1, 8);
            a.b(0xFF); a.b(0xA4); a.b(uint8_t((2 << 3) | 5)); a.d(uint32_t(jo + 16));      // jmp [rbp + rdx + jo + 16]
#endif
            a.bind(miss);
            a.movi(AsmHost::T0, X_DISPATCH);
            a.jmpAbs(stExit);
        }
        low = a.p = align(a.p);
        AsmHost::flushCache(buf, low);
    }
#endif
    static uint8_t* align(uint8_t* p) { return reinterpret_cast<uint8_t*>((uintptr_t(p) + 15) & ~uintptr_t(15)); }

#include "x86jit_decode.inc"
#include "x86jit_gen.inc"

    // ------------------------------------------------ blocks
    static uint32_t hashOf(uint32_t phys) { return (phys ^ (phys >> 13)) & (HASH - 1); }
    Block* find(uint32_t phys, uint32_t eip, uint32_t mode) {
        for (Block* b : table[hashOf(phys)]) if (b->phys == phys && b->eip == eip && b->mode == mode) return b;
        return nullptr;
    }
    void clearBlocks() {
        for (Block* b : all) delete b;
        all.clear(); links.clear();
        for (auto& t : table) t.clear();
        for (auto* p : pages) if (p) { p->chunks = 0; p->blocks.clear(); p->patched.clear(); memset(p->bytes, 0, sizeof p->bytes); }
        clearJumps();
    }
    void clearJumps() { for (auto& e : js.jump) { e.mode = 0; e.code = 0; } }
    void clearTlb() { for (auto& u : js.tlb) for (auto& e : u) { e.tagR = e.tagW = 1; } }
    void bumpGen() { gen = (gen + 1) & 0xFF; if (!gen) { gen = 1; clearJumps(); } }
    void dropAll() { writable(true); clearBlocks(); a.p = low; nFlush++; bumpGen(); writable(false); }

    void kill(Block* b) {
        if (b->dead) return;
        b->dead = true; nKills++;
        auto& t = table[hashOf(b->phys)];
        t.erase(std::remove(t.begin(), t.end(), b), t.end());
        AsmHost sv = a;
        a.p = b->code; a.jmpAbs(b->deadStub);                 // anything still pointing here leaves
        AsmHost::flushCache(b->code, a.p);
        a = sv;
        for (uint32_t i : b->in) if (links[i].to == b) { AsmHost::patchJump(links[i].site, links[i].stub); links[i].to = nullptr; }
        b->in.clear();
    }
    // Bytes of physical memory changed.
    void wrote(uint32_t pa, uint32_t len) {
        while (len) {
            uint32_t pg = pa >> 12, o = pa & 0xFFF, n = std::min<uint32_t>(len, 0x1000 - o);
            PageInfo* pi = pg < pages.size() ? pages[pg] : nullptr;
            if (pi && pi->chunks) {
                int f = int(o >> 6), l = int((o + n - 1) >> 6);
                uint64_t m = (l - f == 63) ? ~0ull : (((1ull << (l - f + 1)) - 1) << f);
                if ((pi->chunks & m) && pi->hit(o, n)) {
                    writable(true);
                    uint64_t left = 0; size_t w = 0;
                    bool any = false;
                    for (Block* b : pi->blocks) { if ((b->chunks & m) && b->hit(o, n)) { kill(b); noteKill(b->phys); any = true; } else { left |= b->chunks; pi->blocks[w++] = b; } }
                    if (any && n <= 4) {
                        if (pi->patched.empty()) pi->patched.assign(0x1000, 0);
                        for (uint32_t k = o; k < o + n; k++) if (pi->patched[k] < 255) pi->patched[k]++;
                    }
                    pi->blocks.resize(w); pi->chunks = left;
                    if (any) { memset(pi->bytes, 0, sizeof pi->bytes); for (Block* b : pi->blocks) pi->add(*b); }
                    writable(false);
                    // (an emptied page becomes writable directly when its entry is next filled)
                    if (!left) c.dropWriteEntries();
                }
            }
            pa += n; len -= n;
        }
    }
    // Code that keeps being rewritten isn't worth translating each time.
    Hot& hotOf(uint32_t phys) { return hot[(phys ^ (phys >> 14)) & (hot.size() - 1)]; }
    void noteKill(uint32_t phys) { Hot& h = hotOf(phys); if (h.phys != phys) { h.phys = phys; h.n = 0; h.cool = 0; } h.n = uint16_t(h.n | 0x100); if (h.cool < 0xF000) h.cool = uint16_t(h.cool + 8); }

    // Physical address of the code at CS:EIP, if it can be translated.
    bool codeAt(uint32_t lin, uint32_t& phys) {
        CpuX86::Tlb* t = &c.tlbR[(lin >> 12) & (CpuX86::TLB_SIZE - 1)];
        if (t->tag != ((lin & 0xFFFFF000u) | c.userTag)) {
            try { t = c.fill(lin, false); } catch (const CpuX86::Fault&) { return false; }
        }
        uint32_t pg = t->phys >> 12;
        if (!t->host || pg >= c.mapPages || c.rdMap[pg] != t->host || (c.wrMap[pg] && c.wrMap[pg] != t->host) || (t->phys >= 0xA0000 && t->phys < 0xC0000)) return false;
        phys = t->phys | (lin & 0xFFF);
        return true;
    }

    // ------------------------------------------------ running
    int run(int cycles) {
        js.cycles = cycles; budget = cycles; extra = 0; js.sliceTotal = cycles;
        materialise();
        while (js.cycles > 0 && !(c.stopFlag && *c.stopFlag)) {
            if (c.halted || c.nmiPending || c.inhibitIrq || c.special() || ((c.eflags & CpuX86::IF) && c.bus->intr())) {
                if (c.halted && !c.nmiPending && !((c.eflags & CpuX86::IF) && c.bus->intr())) { break; }
                interpret();
                continue;
            }
            uint32_t mode = calcMode(), lin = c.seg[CpuX86::CS].base + c.eip, phys;
            js.mode = mode;
            nDisp++;
            if (!codeAt(lin, phys)) { interpret(); continue; }
            Block* b = find(phys, c.eip, mode & ((1u << M_GEN) - 1));
            if (!b) {
                Hot& h = hotOf(phys);
                if (h.phys != phys) { h.phys = phys; h.n = 0; h.cool = 0; }
                if (h.cool > 200) { h.cool--; interpretRun(); continue; }
                if ((h.n & 0xFF) < X86Jit::threshold) { h.n++; interpretRun(); continue; }
                b = translate(lin, phys, mode);
                if (!b) { interpret(); continue; }
                mode = js.mode;
            }
            JitState::Jump& e = js.jump[lin & ((1u << JitState::JUMP_BITS) - 1)];
            e.lin = lin; e.eip = c.eip; e.mode = mode; e.code = uint64_t(uintptr_t(b->code));
            enterBlock(b);
        }
        c.totalCycles += uint64_t(budget - js.cycles);
        const int used = cycles + extra - js.cycles;
        js.sliceTotal = js.cycles;           // sliceUsed() is 0 between slices
        return used;
    }
    int extra = 0;
    void interpret() {
        c.totalCycles += uint64_t(budget - js.cycles);
        js.cycles -= c.step();
        budget = js.cycles;
    }
    // A stretch of interpretation: up to the next jump.
    void interpretRun() {
        for (int i = 0; i < 24 && js.cycles > 0; i++) {
            uint32_t e = c.eip;
            interpret();
            if (c.eip - e > 15 || c.halted || c.inhibitIrq) break;
        }
    }
    void enterBlock(Block* b) {
        js.tlbPtr = js.tlb[c.userTag & 1];
        // A block longer than what is left still runs, or a short slice would get nowhere.
        if (js.cycles < b->cost) { int d = b->cost - js.cycles; js.cycles += d; budget += d; extra += d; js.sliceTotal += d; }
        for (;;) {
            uint32_t why = enter(b->code);
            if (why == X_INTERPRET) { materialise(); interpret(); return; }
            if (why == X_LINK) {
                // A jump inside the page to code not joined up yet.
                uint32_t id = js.tmp;
                if (js.cycles <= 0) break;
                uint32_t lin = c.seg[CpuX86::CS].base + c.eip, phys;
                if (!codeAt(lin, phys)) break;
                uint32_t mode = js.mode;
                Block* t = find(phys, c.eip, mode & ((1u << M_GEN) - 1));
                if (!t) {
                    Hot& h = hotOf(phys);
                    if (h.phys != phys) { h.phys = phys; h.n = 0; h.cool = 0; }
                    if (h.cool > 200 || (h.n & 0xFF) < X86Jit::threshold) break;
                    uint64_t fl = nFlush;
                    t = translate(lin, phys, mode);
                    if (!t) break;
                    if (fl != nFlush) { b = t; continue; }
                }
                Link& l = links[id];
                if (!l.from->dead && !l.to && l.eip == t->eip) {
                    writable(true); AsmHost::patchJump(l.site, t->code); writable(false);
                    l.to = t; t->in.push_back(id);
                }
                b = t;
                continue;
            }
            break;
        }
        materialise();
    }
};

// ---------------------------------------------------------------- the public face

int X86Jit::threshold = 3, X86Jit::blockMax = 64;

JitCore* JitCore::self(CpuX86* c) { return reinterpret_cast<JitCore*>(c->jit); }

X86Jit* X86Jit::create(CpuX86* cpu) {
    JitCore* j = new JitCore(*cpu);
    if (!j->alloc()) { delete j; return nullptr; }
    JitCore::writable(true); j->makeStubs(); JitCore::writable(false);
    j->clearTlb(); j->clearJumps();
    return reinterpret_cast<X86Jit*>(j);
}
void X86Jit::destroy(X86Jit* j) { delete reinterpret_cast<JitCore*>(j); }
int X86Jit::run(X86Jit* j, int cycles) { return reinterpret_cast<JitCore*>(j)->run(cycles); }
void X86Jit::flushTlb(X86Jit* j) { auto* t = reinterpret_cast<JitCore*>(j); t->clearTlb(); t->bumpGen(); }
void X86Jit::flushPage(X86Jit* j, uint32_t lin) {
    auto* t = reinterpret_cast<JitCore*>(j);
    for (auto& u : t->js.tlb) { auto& e = u[(lin >> 12) & ((1 << JitState::TLB_BITS) - 1)]; e.tagR = e.tagW = 1; }
    t->bumpGen();
}
void X86Jit::written(X86Jit* j, uint32_t pa, uint32_t len) { reinterpret_cast<JitCore*>(j)->wrote(pa, len); }
bool X86Jit::isCode(X86Jit* j, uint32_t pg) { auto* t = reinterpret_cast<JitCore*>(j); return pg < t->pages.size() && t->pages[pg] && t->pages[pg]->chunks; }
void X86Jit::reset(X86Jit* j) { auto* t = reinterpret_cast<JitCore*>(j); t->materialise(); t->dropAll(); t->clearTlb(); }
void X86Jit::stats(X86Jit* j, uint64_t o[8]) { auto* t = reinterpret_cast<JitCore*>(j); o[0] = t->nBlocks; o[1] = uint64_t(t->a.p - t->buf); o[2] = t->nKills; o[3] = t->nFalls; o[4] = t->nBails; o[5] = t->nDisp; o[6] = t->nFlush; o[7] = t->nInsns; }

#else   // no translator on this host: the interpreter runs everything

int X86Jit::threshold = 3, X86Jit::blockMax = 64;
X86Jit* X86Jit::create(CpuX86*) { return nullptr; }
void X86Jit::destroy(X86Jit*) {}
int X86Jit::run(X86Jit*, int) { return 0; }
void X86Jit::flushTlb(X86Jit*) {}
void X86Jit::flushPage(X86Jit*, uint32_t) {}
void X86Jit::written(X86Jit*, uint32_t, uint32_t) {}
bool X86Jit::isCode(X86Jit*, uint32_t) { return false; }
void X86Jit::reset(X86Jit*) {}
void X86Jit::stats(X86Jit*, uint64_t o[8]) { for (int i = 0; i < 8; i++) o[i] = 0; }
#endif
