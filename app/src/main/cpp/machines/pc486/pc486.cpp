// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 486 PC: memory map, I/O decoding, PCI configuration and the run loop.
#include "pc486.h"
#include <algorithm>
#include <cmath>

static constexpr uint32_t BIOS_HIGH = 0xFFFE0000u;

Pc486::Pc486(const uint8_t* roms, size_t romLen) : cpu(this) {
    memset(bios, 0xFF, sizeof bios);
    if (romLen >= sizeof bios) memcpy(bios, roms, sizeof bios);
    vgaRom.assign(0x10000, 0xFF);
    if (romLen > sizeof bios) {
        size_t n = std::min<size_t>(romLen - sizeof bios, vgaRom.size());
        memcpy(vgaRom.data(), roms + sizeof bios, n);
    }
    ram.assign(ramSize, 0);
    dma.memRead = [this](uint32_t a) -> uint8_t { return a < ramSize ? ram[a] : 0xFF; };
    dma.memWrite = [this](uint32_t a, uint8_t v) { if (a < ramSize) ram[a] = v; };
    fdc.dma = &dma;
    sb.dma = &dma;
    nic.net = &net;
    com1.setup(&serial, double(cpuHz));
    for (auto& c : ide) for (auto& d : c.dev) d.kind = IdeDevice::NONE;
    ide[1].dev[0].kind = IdeDevice::CDROM;
    ide[1].dev[0].cd = &cd;
    setupMaps();
    pciSetup();
    hardReset();
}

Pc486::~Pc486() { hd.flush(); }

void Pc486::setupMaps() {
    uint32_t pages = ramSize >> 12;
    rdMap.assign(pages, nullptr);
    wrMap.assign(pages, nullptr);
    for (uint32_t p = 0; p < pages; p++) {
        if (p >= 0xA0 && p < 0xC0) continue;          // VGA
        rdMap[p] = wrMap[p] = &ram[size_t(p) << 12];
    }
    cpu.rdMap = rdMap.data();
    cpu.wrMap = wrMap.data();
    cpu.mapPages = pages;
    cpu.flushTlb();
}

// The VBE bank window goes straight to video memory.
void Pc486::updateBankMap() {
    for (uint32_t p = 0xA0; p < 0xB0; p++) {
        uint8_t* h = vga.bankedPage(p << 12);
        rdMap[p] = wrMap[p] = h;
    }
    vga.bankChanged = false;
    cpu.flushTlb();
}

void Pc486::hardReset() {
    std::fill(ram.begin(), ram.end(), 0);
    memcpy(&ram[0xE0000], bios, sizeof bios);
    cpu.setModel(CpuX86::M486, true);
    cpu.reset();
    for (auto& p : pic) p.reset();
    pic[0].elcr = pic[1].elcr = 0;
    pit.reset();
    dma.reset();
    kbc.reset();
    vga.reset();
    for (auto& c : ide) { c.control = 0; for (auto& d : c.dev) if (d.kind != IdeDevice::NONE) d.reset(); c.updateIrq(); }
    fdc.reset(); fdc.dor = 0;
    sb.reset();
    nic.reset();
    net.reset();
    com1.reset();
    port61 = 0; port92 = 0;
    rtc.powerOn();
    initCmos();
    pitDone = pitNow();
    pendingReset = false;
    updateBankMap();
    syncA20();
}

void Pc486::reset() { hardReset(); }

void Pc486::initCmos() {
    auto& m = rtc.ram;
    for (int i = 0x0E; i < 0x80; i++) m[i] = 0;
    m[0x0A] = 0x26; m[0x0B] = 0x02; m[0x0D] = 0x80;
    m[0x10] = 0x40;                                   // A: 1.44M
    m[0x14] = 0x03;                                   // floppy, FPU, VGA
    m[0x15] = 0x80; m[0x16] = 0x02;                   // 640K base
    uint32_t extKb = std::min<uint32_t>((ramSize >> 10) - 1024, 0xFFFF);
    m[0x17] = m[0x30] = uint8_t(extKb); m[0x18] = m[0x31] = uint8_t(extKb >> 8);
    uint32_t above16 = ramSize > (16u << 20) ? (ramSize - (16u << 20)) >> 16 : 0;
    m[0x34] = uint8_t(above16); m[0x35] = uint8_t(above16 >> 8);
    uint16_t sum = 0;
    for (int i = 0x10; i <= 0x2D; i++) sum = uint16_t(sum + m[i]);
    m[0x2E] = uint8_t(sum >> 8); m[0x2F] = uint8_t(sum);
    rtc.updateTime();
}

void Pc486::syncA20() { cpu.setA20(kbc.a20() || (port92 & 2)); }

