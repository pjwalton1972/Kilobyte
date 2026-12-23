// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Voodoo Graphics: the bus side (PCI, registers, linear frame buffer, texture
// downloads, FIFO, RAMDAC, video timing) and the queue that feeds the raster
// workers. The pixel engine is voodoo_raster.cpp.
#include "voodoo.h"
#include "voodoo_raster.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

using namespace voodoo;

namespace {

// Registers, by word address
enum Reg {
    R_STATUS = 0x000 / 4, R_VAX = 0x008 / 4, R_VCY = 0x01C / 4, R_START = 0x020 / 4, R_DX = 0x040 / 4, R_DY = 0x060 / 4,
    R_TRIANGLE = 0x080 / 4, R_FVAX = 0x088 / 4, R_FVCY = 0x09C / 4, R_FSTART = 0x0A0 / 4, R_FTRIANGLE = 0x100 / 4,
    R_COLORPATH = 0x104 / 4, R_FOGMODE = 0x108 / 4, R_ALPHAMODE = 0x10C / 4, R_FBZMODE = 0x110 / 4, R_LFBMODE = 0x114 / 4,
    R_CLIPLR = 0x118 / 4, R_CLIPTB = 0x11C / 4, R_NOP = 0x120 / 4, R_FASTFILL = 0x124 / 4, R_SWAP = 0x128 / 4,
    R_FOGCOLOR = 0x12C / 4, R_ZACOLOR = 0x130 / 4, R_CHROMAKEY = 0x134 / 4, R_STIPPLE = 0x140 / 4, R_COLOR0 = 0x144 / 4,
    R_COLOR1 = 0x148 / 4, R_PIXELSIN = 0x14C / 4, R_PIXELSOUT = 0x15C / 4, R_FOGTABLE = 0x160 / 4, R_FOGEND = 0x1DC / 4,
    R_INIT4 = 0x200 / 4, R_VRETRACE = 0x204 / 4, R_BACKPORCH = 0x208 / 4, R_DIMENSIONS = 0x20C / 4, R_INIT0 = 0x210 / 4,
    R_INIT1 = 0x214 / 4, R_INIT2 = 0x218 / 4, R_INIT3 = 0x21C / 4, R_HSYNC = 0x220 / 4, R_VSYNC = 0x224 / 4,
    R_CLUT = 0x228 / 4, R_DAC = 0x22C / 4, R_FILTER = 0x230 / 4,
    R_TEXMODE = 0x300 / 4, R_TLOD = 0x304 / 4, R_TDETAIL = 0x308 / 4, R_TEXBASE = 0x30C / 4, R_TEXBASE38 = 0x318 / 4,
    R_TINIT0 = 0x31C / 4, R_TINIT1 = 0x320 / 4, R_NCC = 0x324 / 4, R_NCCEND = 0x380 / 4
};

constexpr uint32_t INIT3_STRAPS = 0x1F00;   // memory type (bits 8-10) and VGA pass power-on straps
constexpr uint32_t INIT3_BOARD = 0x0200;    // type 2: with the texture units' own 2, a 50 MHz board

struct TmuRegs {
    uint32_t mode, lod, detail, base[4], init0, init1;
    uint32_t ncc[24];
    uint32_t palette[256];
    Tmu it;                         // iterator start values and slopes
};

struct FifoEntry { uint32_t addr, data, bytes; };

int64_t floatToFixed(uint32_t f, int frac) {
    int e = int((f >> 23) & 0xFF) - 127 - 23 + frac;
    int64_t m = (f & 0x7FFFFF) | 0x800000;
    if (!(f & 0x7F800000)) return 0;
    if (e < 0) m = e > -64 ? m >> -e : 0;
    else m = e < 39 ? m << e : INT64_MAX;
    return f & 0x80000000u ? -m : m;
}

uint32_t swapBytes(uint32_t v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }
int64_t signExtend(int64_t v, int bits) { return int64_t(uint64_t(v) << (64 - bits)) >> (64 - bits); }

} // namespace

struct Voodoo::Impl {
    Voodoo& owner;
    Options opt;
    uint32_t fbBytes, tmuBytes;

    // ------------------------------------------------ board state
    uint8_t cfg[256];
    uint32_t initEnable;
    uint32_t reg[256];              // as written, for the registers that are plain values
    uint32_t start[5], ddx[5], ddy[5];      // R, G, B, A, Z
    int64_t w, dwdx, dwdy;          // the frame buffer chip's W, 32 fraction bits
    int16_t vx[3], vy[3];
    uint8_t fogBlend[64], fogDelta[64];
    TmuRegs tmu[2];
    std::vector<uint16_t> fb;
    std::vector<uint8_t> tex[2];
    uint32_t clut[33];
    int front, back;
    bool swapWaiting;               // a synchronised swap is at the head of the FIFO
    uint32_t swapInterval;
    uint32_t swapsPending;
    uint32_t vblanks;               // since the last swap
    uint32_t vblankDebt;            // retraces a forced swap has already used
    uint32_t swaps;
    std::vector<FifoEntry> fifo;
    size_t fifoHead = 0;
    uint16_t halfLow[2];            // low halves waiting for their other half: bytes, texture words
    // RAMDAC
    uint8_t dacPal[3][256], dacWr, dacRd, dacComp, dacMask, dacCmd, dacResult;
    uint8_t pllWr, pllRd, pllHalf, pll[16][2];
    uint8_t dacBackdoor, dacIndex[256];
    // Video timing: nextVsync is when the sync pulse next starts
    double nextVsync, framePeriod, lineTime;
    int syncLines, frameLines;
    double stall;
    bool loaded = false;            // from a saved state: the clock may not be right until the machine runs
    double aheadLoaded = 0;
    Stats counters;                 // from linear frame buffer writes and before the last reset

    // ------------------------------------------------ queue to the workers
    static constexpr uint64_t RING = 2048;
    static constexpr int STATES = 192, PALETTES = 48;
    struct alignas(64) Worker {
        std::atomic<uint64_t> tail{0};
        std::atomic<bool> sleeping{false};
        std::thread th;
        Scratch scratch;
    };
    std::vector<Cmd> ring;
    alignas(64) std::atomic<uint64_t> head{0};
    uint64_t announced = 0;
    alignas(64) std::atomic<bool> quit{false}, mainWaiting{false};
    std::mutex mx;
    std::condition_variable work, done;
    std::vector<std::unique_ptr<Worker>> workers;
    std::unique_ptr<Scratch> own;           // for drawing on this thread
    struct StateSlot { State s; uint64_t last = 0; };
    std::vector<StateSlot> states;
    int cur = 0;
    bool stateDirty = true;
    struct PaletteSlot { TexelTable t; uint64_t last = 0; };
    std::vector<PaletteSlot> palettes;
    int nextPalette = 0;
    // The slot with each TMU's palette, RGBA6666 palette, NCC 0 and NCC 1, then
    // the same without alpha (which 16-bit texels bring); -1: out of date
    int palSlot[2][8];
    int statePal[2] = { -1, -1 };   // the slots the current state uses
    uint64_t pageLast[2][64] = {};  // the last command that reads each 64K of texture memory
    uint64_t bufLast[3] = {};       // the last command that draws in each colour buffer
    TexState layout[2];              // of the texture each TMU's registers describe, for downloads
    bool layoutDirty[2] = { true, true };
    bool reference = false;
    uint32_t gammaR[32], gammaG[64], gammaB[32];
    bool gammaDirty = true;

    Impl(Voodoo& o, const Options& p) : owner(o), opt(p) {
        opt.fbMB = opt.fbMB >= 4 ? 4 : 2;
        opt.tmus = opt.tmus >= 2 ? 2 : 1;
        opt.tmuMB = opt.tmuMB >= 4 ? 4 : 2;
        fbBytes = uint32_t(opt.fbMB) << 20;
        tmuBytes = uint32_t(opt.tmuMB) << 20;
        buildTables();
        fb.resize(fbBytes / 2 + 8);         // (spans are written in blocks of eight)
        for (int t = 0; t < opt.tmus; t++) tex[t].resize(tmuBytes);
        ring.resize(RING);
        states.resize(STATES);
        palettes.resize(PALETTES);
        own = std::make_unique<Scratch>();
        reset(true);
        startWorkers(opt.threads);
    }
    ~Impl() { stopWorkers(); }

