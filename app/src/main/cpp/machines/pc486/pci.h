// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The PCI bus of the 486 and Pentium PCs: devices with their configuration
// space, memory and I/O areas (BARs), an expansion ROM and an interrupt pin,
// and the bus that finds them. A card derives from PciDevice, says what it is
// in its constructor and overrides the accesses it answers.
#pragma once
#include "../../core/stateio.h"
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

struct PciDevice {
    struct Bar { uint32_t size = 0; uint8_t type = 0; };   // type: the read-only low bits (1 I/O, 8 prefetchable memory)
    enum { MEMORY = 0, IO = 1, PREFETCH = 8, ROM = 6 };
    uint8_t cfg[256] = {}, wmask[256] = {};
    Bar bar[7];                       // 0-5, and 6 the expansion ROM
    bool intx = false;                // INTx asserted (use setInt)
    std::function<void()> intChanged; // set by the bus

    virtual ~PciDevice() = default;

    // ---- describing the device
    void identify(uint16_t ven, uint16_t dev, uint8_t rev, uint8_t cls, uint8_t sub, uint8_t prog, uint8_t hdr = 0) {
        put(0, ven, 2); put(2, dev, 2);
        cfg[8] = rev; cfg[9] = prog; cfg[0x0A] = sub; cfg[0x0B] = cls; cfg[0x0E] = hdr;
        wmask[4] = 0xFF; wmask[5] = 0x07; wmask[0x0C] = 0xFF; wmask[0x0D] = 0xFF; wmask[0x3C] = 0xFF;
        for (int i = 0x40; i < 0x100; i++) wmask[i] = 0xFF;
    }
    void subsystem(uint16_t ven, uint16_t dev) { put(0x2C, ven, 2); put(0x2E, dev, 2); }
    void setBar(int n, uint32_t size, int type) {      // size: a power of two
        bar[n].size = size; bar[n].type = uint8_t(type);
        put(barReg(n), uint32_t(type), 4);
    }
    void put(int reg, uint32_t v, int size) { for (int i = 0; i < size; i++) cfg[reg + i] = uint8_t(v >> (8 * i)); }
    uint32_t get(int reg, int size) const { uint32_t v = 0; for (int i = 0; i < size; i++) v |= uint32_t(cfg[(reg + i) & 0xFF]) << (8 * i); return v; }
    static int barReg(int n) { return n == ROM ? 0x30 : 0x10 + n * 4; }
    // Where an area is, or 0 while it isn't switched on.
    uint32_t barBase(int n) const {
        if (!bar[n].size) return 0;
        uint32_t v = get(barReg(n), 4);
        bool io = (bar[n].type & 1) && n != ROM;
        if (!(cfg[4] & (io ? 1 : 2)) || (n == ROM && !(v & 1))) return 0;
        return v & ~(bar[n].size - 1);
    }

    // ---- what a device answers
    // Configuration space: override for registers that do something, and call these for the rest.
    virtual uint32_t cfgRead(int reg, int size) { return get(reg, size); }
    virtual void cfgWrite(int reg, uint32_t v, int size) {
        for (int i = 0; i < size; i++) {
            int r = (reg + i) & 0xFF;
            cfg[r] = uint8_t((cfg[r] & ~wmask[r]) | (uint8_t(v >> (8 * i)) & wmask[r]));
        }
        for (int b = 0; b < 7; b++) {
            int off = barReg(b);
            if (!bar[b].size || reg > off + 3 || reg + size <= off) continue;
            uint32_t cur = get(off, 4);
            for (int i = 0; i < size; i++) {
                int k = reg + i - off;
                if (k >= 0 && k < 4) cur = (cur & ~(0xFFu << (8 * k))) | (uint32_t(uint8_t(v >> (8 * i))) << (8 * k));
            }
            put(off, (cur & ~(bar[b].size - 1)) | (b == ROM ? cur & 1 : bar[b].type), 4);
        }
    }
    // Memory areas (off is within the area; the wider ones may be off their alignment).
    virtual uint8_t memRead8(int n, uint32_t off) { (void)n; (void)off; return 0xFF; }
    virtual uint16_t memRead16(int n, uint32_t off) { return uint16_t(memRead8(n, off) | (memRead8(n, off + 1) << 8)); }
    virtual uint32_t memRead32(int n, uint32_t off) { return memRead16(n, off) | (uint32_t(memRead16(n, off + 2)) << 16); }
    virtual void memWrite8(int n, uint32_t off, uint8_t v) { (void)n; (void)off; (void)v; }
    virtual void memWrite16(int n, uint32_t off, uint16_t v) { memWrite8(n, off, uint8_t(v)); memWrite8(n, off + 1, uint8_t(v >> 8)); }
    virtual void memWrite32(int n, uint32_t off, uint32_t v) { memWrite16(n, off, uint16_t(v)); memWrite16(n, off + 2, uint16_t(v >> 16)); }
    // The host's memory behind a 4K page of an area (off is its start) when the processor may
    // use it directly, or null. If the answer changes, call PciBus::mapChanged.
    virtual uint8_t* hostPage(int n, uint32_t off, bool write) { (void)n; (void)off; (void)write; return nullptr; }
    // I/O areas, 1, 2 or 4 bytes.
    virtual uint32_t ioRead(int n, uint32_t off, int size) { (void)n; (void)off; (void)size; return 0xFFFFFFFFu; }
    virtual void ioWrite(int n, uint32_t off, uint32_t v, int size) { (void)n; (void)off; (void)v; (void)size; }
    // The device's own registers at power-on (the bus sees to the configuration space).
    virtual void reset() {}
    // Whatever's kept beyond the configuration space.
    virtual void serialize(StateIO& s) { (void)s; }