// ---------------------------------------------------------------- interrupts

void Pc486::irq(int n, bool level) {
    if (n < 8) pic[0].setLine(n, level);
    else { pic[1].setLine(n - 8, level); updateCascade(); }
}

uint8_t Pc486::inta() {
    int r = pic[0].ack();
    if (r == 2 && (pic[0].lines & 4)) {
        int s = pic[1].ack();
        updateCascade();
        return uint8_t(pic[1].base + s);
    }
    return uint8_t(pic[0].base + r);
}

// ---------------------------------------------------------------- memory

uint32_t Pc486::vgaRomAddr() const {
    const uint8_t* c = pci[3].cfg;
    uint32_t v = uint32_t(c[0x30]) | (uint32_t(c[0x31]) << 8) | (uint32_t(c[0x32]) << 16) | (uint32_t(c[0x33]) << 24);
    if (!(v & 1) || !(c[0x04] & 2)) return 0;
    return v & ~0xFFFFu;
}

uint8_t Pc486::memRead8(uint32_t pa) {
    if (pa >= 0xA0000 && pa < 0xC0000) return vga.memRead(pa);
    if (pa < ramSize) return ram[pa];
    if (pa >= BIOS_HIGH) return bios[pa - BIOS_HIGH];
    uint32_t lfb = vgaLfb();
    if (lfb && (pci[3].cfg[4] & 2) && pa >= lfb && pa - lfb < Vga::VRAM_SIZE) return vga.vram()[pa - lfb];
    uint32_t rom = vgaRomAddr();
    if (rom && pa >= rom && pa - rom < vgaRom.size()) return vgaRom[pa - rom];
    return 0xFF;
}

void Pc486::memWrite8(uint32_t pa, uint8_t v) {
    if (pa >= 0xA0000 && pa < 0xC0000) { vga.memWrite(pa, v); return; }
    if (pa < ramSize) { ram[pa] = v; return; }
    uint32_t lfb = vgaLfb();
    if (lfb && (pci[3].cfg[4] & 2) && pa >= lfb && pa - lfb < Vga::VRAM_SIZE) vga.vram()[pa - lfb] = v;
}

uint8_t* Pc486::hostPage(uint32_t pa, bool write) {
    if (pa >= BIOS_HIGH) return write ? nullptr : bios + (pa - BIOS_HIGH);
    uint32_t lfb = vgaLfb();
    if (lfb && (pci[3].cfg[4] & 2) && pa >= lfb && pa - lfb < Vga::VRAM_SIZE) return vga.vram() + (pa - lfb);
    return nullptr;
}

// ---------------------------------------------------------------- PCI

int Pc486::pciIndex(int dev, int fn) const {
    if (dev == 0 && fn == 0) return 0;
    if (dev == 1 && fn == 0) return 1;
    if (dev == 1 && fn == 1) return 2;
    if (dev == 2 && fn == 0) return 3;
    return -1;
}

void Pc486::pciSetup() {
    for (auto& f : pci) { memset(f.cfg, 0, 256); memset(f.wmask, 0, 256); for (auto& b : f.barSize) b = 0; f.present = true; }
    auto ids = [](PciFn& f, uint16_t ven, uint16_t dev, uint8_t rev, uint8_t cls, uint8_t sub, uint8_t prog, uint8_t hdr) {
        f.cfg[0] = uint8_t(ven); f.cfg[1] = uint8_t(ven >> 8); f.cfg[2] = uint8_t(dev); f.cfg[3] = uint8_t(dev >> 8);
        f.cfg[8] = rev; f.cfg[9] = prog; f.cfg[0x0A] = sub; f.cfg[0x0B] = cls; f.cfg[0x0E] = hdr;
        f.wmask[4] = 0xFF; f.wmask[5] = 0x07; f.wmask[0x0C] = 0xFF; f.wmask[0x0D] = 0xFF; f.wmask[0x3C] = 0xFF;
        for (int i = 0x40; i < 0x100; i++) f.wmask[i] = 0xFF;
    };
    // 0:0.0 Intel 440FX host bridge
    ids(pci[0], 0x8086, 0x1237, 0x02, 0x06, 0x00, 0x00, 0x00);
    pci[0].cfg[4] = 0x06;
    // 0:1.0 PIIX3 ISA bridge
    ids(pci[1], 0x8086, 0x7000, 0x00, 0x06, 0x01, 0x00, 0x80);
    pci[1].cfg[4] = 0x07;
    pci[1].cfg[0x60] = pci[1].cfg[0x61] = pci[1].cfg[0x62] = pci[1].cfg[0x63] = 0x80;
    // 0:1.1 PIIX3 IDE (legacy ports, bus master registers in BAR4)
    ids(pci[2], 0x8086, 0x7010, 0x00, 0x01, 0x01, 0x80, 0x00);
    pci[2].cfg[4] = 0x01;
    pci[2].barSize[4] = 16;
    pci[2].cfg[0x20] = 0x01;
    pci[2].cfg[0x40] = 0x00; pci[2].cfg[0x41] = 0x80; pci[2].cfg[0x42] = 0x00; pci[2].cfg[0x43] = 0x80;
    for (int i = 0x10; i < 0x28; i++) pci[2].wmask[i] = 0xFF;
    // 0:2.0 Bochs/QEMU standard VGA
    ids(pci[3], 0x1234, 0x1111, 0x02, 0x03, 0x00, 0x00, 0x00);
    pci[3].cfg[0x2C] = 0xF4; pci[3].cfg[0x2D] = 0x1A; pci[3].cfg[0x2E] = 0x00; pci[3].cfg[0x2F] = 0x11;
    pci[3].barSize[0] = Vga::VRAM_SIZE;
    pci[3].cfg[0x10] = 0x08;
    pci[3].barSize[6] = 0x10000;
    for (int i = 0x10; i < 0x28; i++) pci[3].wmask[i] = 0xFF;
    for (int i = 0x30; i < 0x34; i++) pci[3].wmask[i] = 0xFF;
}

