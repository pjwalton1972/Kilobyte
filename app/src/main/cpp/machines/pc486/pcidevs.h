// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The PCI devices on the motherboard of the 486 and Pentium PCs: Intel's 440FX
// host bridge and PIIX3 (ISA bridge and IDE), and the Bochs/QEMU VGA card.
#pragma once
#include "pci.h"
#include "ide.h"
#include "vga.h"
#include "cirrus.h"
#include "voodoo.h"
#include <functional>

// 0:0.0 Intel 440FX. Its PAM registers say whether C0000-FFFFF is RAM or ROM.
struct HostBridge : PciDevice {
    std::function<void()> shadowChanged;
    HostBridge() { identify(0x8086, 0x1237, 0x02, 0x06, 0x00, 0x00); cfg[4] = 0x06; }
    void cfgWrite(int reg, uint32_t v, int size) override {
        PciDevice::cfgWrite(reg, v, size);
        if (reg < 0x60 && reg + size > 0x59 && shadowChanged) shadowChanged();
    }
    // The PAM bits (1 read, 2 write from RAM) for an address from C0000 to FFFFF.
    int pam(uint32_t pa) const {
        if (pa >= 0xF0000) return cfg[0x59] >> 4;
        int n = int(pa - 0xC0000) >> 14;
        return (cfg[0x5A + n / 2] >> (n & 1 ? 4 : 0)) & 15;
    }
};

// 0:1.0 PIIX3, the ISA bridge: 60h-63h route the PCI interrupts.
struct IsaBridge : PciDevice {
    IsaBridge() {
        identify(0x8086, 0x7000, 0x00, 0x06, 0x01, 0x00, 0x80);
        cfg[4] = 0x07;
        cfg[0x60] = cfg[0x61] = cfg[0x62] = cfg[0x63] = 0x80;
    }
    // The ISA interrupts (a bit each) the asserted PIRQs come out on.
    unsigned irqs(unsigned pirqs) const {
        unsigned m = 0;
        for (int i = 0; i < 4; i++) if ((pirqs & (1u << i)) && !(cfg[0x60 + i] & 0x80)) m |= 1u << (cfg[0x60 + i] & 15);
        return m & 0xDEF8;                   // not 0, 1, 2, 8 or 13
    }
};

// 0:1.1 PIIX3 IDE: the legacy ports, and the bus master's registers in BAR4.
struct IdePci : PciDevice {
    IdeChannel* ide;
    explicit IdePci(IdeChannel* channels) : ide(channels) {
        identify(0x8086, 0x7010, 0x00, 0x01, 0x01, 0x80);
        cfg[4] = 0x01;
        setBar(4, 16, IO);
        cfg[0x41] = 0x80; cfg[0x43] = 0x80;
    }
    uint32_t ioRead(int, uint32_t off, int size) override {
        IdeChannel& c = ide[(off >> 3) & 1];
        return c.canDma ? c.bmRead(int(off & 7), size) : 0xFFFFFFFFu;
    }
    void ioWrite(int, uint32_t off, uint32_t v, int size) override {
        IdeChannel& c = ide[(off >> 3) & 1];
        if (c.canDma) c.bmWrite(int(off & 7), v, size);
    }
};

// 0:2.0 the Bochs/QEMU standard VGA: BAR0 its memory, and the video BIOS.
struct VgaPci : PciDevice {
    Vga& vga;
    const std::vector<uint8_t>& rom;
    VgaPci(Vga& v, const std::vector<uint8_t>& bios) : vga(v), rom(bios) {
        identify(0x1234, 0x1111, 0x02, 0x03, 0x00, 0x00);
        subsystem(0x1AF4, 0x1100);
        setBar(0, Vga::VRAM_SIZE, PREFETCH);
        setBar(ROM, 0x10000, 0);
    }
    uint8_t memRead8(int n, uint32_t off) override { return n == ROM ? (off < rom.size() ? rom[off] : 0xFF) : vga.vram()[off]; }
    void memWrite8(int n, uint32_t off, uint8_t v) override { if (n == 0) vga.vram()[off] = v; }
    uint8_t* hostPage(int n, uint32_t off, bool) override { return n == 0 ? vga.vram() + off : nullptr; }
};