    double now() {
        double t = owner.clock ? owner.clock() : owner.manualTime;
        if (loaded) { loaded = false; nextVsync = t + aheadLoaded; }
        return t;
    }

    // ================================================ workers

    void startWorkers(int n) {
        if (n < 0) {
            unsigned c = std::thread::hardware_concurrency();
            n = c >= 6 ? 3 : c >= 4 ? 2 : c >= 2 ? 1 : 0;
        }
        n = std::min(n, 3);
        quit = false;
        for (int i = 0; i < n; i++) {
            workers.push_back(std::make_unique<Worker>());
            workers[size_t(i)]->tail = head.load();
        }
        for (int i = 0; i < n; i++) workers[size_t(i)]->th = std::thread([this, i, n] { run(*workers[size_t(i)], i, n); });
    }

    void stopWorkers() {
        waitIdle();
        { std::lock_guard<std::mutex> l(mx); quit = true; }
        work.notify_all();
        for (auto& w : workers) { w->th.join(); counters.add(w->scratch.stats); }
        workers.clear();
    }

    void run(Worker& w, int id, int n) {
        uint64_t t = w.tail.load();
        int idle = 0;
        for (;;) {
            uint64_t h = head.load(std::memory_order_acquire);
            if (t != h) {
                idle = 0;
                const bool ref = reference;
                while (t != h) {
                    draw(ring[t % RING], w.scratch, id, n, ref);
                    w.tail.store(++t, std::memory_order_release);
                }
                if (mainWaiting.load()) { std::lock_guard<std::mutex> l(mx); done.notify_one(); }
                continue;
            }
            // More usually follows soon; then sleep.
            if (++idle < 8) { std::this_thread::yield(); continue; }
            idle = 0;
            std::unique_lock<std::mutex> l(mx);
            w.sleeping = true;
            work.wait(l, [&] { return quit || head.load() != t; });
            w.sleeping = false;
            if (quit) return;
        }
    }

    // Sleeping workers are told once about what's in the queue. (One on its way to
    // sleep looks at the queue again first.) Programs that wait by reading the
    // status register come here thousands of times a frame.
    void wake() {
        const uint64_t h = head.load(std::memory_order_relaxed);
        if (h == announced) return;
        announced = h;
        for (auto& w : workers)
            if (w->sleeping.load()) {
                { std::lock_guard<std::mutex> l(mx); }
                work.notify_all();
                return;
            }
    }

    uint64_t slowest() const {
        uint64_t t = head.load(std::memory_order_relaxed);
        for (auto& w : workers) t = std::min(t, w->tail.load(std::memory_order_acquire));
        return t;
    }

    // Waits until every worker has finished the commands before seq.
    void waitFor(uint64_t seq) {
        if (slowest() >= seq) return;
        wake();
        for (int i = 0; i < 200; i++) { if (slowest() >= seq) return; std::this_thread::yield(); }
        std::unique_lock<std::mutex> l(mx);
        mainWaiting = true;
        // (the time limit covers a worker that looked just before the flag was set)
        while (slowest() < seq) done.wait_for(l, std::chrono::microseconds(200));
        mainWaiting = false;
    }
    void waitIdle() { waitFor(head.load(std::memory_order_relaxed)); }

    // Where the next command goes: fill it in, then push().
    Cmd& nextCmd() {
        uint64_t h = head.load(std::memory_order_relaxed);
        if (!workers.empty() && h - slowest() >= RING) waitFor(h + 1 - RING + RING / 4);
        return ring[h % RING];
    }

    // rows: the last row of memory it can touch
    void push(int rows, int right) {
        uint64_t h = head.load(std::memory_order_relaxed);
        Cmd& c = ring[h % RING];
        const State& s = *c.st;
        const bool rotating = (s.fbz & (FBZ_STIPPLE | FBZ_STIPPAT)) == FBZ_STIPPLE && c.kind == Cmd::TRIANGLE;
        // Rows that share memory with others, and a stipple that carries over
        // from pixel to pixel, have to be drawn in order.
        if (workers.empty() || rotating || rows > s.safeRows || uint32_t(right) > s.rowPixels) {
            waitIdle();
            own->rot = reg[R_STIPPLE];
            draw(c, *own, 0, 1, reference);
            if (rotating) reg[R_STIPPLE] = own->rot;
            return;
        }
        head.store(h + 1);
        states[size_t(cur)].last = h + 1;
        bufLast[s.target] = h + 1;
        if ((h & 63) == 63) wake();
    }

    // ================================================ the registers' snapshot

    void retireState() {
        StateSlot& o = states[size_t(cur)];
        if (o.last <= slowest()) return;
        for (int t = 0; t < 2; t++) {
            if (!(t ? o.s.useT1 : o.s.useT0)) continue;
            for (uint64_t p = o.s.tex[t].pages; p; p &= p - 1) {
                uint64_t& l = pageLast[t][__builtin_ctzll(p)];
                l = std::max(l, o.last);
            }
            if (statePal[t] >= 0) palettes[size_t(statePal[t])].last = std::max(palettes[size_t(statePal[t])].last, o.last);
        }
    }

    // Texel table for a palettised or NCC format, made if it isn't there
    int paletteFor(int t, int kind) {
        int& slot = palSlot[t][kind];
        if (slot >= 0) return slot;
        bool used;
        do {                        // the next slot no TMU still points at
            nextPalette = (nextPalette + 1) % PALETTES;
            used = false;
            for (auto& a : palSlot) for (int b : a) used |= b == nextPalette;
        } while (used);
        PaletteSlot& p = palettes[size_t(nextPalette)];
        waitFor(p.last);
        const TmuRegs& r = tmu[t];
        const uint32_t opaque = kind & 4 ? 0 : 255;
        kind &= 3;
        auto rgb = [](uint32_t a, uint32_t R, uint32_t g, uint32_t b) { return (uint64_t(a) << 48) | (uint64_t(R) << 32) | (uint64_t(g) << 16) | b; };
        if (kind == 0) for (int i = 0; i < 256; i++) { uint32_t v = r.palette[i]; p.t.e[i] = rgb(opaque, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF); }
        else if (kind == 1) {
            auto x = [](uint32_t v) { v &= 63; return (v << 2) | (v >> 4); };
            for (int i = 0; i < 256; i++) { uint32_t v = r.palette[i]; p.t.e[i] = rgb(x(v >> 18), x(v >> 12), x(v >> 6), x(v)); }
        } else {
            const uint32_t* n = r.ncc + (kind - 2) * 12;
            for (int i = 0; i < 256; i++) {
                int y = int((n[i >> 6] >> (((i >> 4) & 3) * 8)) & 0xFF);
                uint32_t a = n[4 + ((i >> 2) & 3)], b = n[8 + (i & 3)];
                auto part = [&](int sh) {
                    int v = y + int(signExtend((a >> sh) & 0x1FF, 9)) + int(signExtend((b >> sh) & 0x1FF, 9));
                    return uint32_t(std::max(0, std::min(255, v)));
                };
                p.t.e[i] = rgb(opaque, part(18), part(9), part(0));
            }
        }
        slot = nextPalette;
        return slot;
    }

    void textureLayout(TexState& t, const TmuRegs& r) {
        const uint32_t l = r.lod;
        t.wide = ((r.mode >> 8) & 15) >= 8;
        int aspect = (l >> 21) & 3, ws = (l & (1u << 20)) ? 0 : aspect, hs = (l & (1u << 20)) ? aspect : 0;
        // A split texture has only its even or odd levels in this unit. A
        // two-pass trilinear one has them all, and each pass uses half.
        const uint32_t half = (l & (1u << 18)) ? 0x0AA : 0x155;
        const uint32_t stored = (l & (1u << 19)) ? half : 0x1FF;
        const uint32_t used = (r.mode & TM_TRILINEAR) ? half & stored : stored;
        const bool multi = (l & (1u << 24)) != 0;
        uint32_t off = 0;
        for (int i = 0; i <= 8; i++) {
            t.smax[i] = (0xFF >> ws) >> i;
            t.tmax[i] = (0xFF >> hs) >> i;
            t.sShift[i] = std::max(0, 8 - ws - i);
            // With several base registers each level keeps its place in the
            // chain; software allows for that in the addresses it gives.
            uint32_t base = r.base[!multi || i == 0 ? 0 : std::min(i, 3)];
            t.base[i] = (((base & 0xFFFFF) << 3) + off) & (tmuBytes - 1);
            // Room for each level: the narrow side counts as at least two
            // texels, and nothing takes fewer than four.
            uint32_t n = std::max<uint32_t>((256u >> i) * std::max(2u, (256u >> aspect) >> i), 4);
            if (stored & (1u << i)) off += n << (t.wide ? 1 : 0);
        }
        for (int i = 0; i <= 9; i++) {
            int v = std::min(i, 8);
            if (!((used >> v) & 1)) v += v < 8 ? 1 : -1;
            if (v == 8 && !((used >> 8) & 1)) v = 7;
            t.level[i] = uint8_t(v);
        }
    }

