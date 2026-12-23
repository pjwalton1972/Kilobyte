// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Cirrus Logic GD5446: registers, memory, BitBLT engine, display, DDC.
// Register facts are from Cirrus Logic's CL-GD5446 Technical Reference Manual.
#include "cirrus.h"
#include <algorithm>
#include <cmath>

enum : uint8_t {                // GR30, BLT mode
    BM_BACK = 0x01, BM_TO_SYSTEM = 0x02, BM_FROM_SYSTEM = 0x04, BM_TRANSPARENT = 0x08, BM_PATTERN = 0x40, BM_EXPAND = 0x80
};
enum : uint8_t { BX_DWORD = 0x01, BX_INVERT = 0x02, BX_SOLID = 0x04, BX_CLIP_BACKGROUND = 0x08 };       // GR33
enum : uint8_t { BS_BUSY = 0x01, BS_START = 0x02, BS_RESET = 0x04, BS_BUFFERED = 0x10, BS_PAUSE = 0x20, BS_APERTURE2 = 0x40, BS_AUTOSTART = 0x80 };

static inline uint32_t dacColour(const uint8_t* c) {
    auto e = [](uint8_t v) { return uint32_t((v << 2) | (v >> 4)); };
    return 0xFF000000u | (e(c[0]) << 16) | (e(c[1]) << 8) | e(c[2]);
}

Cirrus::Cirrus() : Vga(VRAM, 1600, 1200), tmpA(8192 + 16), tmpB(8192 + 16), tmpMask(8192 + 16), wrapLine(8192 + 16) { reset(); }

void Cirrus::reset() {
    Vga::reset();
    memset(sr, 0, sizeof sr); memset(gx, 0, sizeof gx); memset(xc, 0, sizeof xc);
    sr[0x06] = 0x0F;
    sr[0x0B] = 0x66; sr[0x0C] = 0x5B; sr[0x0D] = 0x45; sr[0x0E] = 0x7E;     // 25.18, 28.32, 41.16, 36.08 MHz
    sr[0x1B] = 0x3B; sr[0x1C] = 0x2F; sr[0x1D] = 0x30; sr[0x1E] = 0x33;
    sr[0x0F] = 0x98;                        // 64-bit memory, two banks: 4 MB
    sr[0x15] = 0x04;                        // scratch: the BIOS's note of 4 MB
    sr[0x17] = 0x20;                        // PCI bus
    sr[0x1F] = 0x2D;                        // MCLK
    gx[0x18] = 0x0F;
    gx[0x0C] = 0xFF;
    xc[0x27] = 0xB8;                        // GD5446
    hiddenDac = hiddenReads = 0;
    memset(extDac, 0, sizeof extDac);
    for (int i = 0; i < 16; i++) extDacUpdate(i);
    cursorX = cursorY = 0;
    memset(latch8, 0, sizeof latch8);
    planeOffsetMask = VRAM / 4 - 1;
    displayMask = 0xFFFF;
    cpuSide = IDLE; queued = false; row = rowPos = rowNeed = 0; laneCount = 0; tailAddr = 0;
    blt = Blt();
    ddc = Ddc{ 1, 1, 1, 0, 0, 0, 0, 0 };
    svgaFrame = videoEnabled = false; lineScale = 1;
    map = Map(); pagesOut = false; slowAccesses = 0;
    updateMap();
    bankChanged = true;
}

void Cirrus::extDacUpdate(int i) { extPalette[i] = dacColour(extDac[i]); }

// ---------------------------------------------------------------- ports

uint8_t Cirrus::in(uint16_t port) {
    bool mono = !(misc & 1);
    if ((port >= 0x3B0 && port <= 0x3BF && !mono && port != 0x3BA) || (port >= 0x3D0 && port <= 0x3DF && mono && port != 0x3DA)) return 0xFF;
    if (port >= 0x3C7 && port <= 0x3C9) hiddenReads = 0;
    switch (port) {
    case 0x3C5: {
        if (seqIndex <= 4) return seq[seqIndex];
        int low = seqIndex & 0x1F;
        if (low == 0x10 || low == 0x11) return sr[low];
        if (seqIndex > 0x1F) return 0xFF;
        if (seqIndex == 0x08) {
            // the DDC lines as they stand: clock on bit 2, data on bit 7
            return uint8_t((sr[8] & 0x7B) | (ddc.scl ? 0x04 : 0) | (ddc.sda && ddc.out ? 0x80 : 0));
        }
        return sr[seqIndex];
    }
    case 0x3C6:
        // The hidden DAC register is behind four reads of the pixel mask.
        if (hiddenReads == 4) { hiddenReads = 0; return hiddenDac; }
        hiddenReads++;
        return dacMask;
    case 0x3C9:
        if (sr[0x12] & 2) {
            uint8_t v = extDac[dacReadIndex & 15][dacComp];
            if (++dacComp == 3) { dacComp = 0; dacReadIndex++; }
            return v;
        }
        break;
    case 0x3CF: return gcRead(gcIndex);
    case 0x3B5: case 0x3D5:
        if (crtcIndex <= 0x18) return crtc[crtcIndex];
        switch (crtcIndex) {
        case 0x22: return svga() ? latch8[gc[4] & 3] : latch[gc[4] & 3];
        case 0x24: return attrFlip ? 0x80 : 0;
        case 0x26: return attrIndex & 0x3F;
        }
        return crtcIndex < 0x60 ? xc[crtcIndex] : 0xFF;
    }
    return Vga::in(port);
}

void Cirrus::out(uint16_t port, uint8_t v) {
    bool mono = !(misc & 1);
    if (((port >= 0x3B0 && port <= 0x3BF && !mono) || (port >= 0x3D0 && port <= 0x3DF && mono)) && port != 0x3BA && port != 0x3DA) return;
    if (port >= 0x3C7 && port <= 0x3C9) hiddenReads = 0;
    switch (port) {
    case 0x3C0: if (!attrFlip && (v & 0x20)) videoEnabled = true; break;
    case 0x3C5: {
        if (seqIndex <= 4) {
            seq[seqIndex] = v;
            if (seqIndex == 1) videoEnabled = false;
            if (seqIndex == 2) updateMap();
            return;
        }
        int low = seqIndex & 0x1F;
        // Bits 5-7 of the index are the low bits of the cursor's position.
        if (low == 0x10) { sr[0x10] = v; cursorX = uint16_t((v << 3) | (seqIndex >> 5)); return; }
        if (low == 0x11) { sr[0x11] = v; cursorY = uint16_t((v << 3) | (seqIndex >> 5)); return; }
        if (seqIndex > 0x1F) return;
        switch (seqIndex) {
        case 0x06: sr[6] = (v & 0x17) == 0x12 ? 0x12 : 0x0F; return;
        case 0x08: sr[8] = v; ddcLines((v & 1) != 0, (v & 2) != 0); return;
        case 0x0F: sr[0x0F] = uint8_t((v & ~0x98) | 0x98); return;      // the memory is what it is
        case 0x17: sr[0x17] = uint8_t((sr[0x17] & 0x38) | (v & 0xC7)); updateMap(); return;
        case 0x19: case 0x1A: return;                                    // signature, read only
        case 0x18: sr[0x18] = v & 0xFE; return;                          // a signature is ready at once
        case 0x07: sr[7] = v; updateMap(); return;
        default: sr[seqIndex] = v; return;
        }
    }
    case 0x3C6:
        if (hiddenReads == 4) hiddenDac = v;
        else dacMask = v;
        hiddenReads = 0;
        return;
    case 0x3C9:
        if (sr[0x12] & 2) {
            extDac[dacWriteIndex & 15][dacComp] = v & 0x3F;
            if (++dacComp == 3) { extDacUpdate(dacWriteIndex & 15); dacComp = 0; dacWriteIndex++; }
            return;
        }
        break;
    case 0x3CF: gcWrite(gcIndex, v); return;
    case 0x3B5: case 0x3D5:
        if (crtcIndex <= 0x18) break;
        if (crtcIndex >= 0x60 || (crtcIndex >= 0x1E && crtcIndex <= 0x30)) return;     // read only, or not there
        xc[crtcIndex] = v;
        return;
    }
    Vga::out(port, v);
}