uint32_t Pc486::pciRead(int idx, int reg, int size) {
    uint32_t v = 0;
    for (int i = 0; i < size; i++) v |= uint32_t(pci[idx].cfg[(reg + i) & 0xFF]) << (8 * i);
    return v;
}

void Pc486::pciWrite(int idx, int reg, uint32_t v, int size) {
    PciFn& f = pci[idx];
    for (int i = 0; i < size; i++) {
        int r = (reg + i) & 0xFF;
        uint8_t m = f.wmask[r];
        f.cfg[r] = uint8_t((f.cfg[r] & ~m) | (uint8_t(v >> (8 * i)) & m));
    }
    // BARs: keep the size alignment and type bits.
    for (int b = 0; b < 7; b++) {
        if (!f.barSize[b]) continue;
        int off = b < 6 ? 0x10 + b * 4 : 0x30;
        if (reg > off + 3 || reg + size <= off) continue;
        uint32_t cur = uint32_t(f.cfg[off]) | (uint32_t(f.cfg[off + 1]) << 8) | (uint32_t(f.cfg[off + 2]) << 16) | (uint32_t(f.cfg[off + 3]) << 24);
        uint32_t nv;
        if (b == 6) nv = (cur & ~(f.barSize[b] - 1) & ~0x7FEu) | (cur & 1);
        else if (idx == 2) nv = (cur & ~(f.barSize[b] - 1)) | 1;          // I/O BAR
        else nv = (cur & ~(f.barSize[b] - 1)) | 0x08;                   // prefetchable memory
        for (int i = 0; i < 4; i++) f.cfg[off + i] = uint8_t(nv >> (8 * i));
    }
    if (idx == 1) {
        // PIRQ routing, nothing else to do: PCI devices here use legacy IRQs.
    }
}

// ---------------------------------------------------------------- I/O