    void snapshot() {
        retireState();
        cur = (cur + 1) % STATES;
        waitFor(states[size_t(cur)].last);
        states[size_t(cur)].last = 0;
        stateDirty = false;
        State& s = states[size_t(cur)].s;
        s.cp = reg[R_COLORPATH]; s.fbz = reg[R_FBZMODE]; s.alpha = reg[R_ALPHAMODE]; s.fog = reg[R_FOGMODE];
        s.c0 = reg[R_COLOR0]; s.c1 = reg[R_COLOR1]; s.fogColor = reg[R_FOGCOLOR]; s.chroma = reg[R_CHROMAKEY];
        s.za = reg[R_ZACOLOR]; s.stipple = reg[R_STIPPLE];
        s.clipL = int((reg[R_CLIPLR] >> 16) & 0x3FF); s.clipR = int(reg[R_CLIPLR] & 0x3FF);
        s.clipT = int((reg[R_CLIPTB] >> 16) & 0x3FF); s.clipB = int(reg[R_CLIPTB] & 0x3FF);
        s.fb = fb.data(); s.fbBytes = fbBytes; s.rowPixels = rowPixels();
        int buf = int((s.fbz >> 14) & 3);
        s.target = buf == 0 ? front : back;
        s.colOff = buf > 1 ? ~0u : bufferOffset(s.target);
        s.auxOff = auxOffset();
        uint32_t size = bufferSize();
        s.safeRows = s.rowPixels && size ? int(size / (s.rowPixels * 2)) : 0;
        s.yOrigin = yOrigin();
        memcpy(s.fogBlend, fogBlend, 64); memcpy(s.fogDelta, fogDelta, 64);
        s.sendConfig = ((tmu[0].init1 >> 18) & 1) != 0;
        s.config = 0x11 | (opt.tmus > 1 ? 0xC0 : 0);        // revision 1, speed grade 2; the second unit the same revision
        const bool off = (reg[R_INIT3] & (1u << 6)) != 0;   // texture mapping disabled
        for (int t = 0; t < 2; t++) {
            TexState& x = s.tex[t];
            x.ram = t < opt.tmus && !off ? tex[t].data() : nullptr;
            const TmuRegs& r = tmu[t];
            x.mode = r.mode;
            x.mask = tmuBytes - 1;
            textureLayout(x, r);
            x.lodMin = int(std::min<uint32_t>(r.lod & 63, 32)) << 6;
            x.lodMax = int(std::min<uint32_t>((r.lod >> 6) & 63, 32)) << 6;
            x.lodBias = int(signExtend((r.lod >> 12) & 63, 6)) * 64;
            x.detailMax = int(r.detail & 0xFF);
            x.detailBias = int(signExtend((r.detail >> 8) & 63, 6)) * 256;
            x.detailScale = int((r.detail >> 14) & 7);
        }
        if (off) s.sendConfig = false;
        finishState(s);
        for (int t = 0; t < 2; t++) {
            TexState& x = s.tex[t];
            statePal[t] = -1;
            // (the literal pipeline samples every unit, needed or not)
            if (!(t ? s.useT1 : s.useT0) && !(reference && x.ram)) continue;
            const TmuRegs& r = tmu[t];
            int f = (r.mode >> 8) & 15, kind = -1;
            if (f == 1 || f == 9) kind = (r.mode & TM_NCC1 ? 3 : 2) + (f == 9 ? 4 : 0);
            else if (f == 5 || f == 14) kind = f == 14 ? 4 : 0;
            else if (f == 6) kind = 1;
            x.lo = &texLo[f]; x.hi = &texHi[f];
            if (kind >= 0) {
                statePal[t] = paletteFor(t, kind);
                x.lo = &palettes[size_t(statePal[t])].t;
            }
            x.pages = 0;
            int a = x.level[std::min(x.lodMin, x.lodMax) >> 8], b = x.level[x.lodMax >> 8];
            for (int i = std::min(a, b); i <= std::max(a, b); i++) {
                uint32_t n = (uint32_t(x.smax[i] + 1) * uint32_t(x.tmax[i] + 1)) << (x.wide ? 1 : 0);
                for (uint32_t p = x.base[i] >> 16; p <= (x.base[i] + n - 1) >> 16; p++) x.pages |= 1ull << (p & ((tmuBytes >> 16) - 1));
            }
        }
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++)
            s.fill[y][x] = ditherPixel(s.fbz, x, y, int((s.c1 >> 16) & 0xFF), int((s.c1 >> 8) & 0xFF), int(s.c1 & 0xFF));
    }

    // ================================================ frame buffer layout

    uint32_t rowPixels() const { return ((reg[R_INIT1] >> 4) & 15) * 64; }
    uint32_t bufferSize() const { return ((reg[R_INIT2] >> 11) & 0x1FF) * 4096; }
    bool triple() const { return (reg[R_INIT2] >> 4) & 1; }
    uint32_t bufferOffset(int i) const { return uint32_t(i) * bufferSize(); }
    uint32_t auxOffset() const { return triple() ? ~0u : 2 * bufferSize(); }
    int yOrigin() const { return int(reg[R_INIT3] >> 22); }

    // ================================================ commands

    void subpixelAdjust() {
        int dx = 8 - (vx[0] & 15), dy = 8 - (vy[0] & 15);
        for (int k = 0; k < 5; k++) start[k] += uint32_t((int64_t(int32_t(ddx[k])) * dx + int64_t(int32_t(ddy[k])) * dy) >> 4);
        w = signExtend(w + ((dwdx * dx + dwdy * dy) >> 4), 50);
        for (int t = 0; t < opt.tmus; t++) {
            Tmu& m = tmu[t].it;
            m.s = signExtend(m.s + ((m.dsdx * dx + m.dsdy * dy) >> 4), 50);
            m.t = signExtend(m.t + ((m.dtdx * dx + m.dtdy * dy) >> 4), 50);
            m.w = signExtend(m.w + ((m.dwdx * dx + m.dwdy * dy) >> 4), 50);
        }
    }

    void triangle() {
        if (reg[R_COLORPATH] & CP_ADJUST) subpixelAdjust();
        int y0 = (std::min({ vy[0], vy[1], vy[2] }) + 7) >> 4, y1 = (std::max({ vy[0], vy[1], vy[2] }) + 7) >> 4;
        if (y0 >= y1) return;
        if (stateDirty) snapshot();
        const State& s = states[size_t(cur)].s;
        Cmd& c = nextCmd();
        c.kind = Cmd::TRIANGLE;
        c.st = &s;
        int right = 0;
        for (int i = 0; i < 3; i++) { c.x[i] = vx[i]; c.y[i] = vy[i]; right = std::max(right, (vx[i] + 7) >> 4); }
        c.y0 = y0; c.y1 = y1;
        memcpy(c.c, start, sizeof start); memcpy(c.cdx, ddx, sizeof ddx); memcpy(c.cdy, ddy, sizeof ddy);
        c.w = w; c.wdx = dwdx; c.wdy = dwdy;
        for (int t = 0; t < 2; t++) {
            if (!(t ? s.useT1 : s.useT0) && !reference) continue;
            const Tmu& m = tmu[t].it;
            c.tmu[t] = m;
            double a = double(m.dsdx), b = double(m.dtdx), d = double(m.dsdy), e = double(m.dtdy);
            c.lodBase[t] = (log2fix(std::max(a * a + b * b, d * d + e * e)) - (64 << 8)) / 2;
        }
        // The rows of memory this can reach
        int top = std::max(y0, 0), bottom = std::min(y1, 1024);
        if (s.fbz & FBZ_CLIP) { top = std::max(top, s.clipT); bottom = std::min(bottom, s.clipB); right = std::min(right, s.clipR); }
        if (s.fbz & FBZ_YORIGIN) bottom = s.yOrigin - top + 1;
        push(bottom, std::min(right, 1024));
    }

    void fastfill() {
        if (stateDirty) snapshot();
        const State& s = states[size_t(cur)].s;
        Cmd& c = nextCmd();
        c.kind = Cmd::FILL;
        c.st = &s;
        c.y0 = 0; c.y1 = 1024;
        push(s.fbz & FBZ_YORIGIN ? s.yOrigin - s.clipT + 1 : s.clipB, s.clipR);
    }

    Stats total() {
        waitIdle();
        Stats t = counters;
        t.add(own->stats);
        for (auto& w : workers) t.add(w->scratch.stats);
        return t;
    }
    void clearCounters() {
        waitIdle();
        counters = Stats();
        own->stats = Stats();
        for (auto& w : workers) w->scratch.stats = Stats();
    }

    // ================================================ swaps, retrace and the FIFO

    void doSwap() {
        front = (front + 1) % (triple() ? 3 : 2);
        back = (front + 1) % (triple() ? 3 : 2);
        if (swapsPending) swapsPending--;
        swapWaiting = false;
        vblanks = 0;
        swaps++;
        stateDirty = true;
        wake();
    }

    void vsync() {
        if (vblankDebt) { vblankDebt--; return; }
        if (vblanks < 1000) vblanks++;
        if (swapWaiting && vblanks > swapInterval) { doSwap(); drain(); }
    }

    void advance() {
        double t = now();
        if (t < nextVsync - 2 * framePeriod) nextVsync = t + framePeriod;       // the clock went back
        if (t - nextVsync > 1) {                                                 // or a long pause
            for (int i = 0; i < 4; i++) vsync();
            nextVsync = t + framePeriod;
            return;
        }
        while (t >= nextVsync) { nextVsync += framePeriod; vsync(); }
    }

    // The beam: true in the sync pulse, otherwise line counts from its end.
    bool inSync(int& line) {
        const double t = now();
        double since = t - (nextVsync - framePeriod);
        int l = int(since / lineTime);
        line = std::max(0, std::min(l - syncLines, frameLines - syncLines - 1));
        return l < syncLines;
    }

    bool busy() const { return swapWaiting || fifoHead < fifo.size(); }

    // Runs what the FIFO holds, up to the next swap that has to wait.
    void drain() {
        while (!swapWaiting && fifoHead < fifo.size()) {
            FifoEntry e = fifo[fifoHead++];
            execute(e.addr, e.data, e.bytes);
        }
        if (fifoHead >= fifo.size()) { fifo.clear(); fifoHead = 0; }
        else if (fifoHead > 65536) { fifo.erase(fifo.begin(), fifo.begin() + ptrdiff_t(fifoHead)); fifoHead = 0; }
    }

    // The CPU can't go on until the waiting swap is done: do it now, count the
    // retraces it needed as gone, and note how long the CPU should have waited.
    void forceSwap() {
        if (!swapWaiting) return;
        uint32_t need = swapInterval + 1 > vblanks ? swapInterval + 1 - vblanks : 1;
        const double t = now();
        double wait = std::max(0.0, nextVsync - t) + (need - 1 + vblankDebt) * framePeriod;
        if (owner.hold) {
            owner.hold(wait + 1e-7);
            const uint32_t before = swaps;
            advance();
            if (swaps != before) return;
        } else stall += wait;
        vblankDebt += need;
        doSwap();
        drain();
    }

    size_t fifoRoom() const {
        if (!(reg[R_INIT0] & (1u << 13))) return 64;
        size_t hwm = ((reg[R_INIT0] >> 14) & 0x7FF) << 5;
        return hwm < 0xFF00 ? 0xFFFF - hwm : 64;
    }

    void queue(uint32_t addr, uint32_t data, uint32_t bytes) {
        while (swapWaiting && fifo.size() - fifoHead >= fifoRoom()) forceSwap();
        if (!swapWaiting) { execute(addr, data, bytes); return; }
        fifo.push_back({ addr, data, bytes });
    }

    uint32_t status() {
        advance();
        wake();
        int line;
        uint32_t used = uint32_t(fifo.size() - fifoHead);
        bool mem = (reg[R_INIT0] & (1u << 13)) != 0;
        uint32_t v = mem ? 63 : 63 - std::min<uint32_t>(used, 63);
        if (!inSync(line)) v |= 1u << 6;
        if (busy()) v |= 7u << 7;
        v |= uint32_t(front) << 10;
        v |= (mem ? 0xFFFF - std::min<uint32_t>(used, 0xFFFF) : 0xFFFFu) << 12;
        v |= std::min<uint32_t>(swapsPending, 7) << 28;
        return v;
    }

    // ================================================ RAMDAC

    double pllHz(const uint8_t* p) const { return 14318180.0 * ((p[0] & 0x7F) + 2) / (((p[1] & 31) + 2) << ((p[1] >> 5) & 3)); }

    double videoClock() const {
        if (opt.dac == Options::ICS5342) {
            int n = pll[14][0] & 0x20 ? pll[14][0] & 7 : 0;
            return pllHz(pll[n]);
        }
        uint8_t p[2] = { dacIndex[0x4C], uint8_t((dacIndex[0x4D] & 31) | ((dacIndex[0x4D] >> 1) & 0x60)) };
        return pllHz(p);
    }

    void dacWrite(int a, uint8_t v) {
        if (opt.dac == Options::ATT20C409) a &= 3;          // no clock registers of its own there
        if (a != 2) dacBackdoor = 0;
        if (opt.dac == Options::ATT20C409 && (dacCmd & 1) && (a == 0 || a == 2)) {      // indexed registers
            if (a == 0) { dacWr = v; return; }
            if (dacWr == 0) dacMask = v;
            else if (dacWr == 1) dacCmd = v;
            else if (dacWr != 2 && dacWr != 3) dacIndex[dacWr] = v;
            retime();
            return;
        }
        switch (a) {
        case 0: dacWr = v; dacComp = 0; break;
        case 1: dacPal[dacComp][dacWr] = v; if (++dacComp == 3) { dacComp = 0; dacWr++; } break;
        case 2: if (dacBackdoor >= 4) dacCmd = v; else dacMask = v; dacBackdoor = 0; break;
        case 3: dacRd = v; dacComp = 0; break;
        case 4: pllWr = v & 15; pllHalf = 0; break;
        case 5:
            pll[pllWr][pllHalf] = v;
            // The control register is a single byte.
            if (pllHalf || pllWr == 14) { pllWr = (pllWr + 1) & 15; pllHalf = 0; } else pllHalf = 1;
            retime();
            break;
        case 6: dacCmd = v; break;
        case 7: pllRd = v & 15; pllHalf = 0; break;
        }
    }

    uint8_t dacRead(int a) {
        if (opt.dac == Options::ATT20C409) a &= 3;
        int door = dacBackdoor;
        dacBackdoor = 0;
        if (opt.dac == Options::ATT20C409 && (dacCmd & 1) && (a == 0 || a == 2)) {
            if (a == 0) return dacWr;
            switch (dacWr) {
            case 0: return dacMask;
            case 1: return dacCmd;
            case 2: return 0x84;            // AT&T
            case 3: return 0x09;            // 20C409
            default: return dacIndex[dacWr];
            }
        }
        switch (a) {
        case 0: return dacWr;
        case 1: { uint8_t v = dacPal[dacComp][dacRd]; if (++dacComp == 3) { dacComp = 0; dacRd++; } return v; }
        case 2:                             // four reads of the mask open the command register
            if (door >= 4) return dacCmd;
            dacBackdoor = uint8_t(door + 1);
            return dacMask;
        case 3: return dacRd;
        case 4: return pllWr;
        case 5: {
            uint8_t v = pll[pllRd][pllHalf];
            if (pllHalf || pllRd == 14) { pllRd = (pllRd + 1) & 15; pllHalf = 0; } else pllHalf = 1;
            return v;
        }
        case 6: return dacCmd;
        default: return pllRd;
        }
    }

    // ================================================ video

    void retime() {
        uint32_t hs = reg[R_HSYNC], vs = reg[R_VSYNC];
        int ht = int((hs & 0xFF) + ((hs >> 16) & 0x3FF)), vt = int((vs & 0xFFF) + ((vs >> 16) & 0xFFF));
        now();
        double period = 1 / 60.0;
        int lines = 525, sync = 2;
        if (ht > 64 && vt > 64) {
            double hz = videoClock();
            if (((reg[R_INIT1] >> 20) & 3) == 1) hz /= 2;
            double p = double(ht) * vt / hz;
            if (p > 1 / 200.0 && p < 1 / 30.0) { period = p; }
            lines = vt; sync = std::max(1, int(vs & 0xFFF));
        }
        if (period == framePeriod && lines == frameLines && sync == syncLines) return;
        framePeriod = period; frameLines = lines; syncLines = std::min(sync, lines - 1);
        lineTime = period / lines;
        nextVsync = now() + period;
    }

    void screenSize(int& w, int& h) const {
        w = int(reg[R_DIMENSIONS] & 0x3FF) + 1;
        h = int((reg[R_DIMENSIONS] >> 16) & 0x3FF);
        if (w < 16 || h < 16) { w = 640; h = 480; }
    }

    void render(uint32_t* out, int& w, int& h) {
        advance();
        screenSize(w, h);
        // Blanked, or the video unit held in reset
        if (reg[R_INIT1] & ((1u << 12) | (1u << 8))) { std::fill(out, out + size_t(w) * size_t(h), 0xFF000000u); return; }
        if (gammaDirty) {
            gammaDirty = false;
            auto at = [&](int v, int sh) {
                int i = v >> 3, f = v & 7;
                uint32_t a = (clut[i] >> sh) & 0xFF, b = (clut[i + 1] >> sh) & 0xFF;
                // Some software leaves the last entry as 0 where it means 255.
                if (i == 31 && !(clut[32] & 0xFFFFFF) && (clut[31] & 0xFFFFFF)) b = 255;
                return ((a * uint32_t(8 - f) + b * uint32_t(f)) >> 3) << sh;
            };
            for (int i = 0; i < 32; i++) { gammaR[i] = 0xFF000000u | at((i << 3) | (i >> 2), 16); gammaB[i] = at((i << 3) | (i >> 2), 0); }
            for (int i = 0; i < 64; i++) gammaG[i] = at((i << 2) | (i >> 4), 8);
        }
        waitFor(bufLast[front]);
        const uint32_t row = rowPixels(), n = std::min<uint32_t>(uint32_t(w), row);
        for (int y = 0; y < h; y++, out += w) {
            uint64_t at = bufferOffset(front) + uint64_t(y) * row * 2;
            if (at + n * 2 > fbBytes) { std::fill(out, out + w, 0xFF000000u); continue; }
            const uint16_t* p = fb.data() + at / 2;
            for (uint32_t x = 0; x < n; x++) out[x] = gammaR[p[x] >> 11] | gammaG[(p[x] >> 5) & 63] | gammaB[p[x] & 31];
            std::fill(out + n, out + w, 0xFF000000u);
        }
    }

    // ================================================ linear frame buffer

    uint16_t* pixelAt(uint32_t base, int x, int row) {
        if (base == ~0u || row < 0) return nullptr;
        uint64_t at = uint64_t(base) + uint64_t(row) * rowPixels() * 2 + uint64_t(x) * 2;
        return at + 2 <= fbBytes ? fb.data() + at / 2 : nullptr;
    }

    uint32_t lfbRead(uint32_t addr) {
        const uint32_t m = reg[R_LFBMODE];
        int x = int((addr >> 1) & 0x3FE), y = int((addr >> 11) & 0x3FF);
        if (m & (1u << 13)) y = yOrigin() - y;
        int b = int((m >> 6) & 3);
        uint32_t base = b == 0 ? bufferOffset(front) : b == 1 ? bufferOffset(back) : b == 2 ? auxOffset() : ~0u;
        waitIdle();
        uint32_t v = 0;
        for (int i = 0; i < 2; i++) { const uint16_t* p = pixelAt(base, x + i, y); v |= uint32_t(p ? *p : 0xFFFF) << (16 * i); }
        if (m & (1u << 15)) v = (v << 16) | (v >> 16);
        if (m & (1u << 16)) v = swapBytes(v);
        return v;
    }

    // bytes: 1 the low half, 2 the high half, 3 both
    void lfbWrite(uint32_t addr, uint32_t v, uint32_t bytes) {
        const uint32_t m = reg[R_LFBMODE];
        if (m & (1u << 12)) { v = swapBytes(v); bytes = ((bytes & 1) << 1) | (bytes >> 1); }
        if (m & (1u << 11)) { v = (v << 16) | (v >> 16); bytes = ((bytes & 1) << 1) | (bytes >> 1); }
        const int fmt = int(m & 15), order = int((m >> 9) & 3);
        const bool bgr = order & 1, last = (order & 2) != 0;    // which end red is, and where alpha or the spare bit goes
        struct { int c[4]; int z; bool rgb, alpha, depth; } px[2] = {};
        const uint32_t za = reg[R_ZACOLOR];
        for (auto& p : px) { p.c[3] = int(za >> 24); p.z = int(za & 0xFFFF); }
        auto x5 = [](uint32_t q) { q &= 31; return int((q << 3) | (q >> 2)); };
        auto x6 = [](uint32_t q) { q &= 63; return int((q << 2) | (q >> 4)); };
        auto pixel16 = [&](int i, uint32_t q, int f) {
            auto& p = px[i];
            p.rgb = true;
            int sh = f && last ? 1 : 0;         // 555 with its spare bit at the bottom
            q >>= sh;
            p.c[0] = x5(q >> (f ? 10 : 11)); p.c[1] = f ? x5(q >> 5) : x6(q >> 5); p.c[2] = x5(q);
            if (bgr) std::swap(p.c[0], p.c[2]);
        };
        bool two = false;
        switch (fmt) {
        case 0: case 1: case 2: case 12: case 13: case 14: {
            int f = fmt & 3;
            two = fmt < 3;
            for (int i = 0; i < (two ? 2 : 1); i++) {
                uint32_t q = (v >> (16 * i)) & 0xFFFF;
                pixel16(i, q, f);
                if (f == 2) { px[i].alpha = true; px[i].c[3] = (last ? q & 1 : q >> 15) ? 255 : 0; }
            }
            if (!two) { px[0].depth = true; px[0].z = int(v >> 16); }
            break;
        }
        case 4: case 5: {
            uint32_t q = last ? (v >> 8) | (v << 24) : v;
            auto& p = px[0];
            p.rgb = true;
            p.c[0] = int((q >> 16) & 0xFF); p.c[1] = int((q >> 8) & 0xFF); p.c[2] = int(q & 0xFF);
            if (bgr) std::swap(p.c[0], p.c[2]);
            if (fmt == 5) { p.alpha = true; p.c[3] = int(q >> 24); }
            break;
        }
        case 15:
            two = true;
            for (int i = 0; i < 2; i++) { px[i].depth = true; px[i].z = int((v >> (16 * i)) & 0xFFFF); }
            break;
        default: return;
        }
        if (two) for (int i = 0; i < 2; i++) if (!(bytes & (1u << i))) px[i].rgb = px[i].alpha = px[i].depth = false;
        if (!two && fmt >= 12) {
            if (!(bytes & 1)) px[0].rgb = px[0].alpha = false;
            if (!(bytes & 2)) px[0].depth = false;
        }
        int x = int(two ? (addr >> 1) & 0x3FE : (addr >> 2) & 0x3FF), y = int((addr >> (two ? 11 : 12)) & 0x3FF);
        int b = int((m >> 4) & 3);
        if (b > 1 && fmt != 15) return;
        const uint32_t base = bufferOffset(b == 1 ? back : front);
        const uint32_t fbz = reg[R_FBZMODE];
        const bool pipe = (m & (1u << 8)) != 0;
        if ((pipe ? (fbz & FBZ_YORIGIN) != 0 : (m & (1u << 13)) != 0)) y = yOrigin() - y;
        if (pipe && stateDirty) snapshot();
        waitIdle();
        for (int i = 0; i < (two ? 2 : 1); i++) {
            const auto& p = px[i];
            if (!p.rgb && !p.alpha && !p.depth) continue;
            uint16_t nothing = 0xFFFF;
            uint16_t* col = pixelAt(base, x + i, y);
            uint16_t* aux = pixelAt(auxOffset(), x + i, y);
            if (!pipe) {
                if (p.rgb && col) *col = ditherPixel(fbz, x + i, y, p.c[0], p.c[1], p.c[2]);
                if (aux) {
                    if (fbz & FBZ_ALPHAPLANES) { if (p.alpha) *aux = uint16_t(p.c[3]); }
                    else if (p.depth) *aux = uint16_t(p.z);
                }
                counters.out++;
                continue;
            }
            // Through the pixel pipeline, from after the colour combine unit
            if (!col) col = &nothing;
            uint16_t nothingZ = 0xFFFF;
            if (!aux) aux = &nothingZ;
            const State& s = states[size_t(cur)].s;
            counters.in++;
            if (fbz & FBZ_CLIP) {
                int cy = fbz & FBZ_YORIGIN ? yOrigin() - y : y;
                if (x + i < s.clipL || x + i >= s.clipR || cy < s.clipT || cy >= s.clipB) { counters.in--; continue; }
            }
            if (fbz & FBZ_STIPPLE) {
                uint32_t st = reg[R_STIPPLE];
                if (!(fbz & FBZ_STIPPAT)) reg[R_STIPPLE] = (st << 1) | (st >> 31);
                if (stippleOff(s, x + i, y, st)) continue;
            }
            if (!depthPass(s, p.z, *aux)) { counters.zFail++; continue; }
            if (!chromaPass(s, p.c[0], p.c[1], p.c[2])) { counters.chromaFail++; continue; }
            if ((fbz & FBZ_ALPHAMASK) && !(p.c[3] & 1)) { counters.aFail++; continue; }
            int fw = m & (1u << 14) ? int(za & 0xFFFF) : p.z;
            // (finishPixel indexes by column; these pointers are the pixel itself)
            finishPixel(s, Px{ p.c[0], p.c[1], p.c[2], p.c[3], p.z, fw, p.z >> 8, p.c[3] }, x + i, y, col - (x + i), aux - (x + i), counters);
        }
    }

    // ================================================ texture downloads

    void textureWrite(uint32_t addr, uint32_t v) {
        int t = int((addr >> 21) & 3);
        if (t >= opt.tmus) return;
        const TmuRegs& r = tmu[t];
        uint32_t lod = (addr >> 17) & 15, row = (addr >> 9) & 0xFF;
        if (lod > 8) return;
        if (r.lod & (1u << 25)) v = swapBytes(v);
        if (r.lod & (1u << 26)) v = (v << 16) | (v >> 16);
        TexState& l = layout[t];
        if (layoutDirty[t]) { textureLayout(l, r); layoutDirty[t] = false; }
        // 8-bit textures come four texels to a word where the first unit is set
        // for sequential downloads, and otherwise with every second word unused.
        uint32_t col = l.wide ? (addr >> 1) & 0xFE : tmu[0].mode & TM_SEQ8 ? addr & 0xFC : (addr >> 1) & 0xFC;
        uint32_t off = row * uint32_t(l.smax[lod] + 1) + col;
        uint32_t at = (l.base[lod] + ((l.wide ? off * 2 : off) & ~3u)) & (tmuBytes - 1);
        uint64_t need = pageLast[t][at >> 16];
        const StateSlot& c = states[size_t(cur)];
        if ((t ? c.s.useT1 : c.s.useT0) && (c.s.tex[t].pages >> (at >> 16)) & 1) need = std::max(need, c.last);
        waitFor(need);
        memcpy(tex[t].data() + at, &v, 4);
    }

    // ================================================ registers

    void setMode(int r, uint32_t v) { if (reg[r] != v) { reg[r] = v; stateDirty = true; } }

    void iterator(int group, int k, uint32_t v, bool isFloat, uint32_t chips) {
        // k: R, G, B, Z, A, S, T, W; group: start, d/dx, d/dy
        if (k < 5) {
            if (!(chips & 1)) return;
            static const int where[5] = { 0, 1, 2, 4, 3 };
            uint32_t* p = group == 0 ? start : group == 1 ? ddx : ddy;
            uint32_t q = isFloat ? uint32_t(uint64_t(floatToFixed(v, 12))) : v;
            if (k != 3) q = uint32_t(int32_t(q << 8) >> 8);
            p[where[k]] = q;
            return;
        }
        int64_t q = isFloat ? floatToFixed(v, 32) : k == 7 ? int64_t(int32_t(v)) * 4 : int64_t(int32_t(v)) * 16384;
        q = signExtend(q, group ? 43 : 50);
        if (k == 7 && (chips & 1)) (group == 0 ? w : group == 1 ? dwdx : dwdy) = q;
        for (int t = 0; t < 2; t++) {
            if (!(chips & (2u << t))) continue;
            Tmu& m = tmu[t].it;
            if (k == 5) (group == 0 ? m.s : group == 1 ? m.dsdx : m.dsdy) = q;
            else if (k == 6) (group == 0 ? m.t : group == 1 ? m.dtdx : m.dtdy) = q;
            else (group == 0 ? m.w : group == 1 ? m.dwdx : m.dwdy) = q;
        }
    }

    void nccWrite(int t, int i, uint32_t v) {
        TmuRegs& r = tmu[t];
        if ((v & 0x80000000u) && i >= 4 && i < 12) {        // the palette shares the first table's I and Q
            uint32_t& p = r.palette[((v >> 23) & 0xFE) | (i & 1)];
            if (p == (v & 0xFFFFFF)) return;
            p = v & 0xFFFFFF;
            palSlot[t][0] = palSlot[t][1] = palSlot[t][4] = -1;
        } else {
            if (r.ncc[i] == v) return;
            r.ncc[i] = v;
            palSlot[t][2 + i / 12] = palSlot[t][6 + i / 12] = -1;
        }
        stateDirty = true;
    }

    void vertex(int i, int16_t v) { if (i & 1) vy[i >> 1] = v; else vx[i >> 1] = v; }

    static int remapped(int r) {            // the alternate map groups each iterator with its slopes
        if (r >= R_START && r < R_START + 24) return R_START + (r - R_START) / 3 + 8 * ((r - R_START) % 3);
        if (r >= R_FSTART && r < R_FSTART + 24) return R_FSTART + (r - R_FSTART) / 3 + 8 * ((r - R_FSTART) % 3);
        return r;
    }

    static bool immediate(int r) { return r >= R_INIT4 && r <= R_FILTER; }      // bypass the FIFO

    void registerWrite(uint32_t addr, uint32_t v) {
        uint32_t chips = (addr >> 10) & 15;
        if (!chips) chips = 15;
        chips &= opt.tmus > 1 ? 7 : 3;
        int r = int((addr >> 2) & 0xFF);
        if ((addr & 0x200000) && (reg[R_INIT3] & 1)) r = remapped(r);
        if (r >= R_START && r < R_START + 24) { iterator((r - R_START) >> 3, (r - R_START) & 7, v, false, chips); return; }
        if (r >= R_FSTART && r < R_FSTART + 24) { iterator((r - R_FSTART) >> 3, (r - R_FSTART) & 7, v, true, chips); return; }
        if (r >= R_TEXMODE) {
            for (int t = 0; t < opt.tmus; t++) if (chips & (2u << t)) tmuWrite(t, r, v);
            return;
        }
        if (!(chips & 1)) return;
        if (r >= R_VAX && r <= R_VCY) { vertex(r - R_VAX, int16_t(v)); return; }
        if (r >= R_FVAX && r <= R_FVCY) { vertex(r - R_FVAX, int16_t(floatToFixed(v, 4))); return; }
        if (r >= R_FOGTABLE && r <= R_FOGEND) {
            int i = (r - R_FOGTABLE) * 2;
            uint8_t n[4] = { uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24) };
            if (fogDelta[i] == n[0] && fogBlend[i] == n[1] && fogDelta[i + 1] == n[2] && fogBlend[i + 1] == n[3]) return;
            fogDelta[i] = n[0]; fogBlend[i] = n[1]; fogDelta[i + 1] = n[2]; fogBlend[i + 1] = n[3];
            stateDirty = true;
            return;
        }
        switch (r) {
        case R_TRIANGLE: case R_FTRIANGLE: triangle(); break;
        case R_FASTFILL: fastfill(); break;
        case R_NOP: if (v & 1) clearCounters(); break;
        case R_SWAP:
            if (v & 1) { swapWaiting = true; swapInterval = (v >> 1) & 0xFF; } else doSwap();
            break;
        case R_COLORPATH: setMode(r, v & 0x0FFFFFFF); break;
        case R_FOGMODE: setMode(r, v & 0x3F); break;
        case R_FBZMODE: setMode(r, v & 0x1FFFFF); break;
        case R_LFBMODE: reg[r] = v & 0x1FFFF; break;
        case R_CLIPLR: case R_CLIPTB: setMode(r, v & 0x03FF03FF); break;
        case R_FOGCOLOR: case R_CHROMAKEY: setMode(r, v & 0xFFFFFF); break;
        case R_ALPHAMODE: case R_ZACOLOR: case R_STIPPLE: case R_COLOR0: case R_COLOR1: setMode(r, v); break;
        default: if (immediate(r)) initWrite(r, v); break;
        }
    }

    void tmuWrite(int t, int r, uint32_t v) {
        TmuRegs& m = tmu[t];
        uint32_t* p;
        if (r >= R_NCC && r <= R_NCCEND) { nccWrite(t, r - R_NCC, v); return; }
        switch (r) {
        case R_TEXMODE: p = &m.mode; break;
        case R_TLOD: p = &m.lod; break;
        case R_TDETAIL: p = &m.detail; break;
        case R_TINIT0: p = &m.init0; break;
        case R_TINIT1: p = &m.init1; break;
        default:
            if (r < R_TEXBASE || r > R_TEXBASE38) return;
            p = &m.base[r - R_TEXBASE];
            break;
        }
        if (*p != v) { *p = v; stateDirty = layoutDirty[t] = true; }
    }

    void initWrite(int r, uint32_t v) {
        switch (r) {
        case R_INIT0: case R_INIT1: case R_INIT2: case R_INIT3: case R_INIT4: {
            if (!(initEnable & 1)) return;
            waitIdle();
            uint32_t old = reg[r];
            if (r == R_INIT3) v = (v & ~INIT3_STRAPS) | INIT3_BOARD;
            if (r == R_INIT1) v &= ~4u;             // no second board for scanline interleaving
            reg[r] = v;
            stateDirty = true;
            if (r == R_INIT0 && (v & 6)) {          // graphics or FIFO reset: whatever waited is lost
                fifo.clear(); fifoHead = 0;
                swapWaiting = false; swapsPending = 0; vblankDebt = 0;
            }
            if (r == R_INIT2 && ((v ^ old) & 0x10) && front == 2) { front = 0; back = 1; }
            if (r == R_INIT1) retime();
            break;
        }
        case R_BACKPORCH: case R_DIMENSIONS: case R_HSYNC: case R_VSYNC: case R_FILTER: reg[r] = v; retime(); break;
        case R_CLUT:
            if (!(reg[R_INIT1] & (1u << 8)) && (v >> 24) <= 32) { clut[v >> 24] = v & 0xFFFFFF; gammaDirty = true; }
            break;
        case R_DAC:
            if (v & 0x800) dacResult = dacRead(int((v >> 8) & 7));
            else dacWrite(int((v >> 8) & 7), uint8_t(v));
            break;
        }
    }

    uint32_t registerRead(uint32_t addr) {
        int r = int((addr >> 2) & 0xFF);
        switch (r) {
        case R_STATUS: return status();
        case R_VRETRACE: { advance(); int l; return inSync(l) ? 0 : uint32_t(l); }
        case R_COLORPATH: case R_FOGMODE: case R_ALPHAMODE: case R_FBZMODE: case R_LFBMODE: case R_CLIPLR: case R_CLIPTB:
        case R_STIPPLE: case R_COLOR0: case R_COLOR1:
        case R_BACKPORCH: case R_DIMENSIONS: case R_INIT0: case R_INIT1: case R_INIT4:
            advance();
            return reg[r];
        case R_INIT2: return initEnable & 4 ? dacResult : reg[r];
        case R_INIT3: return initEnable & 4 ? 0 : reg[r];       // remapped: the video checksum
        default: break;
        }
        if (r >= R_PIXELSIN && r <= R_PIXELSOUT) {
            Stats t = total();
            const uint64_t v[5] = { t.in, t.chromaFail, t.zFail, t.aFail, t.out };
            return uint32_t(v[r - R_PIXELSIN] & 0xFFFFFF);
        }
        return 0;
    }

    void execute(uint32_t addr, uint32_t data, uint32_t bytes) {
        if (addr < 0x400000) registerWrite(addr, data);
        else if (addr < 0x800000) lfbWrite(addr & 0x3FFFFF, data, bytes);
        else textureWrite(addr & 0x7FFFFF, data);
    }

    void write(uint32_t addr, uint32_t data, uint32_t bytes) {
        addr &= 0xFFFFFC;
        if (addr < 0x400000) {
            // Big-endian CPUs can have register writes turned round.
            if ((addr & 0x100000) && (reg[R_INIT0] & 8)) data = swapBytes(data);
            int r = int((addr >> 2) & 0xFF);
            if (immediate(r)) { registerWrite(addr, data); return; }
            if (r == R_SWAP && (!(addr & 0x3C00) || (addr & 0x400))) { advance(); swapsPending++; }
        }
        if (swapWaiting) advance();
        if (swapWaiting) queue(addr, data, bytes);
        else execute(addr, data, bytes);
    }

    uint32_t read(uint32_t addr) {
        addr &= 0xFFFFFC;
        if (addr < 0x400000) return registerRead(addr);
        if (addr >= 0x800000) return 0xFFFFFFFFu;       // texture memory is write-only
        if (swapWaiting) { advance(); while (swapWaiting) forceSwap(); }
        return lfbRead(addr & 0x3FFFFF);
    }

    // ================================================ PCI, reset, state

    uint8_t cfgMask(int r) const { return r == 0x13 ? 0xFF : r == 0x04 ? 0x02 : r == 0x0C || r == 0x0D || r == 0x3C ? 0xFF : 0; }

    void reset(bool power) {
        waitIdle();
        memset(cfg, 0, sizeof cfg);
        cfg[0x00] = 0x1A; cfg[0x01] = 0x12; cfg[0x02] = 0x01;           // 121A:0001
        cfg[0x08] = 0x02;                                               // revision 2: the 0.5 micron chips
        cfg[0x0B] = 0x04;                                               // a multimedia video device
        cfg[0x10] = 0x08;                                               // 16 MB of prefetchable memory
        initEnable = 0;
        memset(reg, 0, sizeof reg);
        reg[R_INIT0] = 0x00000410; reg[R_INIT1] = 0x00201102; reg[R_INIT2] = 0x80000040;
        reg[R_INIT3] = 0x001E4000 | INIT3_BOARD; reg[R_INIT4] = 0x00000001;
        memset(start, 0, sizeof start); memset(ddx, 0, sizeof ddx); memset(ddy, 0, sizeof ddy);
        w = dwdx = dwdy = 0;
        memset(vx, 0, sizeof vx); memset(vy, 0, sizeof vy);
        memset(fogBlend, 0, 64); memset(fogDelta, 0, 64);
        memset(tmu, 0, sizeof tmu);
        for (int i = 0; i < 32; i++) clut[i] = uint32_t(i * 8) * 0x010101;
        clut[32] = 0xFFFFFF;
        gammaDirty = true;
        front = 0; back = 1;
        swapWaiting = false; swapInterval = 0; swapsPending = 0; vblanks = 0; vblankDebt = 0; swaps = 0;
        fifo.clear(); fifoHead = 0;
        halfLow[0] = halfLow[1] = 0;
        memset(dacPal, 0, sizeof dacPal);
        dacWr = dacRd = dacComp = dacCmd = dacResult = pllWr = pllRd = pllHalf = dacBackdoor = 0;
        dacMask = 0xFF;
        memset(pll, 0, sizeof pll); memset(dacIndex, 0, sizeof dacIndex);
        // Glide knows the ICS5342 by the power-on multipliers of clocks 1 and 7
        // and of the second graphics clock; the others only have to be sensible.
        static const uint8_t f[8][2] = { { 0x55, 0x49 }, { 0x55, 0x49 }, { 0x43, 0x44 }, { 0x2A, 0x44 }, { 0x66, 0x47 }, { 0x4A, 0x42 }, { 0x4F, 0x45 }, { 0x71, 0x45 } };
        memcpy(pll, f, sizeof f);
        pll[10][0] = 0x79; pll[10][1] = 0x2E; pll[11][0] = 0x79; pll[11][1] = 0x2E;
        for (auto& a : palSlot) for (int& b : a) b = -1;
        clearCounters();
        stateDirty = layoutDirty[0] = layoutDirty[1] = true;
        stall = 0;
        framePeriod = 0; frameLines = 0; syncLines = 0;
        nextVsync = 0; loaded = false;
        retime();
        if (power) {
            std::fill(fb.begin(), fb.end(), uint16_t(0));
            for (auto& t : tex) std::fill(t.begin(), t.end(), uint8_t(0));
        }
    }

    void serialize(StateIO& s) {
        waitIdle();
        uint32_t version = 1, fbSize = fbBytes, texSize = tmuBytes, units = uint32_t(opt.tmus);
        s.v(version); s.v(fbSize); s.v(texSize); s.v(units);
        if (version != 1 || fbSize != fbBytes || texSize != tmuBytes || units != uint32_t(opt.tmus)) { s.ok = false; return; }
        s.arr(cfg); s.v(initEnable); s.arr(reg); s.arr(start); s.arr(ddx); s.arr(ddy);
        s.v(w); s.v(dwdx); s.v(dwdy); s.arr(vx); s.arr(vy); s.arr(fogBlend); s.arr(fogDelta);
        for (auto& t : tmu) {
            s.v(t.mode); s.v(t.lod); s.v(t.detail); s.arr(t.base); s.v(t.init0); s.v(t.init1); s.arr(t.ncc); s.arr(t.palette);
            s.v(t.it);
        }
        s.arr(clut);
        s.v(front); s.v(back); s.v(swapWaiting); s.v(swapInterval); s.v(swapsPending); s.v(vblanks); s.v(vblankDebt); s.v(swaps);
        s.arr(halfLow);
        s.raw(dacPal, sizeof dacPal);
        for (uint8_t* p : { &dacWr, &dacRd, &dacComp, &dacMask, &dacCmd, &dacResult, &pllWr, &pllRd, &pllHalf, &dacBackdoor }) s.v(*p);
        s.raw(pll, sizeof pll); s.arr(dacIndex);
        const double t0 = now();            // (first: it may set nextVsync)
        double ahead = nextVsync - t0;
        s.v(ahead); s.v(framePeriod); s.v(lineTime); s.v(syncLines); s.v(frameLines); s.v(stall);
        Stats t = total();
        s.v(t.in); s.v(t.chromaFail); s.v(t.zFail); s.v(t.aFail); s.v(t.out);
        uint32_t n = uint32_t(fifo.size() - fifoHead);
        s.v(n);
        if (!s.saving) {
            if (!s.ok || n > 0x20000) { s.ok = false; return; }
            fifo.assign(n, FifoEntry()); fifoHead = 0;
        }
        for (uint32_t i = 0; i < n; i++) s.v(fifo[fifoHead + i]);
        s.sparse(reinterpret_cast<uint8_t*>(fb.data()), fbBytes);
        for (int i = 0; i < opt.tmus; i++) s.sparse(tex[i].data(), tmuBytes);
        if (s.saving) return;
        loaded = false;
        clearCounters();
        counters = t;
        // Nothing in a damaged file may lead outside the tables or overflow.
        w = signExtend(w, 50); dwdx = signExtend(dwdx, 43); dwdy = signExtend(dwdy, 43);
        for (auto& m : tmu) {
            for (int64_t* p : { &m.it.s, &m.it.t, &m.it.w }) *p = signExtend(*p, 50);
            for (int64_t* p : { &m.it.dsdx, &m.it.dtdx, &m.it.dwdx, &m.it.dsdy, &m.it.dtdy, &m.it.dwdy }) *p = signExtend(*p, 43);
        }
        front = std::max(0, std::min(front, 2)); back = std::max(0, std::min(back, 2));
        dacComp %= 3; pllWr &= 15; pllRd &= 15; pllHalf &= 1;
        if (!(framePeriod > 0.004 && framePeriod < 0.05) || !(lineTime > 0) || frameLines < 2 || syncLines < 1 || syncLines >= frameLines || !(ahead > -1 && ahead < 1)) {
            framePeriod = 0;
            retime();
        } else { loaded = true; aheadLoaded = ahead; }
        for (auto& a : palSlot) for (int& b : a) b = -1;
        gammaDirty = stateDirty = layoutDirty[0] = layoutDirty[1] = true;
    }
};