uint8_t Cirrus::gcRead(int i) const {
    if (i <= 8) return gc[i];
    if (i == 0x16) return uint8_t(beamLine);
    if (i == 0x17) return uint8_t((gx[0x17] & ~3) | ((beamLine >> 8) & 3));
    return i < 0x40 ? gx[i] : 0xFF;
}

void Cirrus::gcWrite(int i, uint8_t v) {
    if (i <= 8) {
        gc[i] = v;
        if (i == 3 || i == 5 || i == 6 || i == 8) updateMap();
        return;
    }
    if (i >= 0x40) return;
    switch (i) {
    case 0x09: case 0x0A: case 0x0B: gx[i] = v; updateMap(); return;
    case 0x21: case 0x23: case 0x25: case 0x27: gx[i] = v & 0x1F; return;
    case 0x2A:
        gx[i] = v & 0x3F;
        // Autostart: the high byte of the destination sets the engine off.
        if (gx[0x31] & BS_AUTOSTART) {
            if (cpuSide != IDLE) { queued = true; gx[0x31] |= BS_BUFFERED; }
            else bltStart();
        }
        return;
    case 0x2E: gx[i] = v & 0x3F; return;
    case 0x31: bltControl(v); return;
    default: gx[i] = v; return;
    }
}

// The BLT registers as a block of memory: 24 colour bytes and so on, by offset.
static const uint8_t BLT_REGS[0x22] = {
    0x00, 0x10, 0x12, 0x14, 0x01, 0x11, 0x13, 0x15, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
    0x28, 0x29, 0x2A, 0xFF, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0xFF, 0x32, 0x33, 0x34, 0x35, 0xFF, 0xFF, 0x38, 0x39
};

uint8_t Cirrus::bltRegRead(uint32_t r) const {
    if (r == 0x40) return gcRead(0x31);
    return r < sizeof BLT_REGS && BLT_REGS[r] != 0xFF ? gcRead(BLT_REGS[r]) : 0xFF;
}

void Cirrus::bltRegWrite(uint32_t r, uint8_t v) {
    if (r == 0x40) gcWrite(0x31, v);
    else if (r < sizeof BLT_REGS && BLT_REGS[r] != 0xFF) gcWrite(BLT_REGS[r], v);
}

uint8_t Cirrus::mmioRead8(uint32_t off) {
    off &= BAR1_SIZE - 1;
    if (off >= 0x100) return bltRegRead(off - 0x100);
    return off < 0x20 ? in(uint16_t(0x3C0 + off)) : 0xFF;
}

void Cirrus::mmioWrite8(uint32_t off, uint8_t v) {
    off &= BAR1_SIZE - 1;
    if (off >= 0x100) bltRegWrite(off - 0x100, v);
    else if (off < 0x20) out(uint16_t(0x3C0 + off), v);
}

// ---------------------------------------------------------------- memory

uint32_t Cirrus::bankBase(uint32_t windowOff) const {
    int shift = (gx[0x0B] & 0x20) ? 14 : 12;
    bool upper = (windowOff & 0x8000) != 0;
    if (gx[0x0B] & 1) return uint32_t(gx[upper ? 0x0A : 0x09]) << shift;       // two banks of 32K
    return (uint32_t(gx[0x09]) << shift) + (upper ? 0x8000 : 0);
}

// The planar and CGA-like modes: the bank offsets apply to the A0000 window.
int Cirrus::mapOffset(uint32_t addr, uint32_t& off) const {
    if (!Vga::mapOffset(addr, off)) return 0;
    off &= 0xFFFF;
    if (((gc[6] >> 2) & 3) == 1) off = bankBase(off) + (off & 0x7FFF);
    return 1;
}

// Do writes in the packed modes store the CPU's bytes as they are?
bool Cirrus::pipelinePlain() const {
    int wm = gc[5] & ((gx[0x0B] & 4) ? 7 : 3);
    return wm == 0 && gc[8] == 0xFF && !(gc[3] & 0x1F) && (seq[2] & 15) == 15 && !by8() && !by16();
}

void Cirrus::updateMap() {
    Map m;
    if (svga()) {
        bool plain = pipelinePlain();
        bool toEngine = cpuSide != IDLE && !(gx[0x31] & BS_PAUSE);
        m.window = plain && !toEngine;
        m.linear = plain && !(toEngine && !(gx[0x31] & BS_APERTURE2));
        if (m.window) { m.bank[0] = bankBase(0); m.bank[1] = bankBase(0x8000); }
    } else m.linear = true;
    m.topRegs = svga() && (sr[0x17] & 0x44) == 0x44;
    if (m.window == map.window && m.linear == map.linear && m.topRegs == map.topRegs && m.bank[0] == map.bank[0] && m.bank[1] == map.bank[1]) return;
    map = m;
    slowAccesses = 0;
    // Pointers handed out are now wrong. If there are none, nothing need be
    // flushed: slow accesses to memory that has become plain are counted, and
    // the machine is told to look again when there are enough to matter.
    if (pagesOut) { bankChanged = true; pagesOut = false; }
}

uint8_t* Cirrus::bankedPage(uint32_t addr) {
    if (!map.window || addr < 0xA0000 || addr >= 0xB0000) return nullptr;
    uint32_t off = addr - 0xA0000, a = map.bank[off >> 15] + (off & 0x7000);
    if (a >= VRAM) return nullptr;
    pagesOut = true;
    return mem.data() + a;
}

uint8_t* Cirrus::lfbPage(uint32_t off, bool) {
    if (!map.linear || off >= VRAM) return nullptr;
    off &= ~0xFFFu;
    if (map.topRegs && off == VRAM - 4096) return nullptr;
    pagesOut = true;
    return mem.data() + off;
}

uint8_t Cirrus::packedRead(uint32_t a) {
    bool wide = false;
    if (by16()) { a <<= 4; wide = true; }
    else if (by8()) { a <<= 3; wide = true; }
    a &= VRAM_MASK;
    uint32_t n = (gx[0x0B] & 8) ? 8 : 4;
    memcpy(latch8, &mem[a & ~(n - 1)], n);
    if (!wide) return mem[a];
    if (gc[5] & 0x08) {                     // colour compare
        uint8_t res = 0xFF;
        for (uint32_t p = 0; p < n; p++)
            if (gc[7] & (1 << p)) res &= uint8_t((gc[2] & (1 << p)) ? latch8[p] : ~latch8[p]);
        return res;
    }
    return mem[(a | (gc[4] & 7)) & VRAM_MASK];
}