uint8_t Pc486::in8(uint16_t port) {
    if (port < 0x10 || (port >= 0xC0 && port < 0xE0)) return dma.read(port);
    switch (port) {
    case 0x20: case 0x21: return pic[0].read(port & 1);
    case 0xA0: case 0xA1: { uint8_t v = pic[1].read(port & 1); updateCascade(); return v; }
    case 0x40: case 0x41: case 0x42: return pit.read(port & 3, pitNow());
    case 0x43: return 0xFF;
    case 0x60: { uint8_t v = kbc.readData(); irq(1, kbc.irq1); irq(12, kbc.irq12); return v; }
    case 0x64: return kbc.status();
    case 0x61: {
        uint64_t refresh = now * 1000000 / uint64_t(cpuHz) / 15;
        return uint8_t((port61 & 0x0F) | ((refresh & 1) ? 0x10 : 0) | (pit.out(2, pitNow()) ? 0x20 : 0));
    }
    case 0x70: case 0x71: { uint8_t v = rtc.read(port); irq(8, rtc.irqLine); return v; }
    case 0x92: return uint8_t(port92 | (kbc.a20() ? 2 : 0));
    case 0x201: {
        // Game port: axes time out after a delay set by the stick position.
        double t = double(now) / double(cpuHz);
        static double fired = 0;
        (void)fired;
        uint8_t v = 0xF0;
        if (joy & JOY_FIRE) v &= ~0x10;
        if (joy & 0x20) v &= ~0x20;
        double us = (t - 0) * 1e6;
        (void)us;
        return v;
    }
    case 0x402: return 0xE9;
    case 0x4D0: return pic[0].elcr;
    case 0x4D1: return pic[1].elcr;
    case 0x510: return uint8_t(cfgKey);
    case 0x511: {
        std::vector<uint8_t> item = cfgItem(cfgKey);
        return cfgPos < item.size() ? item[cfgPos++] : 0;
    }
    }
    if (port >= 0x80 && port < 0x90) return dma.readPage(port);
    if (port >= 0x1F0 && port <= 0x1F7) { uint8_t v = port == 0x1F0 ? uint8_t(ide[0].readData16()) : ide[0].read(port & 7); irq(14, ide[0].irqLine); return v; }
    if (port >= 0x170 && port <= 0x177) { uint8_t v = port == 0x170 ? uint8_t(ide[1].readData16()) : ide[1].read(port & 7); irq(15, ide[1].irqLine); return v; }
    if (port == 0x3F6) return ide[0].readAlt();
    if (port == 0x376) return ide[1].readAlt();
    if ((port >= 0x3F0 && port <= 0x3F5) || port == 0x3F7) { uint8_t v = fdc.read(port & 7); irq(6, fdc.irqLine); return v; }
    if ((port >= 0x3C0 && port <= 0x3DF) || (port >= 0x3B0 && port <= 0x3BF)) {
        if (port == 0x3DA || port == 0x3BA) {
            vga.beamFrac = cyclesPerLine > 0 ? double(now - lineStart) / cyclesPerLine : 0;
        }
        return vga.in(port);
    }
    if (port == 0x1CE || port == 0x1CF) return uint8_t(in16(port & ~1));
    if (port >= 0x220 && port <= 0x22F) { uint8_t v = sb.read(port - 0x220); irq(5, sb.irqLine); return v; }
    if (port >= 0x300 && port <= 0x31F) {
        int r = port - 0x300;
        uint8_t v;
        if (r < 0x10) v = nic.read(r);
        else if (r < 0x18) v = uint8_t(nic.readData(false));
        else { nic.reset(); v = 0; }
        irq(Ne2000::IRQ, nic.irqLine);
        return v;
    }
    if (port >= 0x388 && port <= 0x38B) return sb.opl.status();
    if (port >= 0x3F8 && port <= 0x3FF) { uint8_t v = com1.read(port & 7); irq(4, com1.irq()); return v; }
    // LPT1, with the printer on it: not busy, selected, paper, no error
    if (port == 0x378) return lptData;
    // ...and ACK (bit 6) low once after each byte, which SeaBIOS's INT 17h waits for
    if (port == 0x379) { if (lptAck) { lptAck = false; return 0x98; } return 0xD8; }
    if (port == 0x37A) return uint8_t(lptCtrl | 0xE0);
    if (port >= 0xCFC && port <= 0xCFF) {
        if (!(pciAddr & 0x80000000u) || ((pciAddr >> 16) & 0xFF)) return 0xFF;
        int idx = pciIndex((pciAddr >> 11) & 31, (pciAddr >> 8) & 7);
        if (idx < 0) return 0xFF;
        return uint8_t(pciRead(idx, int((pciAddr & 0xFC) + (port & 3)), 1));
    }
    if (port >= 0xCF8 && port <= 0xCFB) return uint8_t(pciAddr >> (8 * (port & 3)));
    // PIIX IDE bus-master registers (present, idle).
    return 0xFF;
}

uint16_t Pc486::in16(uint16_t port) {
    if (port == 0x1F0) { uint16_t v = ide[0].readData16(); irq(14, ide[0].irqLine); return v; }
    if (port == 0x170) { uint16_t v = ide[1].readData16(); irq(15, ide[1].irqLine); return v; }
    if (port == 0x1CE) return vga.dispiIndex;
    if (port == 0x1CF) return vga.dispiRead();
    if (port >= 0x310 && port < 0x318) { uint16_t v = nic.readData(true); irq(Ne2000::IRQ, nic.irqLine); return v; }
    if (port >= 0xCFC && port <= 0xCFE) {
        if (!(pciAddr & 0x80000000u) || ((pciAddr >> 16) & 0xFF)) return 0xFFFF;
        int idx = pciIndex((pciAddr >> 11) & 31, (pciAddr >> 8) & 7);
        if (idx < 0) return 0xFFFF;
        return uint16_t(pciRead(idx, int((pciAddr & 0xFC) + (port & 3)), 2));
    }
    return uint16_t(in8(port) | (in8(uint16_t(port + 1)) << 8));
}