// ---------------------------------------------------------------- the outside

Voodoo::Voodoo(const Options& o) : d(new Impl(*this, o)) {}
Voodoo::~Voodoo() = default;
void Voodoo::reset() { d->reset(false); }
void Voodoo::serialize(StateIO& s) { d->serialize(s); }
void Voodoo::setThreads(int n) { d->stopWorkers(); d->startWorkers(n); }
void Voodoo::setReference(bool on) { d->waitIdle(); d->reference = on; }

uint8_t Voodoo::cfgRead(int r) {
    r &= 0xFF;
    if (r >= 0x40 && r < 0x44) return uint8_t(d->initEnable >> (8 * (r & 3)));
    return d->cfg[r];
}

void Voodoo::cfgWrite(int r, uint8_t v) {
    r &= 0xFF;
    if (r >= 0x40 && r < 0x44) {
        int sh = 8 * (r & 3);
        d->initEnable = (d->initEnable & ~(0xFFu << sh)) | (uint32_t(v) << sh);
        return;
    }
    // 44h and 48h (bus snooping) keep what's written; C0h and E0h turn the video clock on and off.
    uint8_t m = r >= 0x44 && r < 0x4C ? 0xFF : d->cfgMask(r);
    d->cfg[r] = uint8_t((d->cfg[r] & ~m) | (v & m));
}