void Cirrus::packedWrite(uint32_t a, uint8_t v) {
    bool ext = (gx[0x0B] & 4) != 0;
    int wm = gc[5] & (ext ? 7 : 3);
    if (by16()) a <<= 4;
    else if (by8()) a <<= 3;
    a &= VRAM_MASK;
    if (wm == 4 || wm == 5) {
        // Eight pixels from the bits of one byte, SR2 masking pixel by pixel.
        for (int i = 0; i < 8; i++) {
            int bit = 0x80 >> i;
            if (!(seq[2] & bit)) continue;
            bool on = (v & bit) != 0;
            if (!on && wm == 4) continue;
            if (by16()) {
                uint32_t d = (a + uint32_t(i) * 2) & VRAM_MASK & ~1u;
                mem[d] = gc[on ? 1 : 0]; mem[d + 1] = gx[on ? 0x11 : 0x10];
            } else mem[(a + uint32_t(i)) & VRAM_MASK] = gc[on ? 1 : 0];
        }
        return;
    }
    if (wm > 5) wm &= 3;
    // Eight bytes at a time (or four), or the one byte addressed.
    bool wide = by8() || by16();
    uint32_t n = (gx[0x0B] & 8) ? 8 : 4, base = a & ~(n - 1);
    uint32_t lanes;
    if (wide) {
        lanes = seq[2];
        if (ext) { uint32_t r = 0; for (int i = 0; i < 8; i++) if (lanes & (1u << i)) r |= 0x80u >> i; lanes = r; }
        if (n == 4) lanes &= 15;
    } else lanes = (seq[2] >> (a & 3)) & 1 ? 1u << (a - base) : 0;
    uint8_t rot = gc[3] & 7, fn = (gc[3] >> 3) & 3, mask = gc[8];
    uint8_t x = uint8_t((v >> rot) | (v << (8 - rot)));
    if (wm == 3) mask &= x;
    for (uint32_t p = 0; p < n; p++) {
        if (!(lanes & (1u << p))) continue;
        uint8_t l = latch8[p], r;
        if (wm == 1) { mem[base + p] = l; continue; }
        if (wm == 0) r = x;                 // set/reset has no say in the packed modes
        else if (wm == 2) r = (v & (1 << (p & 3))) ? 0xFF : 0;
        else r = (gc[0] & (1 << (p & 3))) ? 0xFF : 0;
        if (fn == 1) r &= l; else if (fn == 2) r |= l; else if (fn == 3) r ^= l;
        mem[base + p] = uint8_t((r & mask) | (l & ~mask));
    }
}

uint32_t Cirrus::windowRead(uint32_t addr, int size) {
    uint32_t off = addr - 0xA0000;
    if (!svga()) {
        uint32_t v = 0;
        for (int i = 0; i < size; i++) v |= uint32_t(Vga::memRead(addr + uint32_t(i))) << (8 * i);
        return v;
    }
    if (off < 0x10000) {
        if (cpuSide == GIVING && !(gx[0x31] & BS_PAUSE)) return give(size);
        uint32_t v = 0;
        if (map.window) countSlow();
        for (int i = 0; i < size; i++, off++) {
            uint32_t a = bankBase(off & 0xFFFF) + (off & 0x7FFF);
            v |= uint32_t(a < VRAM && off < 0x10000 ? packedRead(a) : 0xFF) << (8 * i);
        }
        return v;
    }
    uint32_t v = 0xFFFFFFFFu;
    if (off >= 0x18000 && off < 0x1C000 && (sr[0x17] & 0x44) == 0x04) {
        v = 0;
        for (int i = 0; i < size; i++) v |= uint32_t(bltRegRead((off + uint32_t(i)) & 0xFF)) << (8 * i);
    }
    return v;
}

void Cirrus::windowWrite(uint32_t addr, uint32_t v, int size) {
    uint32_t off = addr - 0xA0000;
    if (!svga()) {
        for (int i = 0; i < size; i++) Vga::memWrite(addr + uint32_t(i), uint8_t(v >> (8 * i)));
        return;
    }
    if (off < 0x10000) {
        if (cpuSide == TAKING && !(gx[0x31] & BS_PAUSE)) { take(v, size, 0, addr); return; }
        if (tailAddr && swallow(addr, size)) return;
        if (map.window) countSlow();
        for (int i = 0; i < size && off < 0x10000; i++, off++) {
            uint32_t a = bankBase(off) + (off & 0x7FFF);
            if (a < VRAM) packedWrite(a, uint8_t(v >> (8 * i)));
        }
        return;
    }
    if (off >= 0x18000 && off < 0x1C000 && (sr[0x17] & 0x44) == 0x04) {
        for (int i = 0; i < size; i++) bltRegWrite((off + uint32_t(i)) & 0xFF, uint8_t(v >> (8 * i)));
        return;
    }
    // Revision A's second way in for BLT data
    if (off >= 0x1C000 && cpuSide == TAKING && (gx[0x31] & (BS_APERTURE2 | BS_PAUSE)) == BS_APERTURE2) take(v, size, 0, addr);
}

uint8_t Cirrus::memRead(uint32_t addr) { return uint8_t(windowRead(addr, 1)); }
uint16_t Cirrus::memRead16(uint32_t addr) { return uint16_t(windowRead(addr, 2)); }
uint32_t Cirrus::memRead32(uint32_t addr) { return windowRead(addr, 4); }
void Cirrus::memWrite(uint32_t addr, uint8_t v) { windowWrite(addr, v, 1); }
void Cirrus::memWrite16(uint32_t addr, uint16_t v) { windowWrite(addr, v, 2); }
void Cirrus::memWrite32(uint32_t addr, uint32_t v) { windowWrite(addr, v, 4); }

// The fourth aperture. With the planar assist on, each megabyte is a Y plane
// (512K) and V and U planes (256K each) that land as Y0 Y1 V U; or RGB pixels
// are thinned out two to one. Otherwise it is another plain view.
bool Cirrus::videoAperture(uint32_t off, uint32_t& a) const {
    off &= VRAM_MASK;
    a = off;
    if (!(xc[0x3F] & 0x10)) return true;
    if (((xc[0x3E] >> 1) & 7) == 0) {
        uint32_t o = off & 0xFFFFF;
        if (o < 0x80000) o = ((o & ~1u) << 1) | (o & 1);
        else if (o < 0xC0000) o = ((o - 0x80000) << 2) | 2;
        else o = ((o - 0xC0000) << 2) | 3;
        a = (off & 0x300000) | o;
        return true;
    }
    if (off & 2) return false;
    a = ((off >> 2) << 1) | (off & 1) | (uint32_t(xc[0x3F] & 1) << 21);
    return true;
}

uint32_t Cirrus::lfbRead(uint32_t off, int size) {
    off &= BAR0_SIZE - 1;
    if (cpuSide == GIVING && !(gx[0x31] & BS_PAUSE) && ((off >> 24) || !(gx[0x31] & BS_APERTURE2))) return give(size);
    if (off >> 24) return 0xFFFFFFFFu;
    int ap = int(off >> 22) & 3;
    if (ap == 0 && map.linear && off < VRAM - 4096) {
        countSlow();
        uint32_t v = 0;
        memcpy(&v, &mem[off], size_t(size));
        return v;
    }
    uint32_t v = 0;
    for (int i = 0; i < size; i++) {
        uint32_t o = off + uint32_t(i), a = o & VRAM_MASK;
        uint8_t b;
        if (map.topRegs && a >= VRAM - 256) b = bltRegRead(a & 0xFF);
        else {
            if (ap == 1) a ^= 1; else if (ap == 2) a ^= 3;
            if (ap == 3 && !videoAperture(o, a)) b = 0xFF;
            else b = svga() ? packedRead(a) : mem[a];
        }
        v |= uint32_t(b) << (8 * i);
    }
    return v;
}

uint8_t Cirrus::lfbRead8(uint32_t off) { return uint8_t(lfbRead(off, 1)); }
uint16_t Cirrus::lfbRead16(uint32_t off) { return uint16_t(lfbRead(off, 2)); }
uint32_t Cirrus::lfbRead32(uint32_t off) { return lfbRead(off, 4); }

void Cirrus::lfbWrite(uint32_t off, uint32_t v, int size) {
    off &= BAR0_SIZE - 1;
    int ap = int(off >> 22) & 3;
    if (off >> 24) {                        // only for the BitBLT engine
        if (cpuSide == TAKING && !(gx[0x31] & BS_PAUSE)) take(v, size, ap, off);
        return;
    }
    if (ap == 0 && map.linear && off < VRAM - 4096 && !tailAddr) {
        countSlow();
        memcpy(&mem[off], &v, size_t(size));
        return;
    }
    if (map.topRegs && (off & VRAM_MASK) >= VRAM - 256) {
        for (int i = 0; i < size; i++) bltRegWrite((off + uint32_t(i)) & 0xFF, uint8_t(v >> (8 * i)));
        return;
    }
    if (cpuSide == TAKING && !(gx[0x31] & (BS_PAUSE | BS_APERTURE2))) { take(v, size, ap, off); return; }
    if (tailAddr && swallow(off, size)) return;
    for (int i = 0; i < size; i++) {
        uint32_t o = off + uint32_t(i), a = o & VRAM_MASK;
        if (ap == 1) a ^= 1; else if (ap == 2) a ^= 3;
        else if (ap == 3 && !videoAperture(o, a)) continue;
        if (svga()) packedWrite(a, uint8_t(v >> (8 * i)));
        else mem[a] = uint8_t(v >> (8 * i));
    }
}