uint32_t Pc486::in32(uint16_t port) {
    if (port == 0x1F0) { uint32_t a = ide[0].readData16(); uint32_t b = ide[0].readData16(); irq(14, ide[0].irqLine); return a | (b << 16); }
    if (port == 0x170) { uint32_t a = ide[1].readData16(); uint32_t b = ide[1].readData16(); irq(15, ide[1].irqLine); return a | (b << 16); }
    if (port == 0xCF8) return pciAddr;
    if (port == 0xCFC) {
        if (!(pciAddr & 0x80000000u) || ((pciAddr >> 16) & 0xFF)) return 0xFFFFFFFFu;
        int idx = pciIndex((pciAddr >> 11) & 31, (pciAddr >> 8) & 7);
        if (idx < 0) return 0xFFFFFFFFu;
        return pciRead(idx, int(pciAddr & 0xFC), 4);
    }
    return in16(port) | (uint32_t(in16(uint16_t(port + 2))) << 16);
}

void Pc486::out8(uint16_t port, uint8_t v) {
    if (port < 0x10 || (port >= 0xC0 && port < 0xE0)) { dma.write(port, v); return; }
    switch (port) {
    case 0x20: case 0x21: pic[0].write(port & 1, v); return;
    case 0xA0: case 0xA1: pic[1].write(port & 1, v); updateCascade(); return;
    case 0x40: case 0x41: case 0x42: case 0x43: pit.write(port & 3, v, pitNow()); return;
    case 0x60: kbc.writeData(v); irq(1, kbc.irq1); irq(12, kbc.irq12); syncA20(); if (kbc.resetRequest) pendingReset = true; return;
    case 0x64: kbc.writeCmd(v); irq(1, kbc.irq1); irq(12, kbc.irq12); syncA20(); if (kbc.resetRequest) pendingReset = true; return;
    case 0x61: port61 = v; pit.setGate(2, v & 1, pitNow()); return;
    case 0x70: case 0x71: rtc.write(port, v); return;
    case 0x80: postCode = v; return;
    case 0x92:
        port92 = v & 0x02;
        syncA20();
        if (v & 1) pendingReset = true;
        return;
    case 0x201: return;
    case 0x402: case 0xE9:
        if (debugOut.size() < 1000000) debugOut += char(v);
        return;
    case 0x4D0: pic[0].elcr = v & 0xF8; return;
    case 0x4D1: pic[1].elcr = v & 0xDE; return;
    case 0x510: cfgKey = v; cfgPos = 0; return;
    case 0x511: return;
    }
    if (port >= 0x80 && port < 0x90) { dma.writePage(port, v); return; }
    if (port >= 0x1F0 && port <= 0x1F7) { if (port == 0x1F0) ide[0].writeData16(v); else ide[0].write(port & 7, v); irq(14, ide[0].irqLine); return; }
    if (port >= 0x170 && port <= 0x177) { if (port == 0x170) ide[1].writeData16(v); else ide[1].write(port & 7, v); irq(15, ide[1].irqLine); return; }
    if (port == 0x3F6) { ide[0].writeControl(v); irq(14, ide[0].irqLine); return; }
    if (port == 0x376) { ide[1].writeControl(v); irq(15, ide[1].irqLine); return; }
    if ((port >= 0x3F0 && port <= 0x3F5) || port == 0x3F7) { fdc.write(port & 7, v); irq(6, fdc.irqLine); return; }
    if ((port >= 0x3C0 && port <= 0x3DF) || (port >= 0x3B0 && port <= 0x3BF)) { vga.out(port, v); return; }
    if (port == 0x1CE || port == 0x1CF) { out16(port & ~1, uint16_t(port & 1 ? v << 8 : v)); return; }
    if (port >= 0x220 && port <= 0x22F) { sb.write(port - 0x220, v); irq(5, sb.irqLine); return; }
    if (port >= 0x300 && port <= 0x31F) {
        int r = port - 0x300;
        if (r < 0x10) nic.write(r, v);
        else if (r < 0x18) nic.writeData(v, false);
        irq(Ne2000::IRQ, nic.irqLine);
        return;
    }
    if (port >= 0x388 && port <= 0x38B) { sb.oplWrite(!(port & 1), (port >> 1) & 1, v); return; }
    if (port >= 0x3F8 && port <= 0x3FF) { com1.write(port & 7, v); irq(4, com1.irq()); return; }
    if (port == 0x378) { lptData = v; return; }
    if (port == 0x37A) { if ((v & 1) && !(lptCtrl & 1)) { printer.put(lptData); lptAck = true; } lptCtrl = v & 0x1F; return; }   // the strobe prints
    if (port >= 0xCFC && port <= 0xCFF) {
        if (!(pciAddr & 0x80000000u) || ((pciAddr >> 16) & 0xFF)) return;
        int idx = pciIndex((pciAddr >> 11) & 31, (pciAddr >> 8) & 7);
        if (idx >= 0) pciWrite(idx, int((pciAddr & 0xFC) + (port & 3)), v, 1);
        return;
    }
    if (port >= 0xCF8 && port <= 0xCFB) {
        // Byte writes to CF9 are the PIIX reset control register.
        if (port == 0xCF9) { if (v & 4) pendingReset = true; return; }
        return;
    }
}