    void setInt(bool on) { if (on != intx) { intx = on; if (intChanged) intChanged(); } }
};

class PciBus {
public:
    struct Area { uint32_t base, size; PciDevice* dev; int bar; };
    // Called when what's where has changed: the processor's address caches are stale.
    std::function<void()> mapChanged;
    // Called when an interrupt pin or the routing has changed.
    std::function<void()> irqChanged;

    void attach(int dev, int fn, PciDevice* d) {
        slots.push_back({ dev, fn, d, {} });
        memcpy(slots.back().powerOn, d->cfg, 256);
        d->intChanged = [this] { if (irqChanged) irqChanged(); };
        remap();
    }
    void detach(int dev, int fn) {
        for (size_t i = 0; i < slots.size(); i++) if (slots[i].dev == dev && slots[i].fn == fn) { slots.erase(slots.begin() + long(i)); break; }
        remap();
    }
    PciDevice* find(int dev, int fn) const { for (auto& s : slots) if (s.dev == dev && s.fn == fn) return s.d; return nullptr; }

    void reset() {
        address = 0;
        for (auto& s : slots) { memcpy(s.d->cfg, s.powerOn, 256); s.d->intx = false; s.d->reset(); }
        remap();
        if (irqChanged) irqChanged();
    }

    // Configuration mechanism 1: CF8h, and CFCh-CFFh.
    uint32_t address = 0;
    uint32_t dataRead(int port, int size) {
        PciDevice* d = addressed();
        uint32_t all = size == 4 ? 0xFFFFFFFFu : (1u << (8 * size)) - 1;
        return d ? d->cfgRead(int(address & 0xFC) + (port & 3), size) & all : all;
    }
    void dataWrite(int port, uint32_t v, int size) {
        PciDevice* d = addressed();
        if (!d) return;
        int reg = int(address & 0xFC) + (port & 3);
        d->cfgWrite(reg, v, size);
        if (reg < 0x34 && reg + size > 4) remap();
        if (irqChanged && reg >= 0x60 && reg < 0x64) irqChanged();
    }

    const Area* memAt(uint32_t pa) {
        if (lastMem < mem.size() && pa - mem[lastMem].base < mem[lastMem].size) return &mem[lastMem];
        for (size_t i = 0; i < mem.size(); i++) if (pa - mem[i].base < mem[i].size) { lastMem = i; return &mem[i]; }
        return nullptr;
    }
    const Area* ioAt(uint16_t port) const { for (auto& a : io) if (port - a.base < a.size) return &a; return nullptr; }

    // The levels of the four PIRQ lines: a slot's pins are spread over them, as on Intel's boards.
    unsigned pirqs() const {
        unsigned m = 0;
        for (auto& s : slots) if (s.d->intx && s.d->cfg[0x3D]) m |= 1u << ((s.d->cfg[0x3D] - 1 + s.dev - 1) & 3);
        return m;
    }

    // State: every device's configuration (and with whole, what else it has).
    void serialize(StateIO& s, bool whole) {
        for (auto& x : slots) {
            s.raw(x.d->cfg, 256);
            if (whole) { s.v(x.d->intx); x.d->serialize(s); }
        }
        s.v(address);
        if (!s.saving) remap();
    }
    void remap() {
        mem.clear(); io.clear(); lastMem = 0;
        for (auto& s : slots) for (int b = 0; b < 7; b++) {
            uint32_t at = s.d->barBase(b);
            if (!at) continue;
            (b != PciDevice::ROM && (s.d->bar[b].type & 1) ? io : mem).push_back({ at, s.d->bar[b].size, s.d, b });
        }
        if (mapChanged) mapChanged();
    }

private:
    struct Slot { int dev, fn; PciDevice* d; uint8_t powerOn[256]; };
    std::vector<Slot> slots;
    std::vector<Area> mem, io;
    size_t lastMem = 0;
    PciDevice* addressed() const {
        if (!(address & 0x80000000u) || ((address >> 16) & 0xFF)) return nullptr;
        return find(int(address >> 11) & 31, int(address >> 8) & 7);
    }
};