// ---------------------------------------------------------------- BitBLT

// The sixteen raster operations by their GR32 codes, on bytes or longer words.
template <int OP, class T> static inline T ropFn(T s, T d) {
    switch (OP) {
    case 0x00: return 0;
    case 0x05: return T(s & d);
    case 0x09: return T(s & ~d);
    case 0x0B: return T(~d);
    case 0x0D: return s;
    case 0x0E: return T(~T(0));
    case 0x50: return T(~s & d);
    case 0x59: return T(s ^ d);
    case 0x6D: return T(s | d);
    case 0x90: return T(~s | ~d);
    case 0x95: return T(~(s ^ d));
    case 0xAD: return T(s | ~d);
    case 0xD0: return T(~s);
    case 0xD6: return T(~s | d);
    case 0xDA: return T(~s & ~d);
    default: return d;                      // 06h: leave the destination
    }
}

// n bytes, lowest address first. A source up to 7 bytes below the destination
// must be taken a byte at a time to give what byte-by-byte copying gives.
template <int OP> static void ropUp(uint8_t* d, const uint8_t* s, uint32_t n) {
    uint32_t i = 0;
    if (!(d > s && d < s + 8))
        for (; i + 8 <= n; i += 8) {
            uint64_t a, b;
            memcpy(&a, s + i, 8); memcpy(&b, d + i, 8);
            b = ropFn<OP, uint64_t>(a, b);
            memcpy(d + i, &b, 8);
        }
    for (; i < n; i++) d[i] = ropFn<OP, uint8_t>(s[i], d[i]);
}
// Highest address first.
template <int OP> static void ropDown(uint8_t* d, const uint8_t* s, uint32_t n) {
    if (!(s > d && s < d + 8))
        for (; n >= 8; n -= 8) {
            uint64_t a, b;
            memcpy(&a, s + n - 8, 8); memcpy(&b, d + n - 8, 8);
            b = ropFn<OP, uint64_t>(a, b);
            memcpy(d + n - 8, &b, 8);
        }
    while (n--) d[n] = ropFn<OP, uint8_t>(s[n], d[n]);
}

typedef void (*RopRow)(uint8_t* d, const uint8_t* s, uint32_t n);
static void ropNone(uint8_t*, const uint8_t*, uint32_t) {}
static void copyUp(uint8_t* d, const uint8_t* s, uint32_t n) { if (d <= s || d >= s + n) memmove(d, s, n); else ropUp<0x0D>(d, s, n); }
static void copyDown(uint8_t* d, const uint8_t* s, uint32_t n) { if (d >= s || s >= d + n) memmove(d, s, n); else ropDown<0x0D>(d, s, n); }
static void clearRow(uint8_t* d, const uint8_t*, uint32_t n) { memset(d, 0, n); }
static void setRow(uint8_t* d, const uint8_t*, uint32_t n) { memset(d, 0xFF, n); }

static RopRow ropRow(uint8_t code, bool down) {
    switch (code) {
#define ROP(c) case c: return down ? ropDown<c> : ropUp<c>;
    case 0x00: return clearRow;
    ROP(0x05) ROP(0x09) ROP(0x0B)
    case 0x0D: return down ? copyDown : copyUp;
    case 0x0E: return setRow;
    ROP(0x50) ROP(0x59) ROP(0x6D) ROP(0x90) ROP(0x95) ROP(0xAD) ROP(0xD0) ROP(0xD6) ROP(0xDA)
#undef ROP
    }
    return ropNone;
}

void Cirrus::bltReset() {
    cpuSide = IDLE; queued = false; rowPos = 0; laneCount = 0;
    gx[0x31] &= uint8_t(~(BS_BUSY | BS_START | BS_BUFFERED));
    updateMap();
}

void Cirrus::bltControl(uint8_t v) {
    uint8_t running = gx[0x31] & (BS_BUSY | BS_START | BS_BUFFERED);
    gx[0x31] = uint8_t((v & (BS_RESET | 0x08 | BS_PAUSE | BS_APERTURE2 | BS_AUTOSTART)) | running);
    if (v & BS_RESET) { bltReset(); return; }
    if ((v & BS_START) && cpuSide == IDLE) { bltStart(); return; }
    updateMap();                            // pause and the second aperture change where writes go
}

void Cirrus::bltDone() {
    cpuSide = IDLE; rowPos = 0; laneCount = 0;
    gx[0x31] &= uint8_t(~(BS_BUSY | BS_START | BS_BUFFERED));
    if (queued) { queued = false; bltStart(); }
    else updateMap();
}

// First bytes of each row that are not to be written.
uint32_t Cirrus::bltClipBytes() const {
    return blt.pixel == 3 ? blt.clip & 0x1Fu : (blt.clip & 7u) * blt.pixel;
}

void Cirrus::bltStart() {
    Blt& b = blt;
    b.width = (gx[0x20] | (gx[0x21] << 8)) + 1u;
    b.height = (gx[0x22] | (gx[0x23] << 8)) + 1u;
    b.dstPitch = gx[0x24] | (uint32_t(gx[0x25]) << 8);
    b.srcPitch = gx[0x26] | (uint32_t(gx[0x27]) << 8);
    b.dst = (gx[0x28] | (uint32_t(gx[0x29]) << 8) | (uint32_t(gx[0x2A]) << 16)) & VRAM_MASK;
    b.src = (gx[0x2C] | (uint32_t(gx[0x2D]) << 8) | (uint32_t(gx[0x2E]) << 16)) & VRAM_MASK;
    b.clip = gx[0x2F]; b.mode = gx[0x30]; b.rop = gx[0x32]; b.ext = gx[0x33];
    b.key0 = gx[0x34]; b.key1 = gx[0x35];
    b.pixel = uint8_t(((b.mode >> 4) & 3) + 1);
    b.fg = gc[1] | (uint32_t(gx[0x11]) << 8) | (uint32_t(gx[0x13]) << 16) | (uint32_t(gx[0x15]) << 24);
    b.bg = gc[0] | (uint32_t(gx[0x10]) << 8) | (uint32_t(gx[0x12]) << 16) | (uint32_t(gx[0x14]) << 24);
    row = rowPos = 0; laneCount = 0; tailAddr = 0;
    bool pattern = (b.mode & BM_PATTERN) != 0, expand = (b.mode & BM_EXPAND) != 0;
    if ((b.mode & (BM_FROM_SYSTEM | BM_TO_SYSTEM)) == (BM_FROM_SYSTEM | BM_TO_SYSTEM)) { bltDone(); return; }
    if ((b.ext & BX_SOLID) && pattern && expand && !(b.mode & (BM_TO_SYSTEM | BM_TRANSPARENT))) { bltFill(); bltDone(); return; }
    if (b.mode & BM_FROM_SYSTEM) {
        uint32_t skip = (b.clip >> 5) & 3;
        if (pattern) rowNeed = expand ? 8 : b.pixel == 3 ? 256 : 64u * b.pixel;
        else if (expand) {
            rowNeed = (b.width / b.pixel + 7) >> 3;
            if (b.ext & BX_DWORD) rowNeed = (rowNeed + skip + 3) & ~3u;
        } else rowNeed = (b.width + skip + 3) & ~3u;
        if (!rowNeed) rowNeed = 1;
        cpuSide = TAKING;
        gx[0x31] |= BS_BUSY | BS_START;
        updateMap();
        return;
    }
    if (b.mode & BM_TO_SYSTEM) {
        rowNeed = (b.width + 3) & ~3u;
        cpuSide = GIVING;
        gx[0x31] |= BS_BUSY | BS_START;
        giveRow();
        updateMap();
        return;
    }
    if (pattern) {
        // The pattern sits on a multiple of its own size; the low three
        // address bits say which of its lines comes first.
        uint32_t size = expand ? 8 : b.pixel >= 3 ? 256 : 64u * b.pixel;
        bltPattern(&mem[b.src & ~(size - 1)]);
    } else bltScreen();
    bltDone();
}