void Pc486::out16(uint16_t port, uint16_t v) {
    if (port == 0x510) { cfgKey = v; cfgPos = 0; return; }
    if (port == 0x1F0) { ide[0].writeData16(v); irq(14, ide[0].irqLine); return; }
    if (port == 0x170) { ide[1].writeData16(v); irq(15, ide[1].irqLine); return; }
    if (port == 0x1CE) { vga.dispiIndex = v; return; }
    if (port >= 0x310 && port < 0x318) { nic.writeData(v, true); irq(Ne2000::IRQ, nic.irqLine); return; }
    if (port == 0x1CF) { vga.dispiWrite(v); if (vga.bankChanged) updateBankMap(); return; }
    if (port >= 0xCFC && port <= 0xCFE) {
        if (!(pciAddr & 0x80000000u) || ((pciAddr >> 16) & 0xFF)) return;
        int idx = pciIndex((pciAddr >> 11) & 31, (pciAddr >> 8) & 7);
        if (idx >= 0) pciWrite(idx, int((pciAddr & 0xFC) + (port & 3)), v, 2);
        return;
    }
    out8(port, uint8_t(v)); out8(uint16_t(port + 1), uint8_t(v >> 8));
}

void Pc486::out32(uint16_t port, uint32_t v) {
    if (port == 0x1F0) { ide[0].writeData16(uint16_t(v)); ide[0].writeData16(uint16_t(v >> 16)); irq(14, ide[0].irqLine); return; }
    if (port == 0x170) { ide[1].writeData16(uint16_t(v)); ide[1].writeData16(uint16_t(v >> 16)); irq(15, ide[1].irqLine); return; }
    if (port == 0xCF8) { pciAddr = v; return; }
    if (port == 0xCFC) {
        if (!(pciAddr & 0x80000000u) || ((pciAddr >> 16) & 0xFF)) return;
        int idx = pciIndex((pciAddr >> 11) & 31, (pciAddr >> 8) & 7);
        if (idx >= 0) pciWrite(idx, int(pciAddr & 0xFC), v, 4);
        return;
    }
    out16(port, uint16_t(v)); out16(uint16_t(port + 2), uint16_t(v >> 16));
}

// ---------------------------------------------------------------- fw_cfg

static void be32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 3; i >= 0; i--) v.push_back(uint8_t(x >> (8 * i))); }
static void be16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); }

std::vector<uint8_t> Pc486::cfgItem(uint16_t key) const {
    static const char* files[] = { "bootorder", "etc/boot-menu-wait" };
    auto file = [&](int i) -> std::vector<uint8_t> {
        if (i == 0) {
            std::string cd = "/pci@i0cf8/ide@1,1/drive@1/disk@0\n", hdp = "/pci@i0cf8/ide@1,1/drive@0/disk@0\n", fd = "/isa/fdc@03f0/floppy@0\n";
            std::string s = bootCdFirst ? cd + hdp + fd : fd + hdp + cd;
            return std::vector<uint8_t>(s.begin(), s.end());
        }
        return { 0xE8, 0x03 };     // 1000 ms
    };
    std::vector<uint8_t> v;
    switch (key) {
    case 0x0000: return { 'Q', 'E', 'M', 'U' };
    case 0x0001: return { 1, 0, 0, 0 };
    case 0x0005: return { 1, 0 };
    case 0x0019:
        be32(v, 2);
        for (int i = 0; i < 2; i++) {
            be32(v, uint32_t(file(i).size()));
            be16(v, uint16_t(0x20 + i));
            be16(v, 0);
            char name[56] = {};
            strncpy(name, files[i], 55);
            v.insert(v.end(), name, name + 56);
        }
        return v;
    case 0x0020: return file(0);
    case 0x0021: return file(1);
    }
    return v;
}

// ---------------------------------------------------------------- run loop