uint32_t Voodoo::cfgRead32(int r) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= uint32_t(cfgRead((r & 0xFC) + i)) << (8 * i);
    return v;
}
void Voodoo::cfgWrite32(int r, uint32_t v) { for (int i = 0; i < 4; i++) cfgWrite((r & 0xFC) + i, uint8_t(v >> (8 * i))); }
uint32_t Voodoo::memBase() { return d->cfg[4] & 2 ? uint32_t(d->cfg[0x13]) << 24 : 0; }

uint32_t Voodoo::read32(uint32_t a) { return d->read(a); }
uint16_t Voodoo::read16(uint32_t a) { return uint16_t(d->read(a) >> (a & 2 ? 16 : 0)); }
void Voodoo::write32(uint32_t a, uint32_t v) { d->write(a, v, 3); }

void Voodoo::write16(uint32_t a, uint16_t v) {
    a &= 0xFFFFFE;
    if (a >= 0x400000 && a < 0x800000) { d->write(a, uint32_t(v) << (a & 2 ? 16 : 0), a & 2 ? 2 : 1); return; }
    // Registers and texture memory take whole words: act on the upper half.
    if (!(a & 2)) { d->halfLow[1] = v; return; }
    d->write(a, (uint32_t(v) << 16) | d->halfLow[1], 3);
}

void Voodoo::write8(uint32_t a, uint8_t v) {
    if (!(a & 1)) { d->halfLow[0] = v; return; }
    write16(a & ~1u, uint16_t((v << 8) | d->halfLow[0]));
}

double Voodoo::takeStall() { double t = d->stall; d->stall = 0; return t; }
bool Voodoo::active() { return (d->reg[R_INIT0] & 1) && (d->reg[R_DIMENSIONS] & 0x3FF); }
void Voodoo::size(int& w, int& h) { d->screenSize(w, h); }
double Voodoo::refreshHz() { return 1 / d->framePeriod; }
double Voodoo::nextRetrace() { d->advance(); return d->nextVsync; }
void Voodoo::render(uint32_t* out, int& w, int& h) { d->render(out, w, h); }
uint32_t Voodoo::swapCount() { return d->swaps; }