// Source bytes through the raster operation to memory, where the mask allows.
void Cirrus::bltPut(uint32_t dst, const uint8_t* src, const uint8_t* mask, uint32_t n) {
    RopRow op = ropRow(blt.rop, false);
    dst &= VRAM_MASK;
    while (n) {
        uint32_t k = std::min(n, VRAM - dst);
        uint8_t* d = &mem[dst];
        if (!mask) op(d, src, k);
        else {
            memcpy(tmpB.data(), d, k);
            op(tmpB.data(), src, k);
            for (uint32_t i = 0; i < k; i++) d[i] = uint8_t((d[i] & ~mask[i]) | (tmpB[i] & mask[i]));
            mask += k;
        }
        src += k; n -= k; dst = 0;
    }
}

// The same with the key colour: pixels that come out as the key are not written.
void Cirrus::bltKeyRow(uint32_t dst, const uint8_t* src, uint32_t n) {
    RopRow op = ropRow(blt.rop, false);
    uint8_t* out = tmpB.data();
    for (uint32_t i = 0; i < n; i++) out[i] = mem[(dst + i) & VRAM_MASK];
    op(out, src, n);
    if (blt.pixel == 1) {
        for (uint32_t i = 0; i < n; i++) if (out[i] != blt.key0) mem[(dst + i) & VRAM_MASK] = out[i];
    } else {
        for (uint32_t i = 0; i < n; i += 2) {
            if (i + 1 < n && out[i] == blt.key0 && out[i + 1] == blt.key1) continue;
            mem[(dst + i) & VRAM_MASK] = out[i];
            if (i + 1 < n) mem[(dst + i + 1) & VRAM_MASK] = out[i + 1];
        }
    }
}

// One row of colour expansion, the first pixel from the top bit of the first
// byte. The bits come from a buffer, or from video memory at bitAddr.
void Cirrus::bltExpandRow(uint32_t dst, const uint8_t* bits, bool fromScreen, uint32_t bitAddr) {
    const Blt& b = blt;
    uint32_t pw = b.pixel, n = b.width, clip = std::min(bltClipBytes(), n), count = (n + pw - 1) / pw;
    bool clear = (b.mode & BM_TRANSPARENT) != 0;
    uint8_t flip = clear && (b.ext & BX_INVERT) ? 0xFF : 0;
    auto get = [&](uint32_t i) { return uint8_t((fromScreen ? mem[(bitAddr + i) & VRAM_MASK] : bits[i]) ^ flip); };
    uint32_t first = clip / pw;             // whole pixels clipped
    if (clear && b.rop == 0x0D && clip == first * pw && (dst & VRAM_MASK) + n <= VRAM && count * pw == n) {
        // Text, nearly always.
        uint8_t* d = &mem[dst & VRAM_MASK];
        for (uint32_t x = first; x < count; ) {
            uint8_t v = uint8_t(get(x >> 3) << (x & 7));
            uint32_t end = std::min((x | 7) + 1, count);
            if (!v) { x = end; continue; }
            for (; x < end; x++, v = uint8_t(v << 1)) {
                if (!(v & 0x80)) continue;
                switch (pw) {
                case 1: d[x] = uint8_t(b.fg); break;
                case 2: d[x * 2] = uint8_t(b.fg); d[x * 2 + 1] = uint8_t(b.fg >> 8); break;
                case 3: d[x * 3] = uint8_t(b.fg); d[x * 3 + 1] = uint8_t(b.fg >> 8); d[x * 3 + 2] = uint8_t(b.fg >> 16); break;
                default: for (int k = 0; k < 4; k++) d[x * 4 + uint32_t(k)] = uint8_t(b.fg >> (8 * k)); break;
                }
            }
        }
        return;
    }
    uint8_t* src = tmpA.data();
    uint8_t* mask = tmpMask.data();
    bool masked = clear || clip;
    bool keepFront = !clear && (b.ext & BX_CLIP_BACKGROUND);
    uint32_t i = 0;
    for (uint32_t x = 0; x < count; x++) {
        bool on = (get(x >> 3) << (x & 7)) & 0x80;
        uint32_t c = on || clear ? b.fg : b.bg;
        for (uint32_t k = 0; k < pw; k++, i++) {
            src[i] = uint8_t(c >> (8 * k));
            mask[i] = (on || !clear) && (i >= clip || (keepFront && on)) ? 0xFF : 0;
        }
    }
    bltPut(dst, src, masked ? mask : nullptr, n);
}

void Cirrus::bltScreen() {
    const Blt& b = blt;
    if (b.mode & BM_EXPAND) {
        // The source is a string of bytes, each row starting on a new one.
        uint32_t s = b.src, d = b.dst, bytes = ((b.width + b.pixel - 1) / b.pixel + 7) >> 3;
        for (uint32_t y = 0; y < b.height; y++, s += bytes, d += b.dstPitch) bltExpandRow(d, nullptr, true, s);
        return;
    }
    bool down = (b.mode & BM_BACK) != 0;
    bool key = (b.mode & BM_TRANSPARENT) && b.pixel <= 2;
    RopRow op = ropRow(b.rop, down);
    uint32_t d = b.dst, s = b.src, n = b.width;
    for (uint32_t y = 0; y < b.height; y++) {
        // Going down, the addresses are those of the last byte of each row.
        uint32_t dl = (down ? d - (n - 1) : d) & VRAM_MASK, sl = (down ? s - (n - 1) : s) & VRAM_MASK;
        if (key) {
            for (uint32_t i = 0; i < n; i++) tmpA[i] = mem[(sl + i) & VRAM_MASK];
            bltKeyRow(dl, tmpA.data(), n);
        } else if (dl + n <= VRAM && sl + n <= VRAM) op(&mem[dl], &mem[sl], n);
        else {                              // round the end of memory
            for (uint32_t i = 0; i < n; i++) {
                uint32_t k = down ? n - 1 - i : i;
                op(&mem[(dl + k) & VRAM_MASK], &mem[(sl + k) & VRAM_MASK], 1);
            }
        }
        if (down) { d -= b.dstPitch; s -= b.srcPitch; } else { d += b.dstPitch; s += b.srcPitch; }
    }
}

void Cirrus::bltPattern(const uint8_t* pattern) {
    const Blt& b = blt;
    uint8_t copy[256];                      // the BLT may draw over its own pattern
    bool expand = (b.mode & BM_EXPAND) != 0;
    uint32_t pw = b.pixel, n = b.width, d = b.dst, line = b.src & 7;
    memcpy(copy, pattern, expand ? 8 : pw >= 3 ? 256 : 64 * pw);
    if (expand) {
        std::vector<uint8_t> bits((n / pw + 7) / 8 + 1);
        for (uint32_t y = 0; y < b.height; y++, d += b.dstPitch, line = (line + 1) & 7) {
            memset(bits.data(), copy[line], bits.size());
            bltExpandRow(d, bits.data(), false, 0);
        }
        return;
    }
    uint32_t pitch = pw == 3 ? 32 : 8 * pw, span = 8 * pw, clip = std::min(bltClipBytes(), n);
    std::vector<uint8_t> rowOf(n);
    for (uint32_t y = 0; y < b.height; y++, d += b.dstPitch, line = (line + 1) & 7) {
        for (uint32_t i = 0; i < n; i += span) memcpy(&rowOf[i], &copy[line * pitch], std::min(span, n - i));
        if ((b.mode & BM_TRANSPARENT) && pw <= 2) bltKeyRow(d + clip, &rowOf[clip], n - clip);
        else bltPut(d + clip, &rowOf[clip], nullptr, n - clip);
    }
}