void Pc486::runCycles(uint64_t until) {
    while (now < until) {
        uint64_t target = until;
        uint64_t pn = pitNow();
        uint64_t e = pit.nextEdge(0, pn);
        if (e) {
            uint64_t c = uint64_t(double(pn + e) / pitPerCycle) + 1;
            if (c < target) target = c;
        }
        if (target <= now) target = now + 1;
        while (now < target) {
            if (cpu.halted && !cpu.nmiPending && !((cpu.eflags & CpuX86::IF) && intr())) { now = target; break; }
            now += uint64_t(cpu.step());
            if (pendingReset) {
                // Keyboard controller, port 92h or a triple fault: reset the CPU.
                pendingReset = false;
                cpu.reset();
                kbc.resetRequest = false;
                port92 &= ~1;
                syncA20();
            }
        }
        uint64_t pn2 = pitNow();
        if (pit.edges(0, pitDone, pn2) > 0) { irq(0, true); irq(0, false); }
        pitDone = pn2;
    }
}

int16_t Pc486::mixSample() {
    int32_t l = 0, r = 0;
    sb.mix(l, r);
    int32_t cd[2] = { 0, 0 };
    ide[1].cdAudio(cd, 1);
    int cdl = sb.mixer[0x36] >> 3, cdr = sb.mixer[0x37] >> 3;
    l += cd[0] * cdl / 31; r += cd[1] * cdr / 31;
    double v = (l + r) * 0.5;
    // PC speaker
    bool on = (port61 & 2) != 0;
    if (on) {
        bool out = (port61 & 1) ? pit.out(2, pitNow()) : true;
        v += out ? 6000 : -6000;
    }
    // DC block
    double y = v - dcIn + 0.995 * dcOut;
    dcIn = v; dcOut = y;
    if (y > 32767) y = 32767; if (y < -32768) y = -32768;
    return int16_t(y);
}

int Pc486::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    pitPerCycle = Pit8254::HZ / double(cpuHz);
    vga.beginFrame();
    int lines = vga.totalLines;
    cyclesPerLine = double(cpuHz) * vga.lineSeconds;
    frameSeconds = vga.lineSeconds * lines;
    int samples = 0;
    double lineUs = vga.lineSeconds * 1e6;
    double cycAcc = 0;
    for (int y = 0; y < lines; y++) {
        vga.beamLine = y;
        lineStart = now;
        vga.renderLine(y);
        cycAcc += cyclesPerLine;
        uint64_t n = uint64_t(cycAcc);
        cycAcc -= double(n);
        runCycles(now + n);
        // Devices
        kbc.tick(int(lineUs + 0.5), vga.lineSeconds);
        irq(1, kbc.irq1); irq(12, kbc.irq12);
        fdc.tick(int(lineUs + 0.5)); irq(6, fdc.irqLine);
        sb.tick(vga.lineSeconds);
        if (rtc.advance(vga.lineSeconds)) rtc.irqLine = true;
        irq(8, rtc.irqLine);
        com1.tick(int(n)); irq(4, com1.irq());
        sampleAcc += Machine::SAMPLE_RATE * vga.lineSeconds;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            int16_t s = mixSample();
            if (samples < maxSamples) audio[samples++] = s;
        }
        irq(5, sb.irqLine);
        if ((y & 15) == 0) { nic.poll(); irq(Ne2000::IRQ, nic.irqLine); }
        if (vga.bankChanged) updateBankMap();
        if (!pendingType.empty() && --typeDelay <= 0) {
            typeDelay = 600;
        }
    }
    // Hand over the picture (sized as the host was told; it learns the new size next).
    int w = std::min(curW, vga.outW), h = std::min(curH, vga.outH);
    for (int y = 0; y < curH; y++) {
        uint32_t* dst = pixels + size_t(y) * curW;
        if (y < h) {
            memcpy(dst, &vga.fb[size_t(y) * vga.outW], size_t(w) * 4);
            if (w < curW) std::fill(dst + w, dst + curW, 0xFF000000u);
        } else std::fill(dst, dst + curW, 0xFF000000u);
    }
    curW = vga.outW; curH = vga.outH; curAspect = vga.aspect;
    return samples;
}

// ---------------------------------------------------------------- media

bool Pc486::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    int c, h, s;
    if (Fdc82077::geometry(len, c, h, s) && ext != "iso") {
        fdc.insert(0, data, len);
        if (autoStart) hardReset();
        return true;
    }
    if (ext == "iso") {
        err = "Open CD images from a file";
        return false;
    }
    if (len >= 1u << 20 && len % 512 == 0) {
        std::vector<uint8_t> v(data, data + len);
        hd.fromMemory(std::move(v));
        IdeDevice& d = ide[0].dev[0];
        d.kind = IdeDevice::DISK; d.disk = &hd;
        d.sectors = hd.size / 512; d.heads = 16; d.spt = 63; d.cyls = uint32_t(d.sectors / (16 * 63));
        d.reset();
        if (autoStart) hardReset();
        return true;
    }
    err = "Not a disk image this PC knows";
    return false;
}