// The Pentium PC's Cirrus GD5446: linear memory, registers and BIOS.
struct CirrusPci : PciDevice {
    Cirrus& vga;
    const std::vector<uint8_t>& rom;
    std::function<void()>& moved;        // called when the card's memory pointers go stale
    CirrusPci(Cirrus& v, const std::vector<uint8_t>& bios, std::function<void()>& m) : vga(v), rom(bios), moved(m) {
        identify(Cirrus::PCI_VENDOR, Cirrus::PCI_DEVICE, 0x00, 0x03, 0x00, 0x00);
        setBar(0, Cirrus::BAR0_SIZE, PREFETCH);
        setBar(1, Cirrus::BAR1_SIZE, MEMORY);
        setBar(ROM, Cirrus::ROM_SIZE, 0);
    }
    template <class T> T done(T v) { if (vga.bankChanged) moved(); return v; }
    void done() { if (vga.bankChanged) moved(); }
    uint8_t memRead8(int n, uint32_t off) override { return n == ROM ? (off < rom.size() ? rom[off] : 0xFF) : done(n ? vga.mmioRead8(off) : vga.lfbRead8(off)); }
    uint16_t memRead16(int n, uint32_t off) override { return n == ROM ? PciDevice::memRead16(n, off) : done(n ? vga.mmioRead16(off) : vga.lfbRead16(off)); }
    uint32_t memRead32(int n, uint32_t off) override { return n == ROM ? PciDevice::memRead32(n, off) : done(n ? vga.mmioRead32(off) : vga.lfbRead32(off)); }
    void memWrite8(int n, uint32_t off, uint8_t v) override { if (n == 0) vga.lfbWrite8(off, v); else if (n == 1) vga.mmioWrite8(off, v); done(); }
    void memWrite16(int n, uint32_t off, uint16_t v) override { if (n == 0) vga.lfbWrite16(off, v); else if (n == 1) vga.mmioWrite16(off, v); done(); }
    void memWrite32(int n, uint32_t off, uint32_t v) override { if (n == 0) vga.lfbWrite32(off, v); else if (n == 1) vga.mmioWrite32(off, v); done(); }
    uint8_t* hostPage(int n, uint32_t off, bool write) override { return n == 0 ? vga.lfbPage(off, write) : nullptr; }
};

// A 3dfx Voodoo Graphics card. The chip answers its configuration space itself;
// the bus only needs to know where its 16 MB are.
struct VoodooPci : PciDevice {
    Voodoo card;
    VoodooPci() {
        identify(uint16_t(card.cfgRead32(0)), uint16_t(card.cfgRead32(0) >> 16), card.cfgRead(8), card.cfgRead(0x0B), card.cfgRead(0x0A), card.cfgRead(9));
        setBar(0, 16u << 20, PREFETCH);
    }
    uint32_t cfgRead(int reg, int size) override { uint32_t v = 0; for (int i = 0; i < size; i++) v |= uint32_t(card.cfgRead((reg + i) & 0xFF)) << (8 * i); return v; }
    void cfgWrite(int reg, uint32_t v, int size) override {
        PciDevice::cfgWrite(reg, v, size);
        if (size == 4 && !(reg & 3)) card.cfgWrite32(reg, v); else for (int i = 0; i < size; i++) card.cfgWrite((reg + i) & 0xFF, uint8_t(v >> (8 * i)));
    }
    uint8_t memRead8(int, uint32_t off) override { return card.read8(off); }
    uint16_t memRead16(int, uint32_t off) override { return off & 1 ? PciDevice::memRead16(0, off) : card.read16(off); }
    uint32_t memRead32(int, uint32_t off) override { return off & 3 ? PciDevice::memRead32(0, off) : card.read32(off); }
    void memWrite8(int, uint32_t off, uint8_t v) override { card.write8(off, v); }
    void memWrite16(int, uint32_t off, uint16_t v) override { if (off & 1) PciDevice::memWrite16(0, off, v); else card.write16(off, v); }
    void memWrite32(int, uint32_t off, uint32_t v) override { if (off & 3) PciDevice::memWrite32(0, off, v); else card.write32(off, v); }
    void reset() override { card.reset(); }
    void serialize(StateIO& s) override { card.serialize(s); }
};