void Cirrus::bltFill() {
    const Blt& b = blt;
    uint32_t n = b.width, d = b.dst, clip = std::min(bltClipBytes(), n);
    std::vector<uint8_t> rowOf(n);
    for (uint32_t i = 0; i < n; i++) rowOf[i] = uint8_t(b.fg >> (8 * (i % b.pixel)));
    if (n > clip)
        for (uint32_t y = 0; y < b.height; y++, d += b.dstPitch) bltPut(d + clip, &rowOf[clip], nullptr, n - clip);
}

// System to screen: a row's worth of data has arrived.
void Cirrus::takeRow() {
    const Blt& b = blt;
    uint32_t skip = (b.clip >> 5) & 3;
    rowPos = 0;
    if (b.mode & BM_PATTERN) { bltPattern(rowBuf); bltDone(); return; }
    uint32_t d = b.dst + row * b.dstPitch;
    if (b.mode & BM_EXPAND) bltExpandRow(d, rowBuf + ((b.ext & BX_DWORD) ? skip : 0), false, 0);
    else if ((b.mode & BM_TRANSPARENT) && b.pixel <= 2) bltKeyRow(d, rowBuf + skip, b.width);
    else bltPut(d, rowBuf + skip, nullptr, b.width);
    if (++row >= b.height) bltDone();
}