int Pc486::attachHardDiskFile(const std::string& path) {
    hd.flush();
    if (!hd.open(path, true)) return 1;
    IdeDevice& d = ide[0].dev[0];
    d.kind = IdeDevice::DISK; d.disk = &hd;
    d.sectors = hd.size / 512; d.heads = 16; d.spt = 63;
    d.cyls = uint32_t(std::min<uint64_t>(d.sectors / (16 * 63), 16383));
    d.reset();
    hardReset();
    return 0;
}

int Pc486::flushHardDiskFile(const std::string& path) {
    (void)path;
    return hd.flush() ? 0 : 1;
}

void Pc486::removeHardDisk() {
    hd.flush();
    hd.close();
    ide[0].dev[0].kind = IdeDevice::NONE;
    ide[0].dev[0].disk = nullptr;
}

int Pc486::attachCdFile(const std::string& path, std::string& err) {
    std::string lower = path;
    for (auto& ch : lower) ch = char(tolower(ch));
    bool ok;
    if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".cue") == 0) ok = cd.openCue(path, err);
    else { ok = cd.openIso(path); if (!ok) err = "Can't open the CD image"; }
    ide[1].dev[0].mediaChanged = true;
    return ok ? 0 : 1;
}

void Pc486::ejectCd() { cd.clear(); ide[1].dev[0].mediaChanged = true; }

// ---------------------------------------------------------------- options, state

void Pc486::setOption(int id, int value) {
    if (id == OPT_MODEL || id == OPT_CPU_KHZ) {
        int mhz = id == OPT_MODEL ? value : value / 1000;
        if (mhz < 16) mhz = 66;
        if (mhz > 200) mhz = 200;
        cpuHz = int64_t(mhz) * 1000000;
        com1.setup(&serial, double(cpuHz));
    }
    if (id == OPT_BOOT_CD) bootCdFirst = value != 0;
    if (id == OPT_RAM_MB) {
        uint32_t mb = uint32_t(value < 4 ? 4 : value > 256 ? 256 : value);
        if ((mb << 20) != ramSize) {
            ramSize = mb << 20;
            ram.assign(ramSize, 0);
            setupMaps();
            hardReset();
        }
    }
}

int Pc486::getOption(int id) const {
    switch (id) {
    case OPT_MODEL: return int(cpuHz / 1000000);
    case OPT_CPU_KHZ: return int(cpuHz / 1000);
    case OPT_DISK_LOADED: return fdc.drives[0].present() ? 1 : 0;
    case OPT_DISK_MODIFIED: return fdc.drives[0].dirty ? 1 : 0;
    case OPT_HD_MODIFIED: return hd.dirty ? 1 : 0;
    case OPT_DRIVE_BUSY: return (fdc.dor & 0x10) ? 1 : 0;
    case OPT_BOOT_CD: return bootCdFirst ? 1 : 0;
    case OPT_LEDS: return ((kbc.leds >> 1) & 1) | (((kbc.leds >> 2) & 1) << 1) | ((kbc.leds & 1) << 2);   // Num, Caps, Scroll
    case OPT_RAM_MB: return int(ramSize >> 20);
    }
    return 0;
}


void Pc486::typeForTest(const std::string& s) {
    static const char* row = nullptr; (void)row;
    for (char ch : s) {
        int code = 0; bool shift = false;
        const char* l1 = "1234567890-=";
        const char* q = "qwertyuiop[]";
        const char* a = "asdfghjkl;'";
        const char* z = "zxcvbnm,./";
        char c = ch;
        if (c >= 'A' && c <= 'Z') { shift = true; c = char(c - 'A' + 'a'); }
        if (c == ':') { shift = true; c = ';'; }
        if (c == '"') { shift = true; c = '\''; }
        if (c == '*') { shift = true; c = '8'; }
        if (c == '>') { shift = true; c = '.'; }
        if (c == '_') { shift = true; c = '-'; }
        if (c == '\\') code = 0x2B;
        const char* p;
        if ((p = strchr(l1, c)) && c) code = 0x02 + int(p - l1);
        else if ((p = strchr(q, c)) && c) code = 0x10 + int(p - q);
        else if ((p = strchr(a, c)) && c) code = 0x1E + int(p - a);
        else if ((p = strchr(z, c)) && c) code = 0x2C + int(p - z);
        else if (c == ' ') code = 0x39;
        else if (c == '\n') code = 0x1C;
        if (!code) continue;
        if (shift) kbc.key(0x2A, true);
        kbc.key(code, true); kbc.key(code, false);
        if (shift) kbc.key(0x2A, false);
    }
}