// Data for the engine. The chip ignores the address, but the swapping
// apertures still swap.
void Cirrus::take(uint32_t v, int size, int aperture, uint32_t addr) {
    if (size == 4 && (aperture == 0 || aperture == 3 || laneCount == 0)) {
        if (aperture == 1) v = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
        else if (aperture == 2) v = (v << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
        if (rowNeed - rowPos > 4) {
            for (int i = 0; i < 4; i++) rowBuf[rowPos++] = uint8_t(v >> (8 * i));
            return;
        }
        for (int i = 0; i < 4; i++) {
            rowBuf[rowPos++] = uint8_t(v >> (8 * i));
            // Whatever is left of the last dword is thrown away, and must not
            // start the next BLT either.
            if (rowPos == rowNeed && (takeRow(), row == 0 || cpuSide != TAKING)) return;
        }
        return;
    }
    int group = aperture == 1 ? 2 : aperture == 2 ? 4 : 1;
    for (int i = 0; i < size; i++) {
        laneBuf[laneCount++] = uint8_t(v >> (8 * i));
        if (laneCount < group) continue;
        laneCount = 0;
        for (int k = group - 1; k >= 0; k--) {
            rowBuf[rowPos++] = laneBuf[k];
            if (rowPos < rowNeed) continue;
            takeRow();
            if (row == 0 || cpuSide != TAKING) {
                uint32_t end = addr + uint32_t(size);
                tailAddr = cpuSide == IDLE && (end & 3) ? end : 0;
                return;
            }
        }
    }
}

// The end of the last dword of data, when it comes in smaller pieces.
bool Cirrus::swallow(uint32_t addr, int size) {
    if (addr != tailAddr || size == 4) { tailAddr = 0; return false; }
    tailAddr = ((addr + uint32_t(size)) & 3) ? addr + uint32_t(size) : 0;
    return true;
}

// Screen to system. The 5446's manual says the bit is reserved; earlier
// members of the family did this, and it costs nothing to do it here.
void Cirrus::giveRow() {
    memset(rowBuf, 0, rowNeed);
    uint32_t s = blt.src + row * blt.srcPitch;
    for (uint32_t i = 0; i < blt.width; i++) rowBuf[i] = mem[(s + i) & VRAM_MASK];
    rowPos = 0;
}

uint32_t Cirrus::give(int size) {
    uint32_t v = 0;
    for (int i = 0; i < size && cpuSide == GIVING; i++) {
        v |= uint32_t(rowBuf[rowPos++]) << (8 * i);
        if (rowPos < rowNeed) continue;
        if (++row >= blt.height) bltDone();
        else giveRow();
    }
    return v;
}

// ---------------------------------------------------------------- display

double Cirrus::pixelClock() const {
    constexpr double REF = 14318181.8;
    int sel = (misc >> 2) & 3;
    if (sr[0x1F] & 0x40) return (sr[0x1F] & 0x3F) * REF / 8 / ((sr[0x1E] & 1) ? 2 : 1);     // MCLK as VCLK
    int n = sr[0x0B + sel] & 0x7F, d = sr[0x1B + sel] >> 1;
    if (!n || !d) return sel == 1 ? 28.322e6 : 25.175e6;
    double f = REF * n / d;
    if (sr[0x1B + sel] & 1) f /= 2;
    if (((sr[7] >> 1) & 7) == 1 && svga()) f /= 2;      // 16-bit pixels at two clocks each
    return f;
}

int Cirrus::depthBits() const {
    switch ((sr[7] >> 1) & 7) {
    case 1: case 3: return doubledClock8() ? 8 : (hiddenDac & 0x4F) == 0x41 ? 16 : 15;
    case 2: return 24;
    case 4: return 32;
    }
    return 8;
}

// 8-bit pixels two at a time down the 16-bit path, for the fastest modes.
bool Cirrus::doubledClock8() const { return ((sr[7] >> 1) & 7) == 3 && (hiddenDac & 0xCF) == 0xCA; }

uint32_t Cirrus::displayStart() const {
    return (uint32_t(crtc[0x0C]) << 8) | crtc[0x0D] | (uint32_t(xc[0x1B] & 1) << 16) | (uint32_t(xc[0x1B] & 0x0C) << 15) |
           (uint32_t(xc[0x1D] & 0x80) << 12);
}

void Cirrus::beginFrame() {
    displayMask = (xc[0x1B] & 2) ? VRAM / 4 - 1 : 0xFFFF;
    lineScale = 1;
    svgaFrame = svga() && ((gc[6] & 1) || (attr[0x10] & 1));
    if (!svgaFrame) {
        Vga::beginFrame();
        // The programmed clock, if it makes a picture a monitor would show.
        int htotal = crtc[0] + 5, dots = charW * ((seq[1] & 8) ? 2 : 1);
        double t = htotal * dots / pixelClock(), hz = 1 / (t * totalLines);
        if (hz > 45 && hz < 100) lineSeconds = t;
        return;
    }
    frameCount++;
    int htotal = crtc[0] + 5, hdisp = crtc[1] + 1;
    int vtotal = (crtc[6] | ((crtc[7] & 1) << 8) | ((crtc[7] & 0x20) << 4)) + 2;
    int vdisp = (crtc[0x12] | ((crtc[7] & 2) << 7) | ((crtc[7] & 0x40) << 3)) + 1;
    int vrs = crtc[0x10] | ((crtc[7] & 4) << 6) | ((crtc[7] & 0x80) << 2);
    int vre = (vrs & ~15) | (crtc[0x11] & 15);
    if (vre <= vrs) vre += 16;
    int dots = doubledClock8() ? 16 : 8;
    if (htotal < hdisp + 2) htotal = hdisp + 20;
    if (vtotal < vdisp + 2) vtotal = vdisp + 25;
    double t = htotal * 8 / pixelClock();
    // Tall modes count every other line; interlaced ones are drawn whole.
    if (crtc[0x17] & 4) { lineScale = 2; vtotal *= 2; vdisp *= 2; vrs *= 2; vre *= 2; }
    if (xc[0x1A] & 1) { vtotal *= 2; vdisp *= 2; vrs *= 2; vre *= 2; t /= 2; }
    double hz = 1 / (t * vtotal);
    if (!(hz > 40 && hz < 165)) t = 1 / (60.0 * vtotal);
    lineSeconds = t;
    totalLines = vtotal; visibleLines = vdisp;
    vrStart = std::min(vrs, vtotal - 1); vrEnd = std::min(vre, vtotal);
    if (vrStart < vdisp) { vrStart = vdisp + 1; vrEnd = std::min(vrStart + 3, vtotal); }
    hDisplayFraction = double(hdisp) / htotal;
    rep = ((crtc[9] & 0x80) ? 2 : 1) * ((crtc[9] & 31) + 1);
    outW = std::max(8, std::min(hdisp * dots, limitW));
    outH = std::max(8, std::min(vdisp / rep, limitH));
    aspect = (4.0 / 3.0) / (double(outW) / outH);
}

void Cirrus::renderLine(int y) {
    if (y < 0 || y >= visibleLines || (rep > 1 && y % rep)) return;
    int oy = y / rep;
    if (oy >= outH) return;
    uint32_t* line = &fb[size_t(oy) * size_t(outW)];
    if (gx[0x0E] & 0x06) {                  // a sync is stopped: the monitor is asleep
        std::fill(line, line + outW, 0xFF000000u);
        return;
    }
    if (svgaFrame) renderPacked(y, oy, line);
    else Vga::renderLine(y);
    if ((sr[0x12] & 1) && !screenOff()) renderCursor(oy, line);
}

void Cirrus::renderPacked(int y, int oy, uint32_t* line) {
    if (screenOff()) { std::fill(line, line + outW, 0xFF000000u); return; }
    int lc = (crtc[0x18] | ((crtc[7] & 0x10) << 4) | ((crtc[9] & 0x40) << 3)) * lineScale + lineScale - 1;
    uint32_t start = displayStart() * 4 + ((crtc[8] >> 5) & 3);
    uint32_t r = uint32_t(oy);
    if (y > lc) { start = 0; r = uint32_t((y - lc - 1) / rep); }
    int bits = depthBits();
    uint32_t bytes = uint32_t((bits + 7) / 8), len = uint32_t(outW) * bytes;
    if (bits == 8 && !(y > lc && (attr[0x10] & 0x20))) start += (attr[0x13] & 7) >> 1;
    uint32_t wrap = (xc[0x1B] & 2) ? VRAM_MASK : 0x3FFFF;
    uint32_t a = (start + r * displayPitch() * 4) & wrap;
    const uint8_t* p = &mem[a];
    if (a + len > wrap + 1) {
        for (uint32_t i = 0; i < len; i++) wrapLine[i] = mem[(a + i) & wrap];
        p = wrapLine.data();
    }
    auto c555 = [](uint32_t v) {
        uint32_t r5 = (v >> 10) & 31, g5 = (v >> 5) & 31, b5 = v & 31;
        return 0xFF000000u | (((r5 << 3) | (r5 >> 2)) << 16) | (((g5 << 3) | (g5 >> 2)) << 8) | ((b5 << 3) | (b5 >> 2));
    };
    switch (bits) {
    case 8:
        if ((hiddenDac & 0xCF) == 0xC8) for (int x = 0; x < outW; x++) line[x] = 0xFF000000u | p[x] * 0x010101u;
        else if ((hiddenDac & 0xCF) == 0xC9) {
            for (int x = 0; x < outW; x++) {
                uint32_t v = p[x], r3 = v >> 5, g3 = (v >> 2) & 7, b2 = v & 3;
                line[x] = 0xFF000000u | (((r3 << 5) | (r3 << 2) | (r3 >> 1)) << 16) | (((g3 << 5) | (g3 << 2) | (g3 >> 1)) << 8) | (b2 * 0x55);
            }
        } else for (int x = 0; x < outW; x++) line[x] = palette[p[x] & dacMask];
        break;
    case 15: {
        bool mix = (hiddenDac & 0x10) != 0;             // bit 15 set: the low byte is a palette entry
        for (int x = 0; x < outW; x++) {
            uint32_t v = p[x * 2] | (uint32_t(p[x * 2 + 1]) << 8);
            line[x] = mix && (v & 0x8000) ? palette[v & 0xFF & dacMask] : c555(v);
        }
        break;
    }
    case 16:
        for (int x = 0; x < outW; x++) {
            uint32_t v = p[x * 2] | (uint32_t(p[x * 2 + 1]) << 8);
            uint32_t r5 = v >> 11, g6 = (v >> 5) & 63, b5 = v & 31;
            line[x] = 0xFF000000u | (((r5 << 3) | (r5 >> 2)) << 16) | (((g6 << 2) | (g6 >> 4)) << 8) | ((b5 << 3) | (b5 >> 2));
        }
        break;
    default:
        for (int x = 0; x < outW; x++, p += bytes) line[x] = 0xFF000000u | (uint32_t(p[2]) << 16) | (uint32_t(p[1]) << 8) | p[0];
        p -= size_t(outW) * bytes;
        break;
    }
    if (xc[0x3E] & 1) renderVideo(y, p, bits, line);
}

// Two bit planes at the top of memory: clear, inverted, or one of two colours.
void Cirrus::renderCursor(int oy, uint32_t* line) {
    bool big = (sr[0x12] & 4) != 0;
    int size = big ? 64 : 32, cy = oy - cursorY;
    if (cy < 0 || cy >= size) return;
    const uint8_t* p = &mem[VRAM - 0x4000 + uint32_t(sr[0x13] & (big ? 0x3C : 0x3F)) * 256];
    const uint8_t* p0 = p + cy * (big ? 16 : 4);
    const uint8_t* p1 = p0 + (big ? 8 : 128);
    for (int i = 0; i < size && cursorX + i < outW; i++) {
        int sh = 7 - (i & 7), code = ((p0[i >> 3] >> sh) & 1) | (((p1[i >> 3] >> sh) & 1) << 1);
        uint32_t& px = line[cursorX + i];
        if (code == 1) px ^= 0xFFFFFF;
        else if (code == 2) px = extPalette[0];
        else if (code == 3) px = extPalette[15];
    }
}

// The video window: a second picture, zoomed, in its own format, in front of
// the graphics (all of it, or where a key colour says so).
void Cirrus::renderVideo(int y, const uint8_t* graphics, int bits, uint32_t* line) {
    int gb = bits == 15 ? 16 : bits;
    int top = (xc[0x37] | ((xc[0x39] & 3) << 8)) * lineScale;
    int bottom = (xc[0x38] | ((xc[0x39] & 0x0C) << 6)) * lineScale + lineScale - 1;
    if (y < top || y > bottom) return;
    int left = ((xc[0x33] | ((xc[0x36] & 3) << 8)) * 32 + (xc[0x5D] & 3) * 8) / gb;
    int width = ((xc[0x34] | ((xc[0x36] & 0x0C) << 6)) * 32 + ((xc[0x5D] >> 4) & 3) * 8) / gb;
    uint32_t hz = xc[0x31] ? xc[0x31] : 256u, vz = xc[0x32] ? xc[0x32] : 256u;
    bool second = ((xc[0x5E] >> 4) & 3) == 1;
    uint32_t start = second ? (uint32_t(xc[0x58] & 15) << 16) | (uint32_t(xc[0x5A]) << 8) | xc[0x59]
                            : (uint32_t(xc[0x3C] & 15) << 16) | (uint32_t(xc[0x3B]) << 8) | xc[0x3A];
    uint32_t pitch = (uint32_t(xc[0x3D]) | ((xc[0x3C] & 0x20u) << 3)) << 3;
    uint32_t base = (start << 2) + ((xc[0x5D] >> 2) & 3) + ((uint32_t(y - top) * vz) >> 8) * pitch;
    int fmt = (xc[0x3E] >> 1) & 7;
    auto at = [&](uint32_t o) { return uint32_t(mem[(base + o) & VRAM_MASK]); };
    int c0 = 0, c1 = 0, c2 = 0;             // the pixel's components, for the video key
    auto clamp = [](int v) { return uint32_t(v < 0 ? 0 : v > 255 ? 255 : v); };
    auto yuv = [&](int Y, int U, int V) {
        c0 = Y; c1 = U; c2 = V;
        int l = 298 * (Y - 16); U -= 128; V -= 128;
        return 0xFF000000u | (clamp((l + 409 * V + 128) >> 8) << 16) | (clamp((l - 100 * U - 208 * V + 128) >> 8) << 8) | clamp((l + 516 * U + 128) >> 8);
    };
    auto rgb = [&](uint32_t r, uint32_t g, uint32_t b) {
        c0 = int(r); c1 = int(g); c2 = int(b);
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    };
    auto sample = [&](uint32_t i) -> uint32_t {
        uint32_t o = (i >> 1) * 4;
        switch (fmt) {
        case 0:
            if (xc[0x3F] & 0x10) return yuv(int(at(o + (i & 1))), int(at(o + 3)), int(at(o + 2)));      // from the planar assist
            return yuv(int(at(o + 1 + (i & 1) * 2)), int(at(o)), int(at(o + 2)));
        case 1: {                           // AccuPak: four 5-bit Ys and a 6-bit U and V in a dword
            o = i & ~3u;
            uint32_t v = at(o) | (at(o + 1) << 8) | (at(o + 2) << 16) | (at(o + 3) << 24);
            return yuv(int(((v >> (12 + 5 * (i & 3))) & 31) << 3), int((v >> 4) & 0xFC), int((v << 2) & 0xFC));
        }
        case 2: { uint32_t c = palette[at(i)]; return rgb((c >> 16) & 255, (c >> 8) & 255, c & 255); }
        case 4: { uint32_t v = at(i * 2) | (at(i * 2 + 1) << 8), r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
            return rgb((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2)); }
        default: { uint32_t v = at(i * 2) | (at(i * 2 + 1) << 8), r = v >> 11, g = (v >> 5) & 63, b = v & 31;
            return rgb((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)); }
        }
    };
    if (fmt == 3 || fmt > 5) return;
    bool keyed = (xc[0x3E] & 0x80) && gb <= 16;
    int keyType = (xc[0x1D] >> 3) & 7;
    for (int x = 0; x < width && left + x < outW; x++) {
        const uint8_t* g = graphics + (left + x) * (gb / 8);
        if (keyed && keyType < 4) {
            bool show = true;
            if (keyType == 0) show = !((g[0] ^ gx[0x0C]) & ~gx[0x0D] & 0xFF);
            else if (keyType == 1) show = g[0] == gx[0x0C] && (gb == 8 || g[1] == gx[0x0D]);
            else if (keyType == 3) show = gb == 16 && !((g[1] ^ gx[0x0D]) & 0x80);
            if (!show) continue;
        }
        uint32_t c = sample((uint32_t(x) * hz) >> 8);
        if (keyed && keyType >= 4 && c0 >= gx[0x0C] && c0 <= gx[0x0D] && c1 >= gx[0x1C] && c1 <= gx[0x1D] && c2 >= gx[0x1E] && c2 <= gx[0x1F]) continue;
        line[left + x] = c;
    }
}

// ---------------------------------------------------------------- the monitor

// EDID 1.3 of a 15-inch monitor: 1024x768 at 75 Hz best, up to 1280x1024 at 60.
static const uint8_t EDID[127] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,
    0x2D, 0x79, 0x46, 0x54, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x01, 0x03,     // "KKY", product, serial, 1998
    0x68, 0x1C, 0x15, 0x96, 0xEA,                                               // analogue, 28 x 21 cm, gamma 2.5
    0xE8, 0x04, 0x99, 0x57, 0x4C, 0x92, 0x26, 0x1D, 0x4F, 0x54,                 // colours
    0xA5, 0xCE, 0x00,                                                           // 720x400@70 640x480@60,75 800x600@60,72,75 1024x768@60,70,75
    0x81, 0x80, 0x61, 0x59, 0x45, 0x59, 0x31, 0x59, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,    // 1280x1024@60, 1024x768@85, 800x600@85, 640x480@85
    // 78.75 MHz: 1024 1040 1136 1312, 768 769 772 800, both syncs positive
    0xC3, 0x1E, 0x00, 0x20, 0x41, 0x00, 0x20, 0x30, 0x10, 0x60, 0x13, 0x00, 0x18, 0xD2, 0x10, 0x00, 0x00, 0x1E,
    0x00, 0x00, 0x00, 0xFD, 0x00, 0x32, 0x78, 0x1E, 0x45, 0x0B, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,     // 50-120 Hz, 30-69 kHz, 110 MHz
    0x00, 0x00, 0x00, 0xFC, 0x00, 'K', 'i', 'l', 'o', 'b', 'y', 't', 'e', ' ', '1', '5', 0x0A, 0x20,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00
};

static uint8_t edidByte(uint8_t i) {
    i &= 127;
    if (i < 127) return EDID[i];
    uint8_t sum = 0;
    for (uint8_t b : EDID) sum = uint8_t(sum + b);
    return uint8_t(-sum);
}

// The two wires as the card drives them; the monitor's memory (I2C address
// 50h) pulls the data line down through ddc.out.
void Cirrus::ddcLines(bool scl, bool sda) {
    enum { OFF, ADDRESS, POINTER, WRITE, READ };
    Ddc& d = ddc;
    auto present = [&] { d.shift = edidByte(d.ptr++); d.out = d.shift >> 7; d.bit = 1; };
    if (d.scl && scl) {
        if (d.sda && !sda) { d.phase = ADDRESS; d.bit = 0; d.out = 1; }         // start
        else if (!d.sda && sda) { d.phase = OFF; d.out = 1; }                   // stop
    } else if (!d.scl && scl) {
        if (d.phase == READ) { if (d.bit == 9) d.nak = sda; }
        else if (d.phase != OFF && d.bit < 8) { d.shift = uint8_t((d.shift << 1) | (sda ? 1 : 0)); d.bit++; }
    } else if (d.scl && !scl && d.phase != OFF) {
        if (d.phase == READ) {
            if (d.bit < 8) { d.shift = uint8_t(d.shift << 1); d.out = d.shift >> 7; d.bit++; }
            else if (d.bit == 8) { d.out = 1; d.bit = 9; }
            else if (d.nak) { d.phase = OFF; d.out = 1; }
            else present();
        } else if (d.bit == 8) {
            if (d.phase == ADDRESS && (d.shift >> 1) != 0x50) { d.phase = OFF; d.out = 1; }
            else { d.out = 0; d.bit = 9; }                                      // acknowledge
        } else if (d.bit == 9) {
            d.out = 1; d.bit = 0;
            if (d.phase == ADDRESS) { if (d.shift & 1) { d.phase = READ; present(); } else d.phase = POINTER; }
            else if (d.phase == POINTER) { d.ptr = d.shift; d.phase = WRITE; }
        }
    }
    d.scl = scl; d.sda = sda;
}

// ---------------------------------------------------------------- state

void Cirrus::serialize(StateIO& s) {
    Vga::serialize(s);
    uint8_t version = 1;
    s.v(version);
    if (!s.saving && version != 1) { s.ok = false; return; }
    s.arr(sr); s.arr(gx); s.arr(xc);
    s.v(hiddenDac); s.v(hiddenReads); s.raw(extDac, sizeof extDac); s.v(cursorX); s.v(cursorY); s.arr(latch8);
    s.v(blt); s.v(cpuSide); s.v(queued); s.v(row); s.v(rowPos); s.v(rowNeed); s.raw(rowBuf, sizeof rowBuf);
    s.arr(laneBuf); s.v(laneCount); s.v(tailAddr); s.v(ddc); s.v(videoEnabled);
    if (s.saving) return;
    if (rowNeed > 8192 + 8 || rowPos > rowNeed || laneCount > 3 || blt.width > 8192 || cpuSide > GIVING || hiddenReads > 4) { bltReset(); laneCount = 0; hiddenReads = 0; s.ok = false; }
    for (int i = 0; i < 16; i++) extDacUpdate(i);
    updateMap();
    bankChanged = true;
}
