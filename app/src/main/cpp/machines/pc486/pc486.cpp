// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 486 PC: memory map, I/O decoding, PCI configuration and the run loop.
#include "pc486.h"
#include <algorithm>
#include <chrono>
#include <cmath>

static constexpr uint32_t BIOS_HIGH = 0xFFFE0000u;

Pc486::Ram::~Ram() { free(block); }

bool Pc486::Ram::alloc(uint32_t size) {
    free(block);
    block = calloc(size_t(size) + 4096, 1);
    p = block ? reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(block) + 4095) & ~uintptr_t(4095)) : nullptr;
    return p != nullptr;
}

Pc486::Pc486(const uint8_t* roms, size_t romLen, Board b)
    : board(b), cpu(this), vgaCard(b == BOARD_P5 ? new Cirrus() : new Vga()), vga(*vgaCard), cirrus(b == BOARD_P5 ? static_cast<Cirrus*>(vgaCard.get()) : nullptr), idePci(ide) {
    memset(bios, 0xFF, sizeof bios);
    if (romLen >= sizeof bios) memcpy(bios, roms, sizeof bios);
    vgaRom.assign(0x10000, 0xFF);
    if (romLen > sizeof bios) {
        size_t n = std::min<size_t>(romLen - sizeof bios, vgaRom.size());
        memcpy(vgaRom.data(), roms + sizeof bios, n);
    }
    dma.memRead = [this](uint32_t a, uint8_t* p, uint32_t n) { dmaRead(a, p, n); };
    dma.memWrite = [this](uint32_t a, const uint8_t* p, uint32_t n) { dmaWrite(a, p, n); };
    fdc.dma = &dma;
    sb.dma = &dma;
    nic.net = &net;
    for (int i = 0; i < 2; i++) {
        for (auto& d : ide[i].dev) d.kind = IdeDevice::NONE;
        ide[i].canDma = board == BOARD_P5;
        ide[i].memRead = dma.memRead;
        ide[i].memWrite = dma.memWrite;
        ide[i].dmaReady = [this, i](int us) { ideEvent[i] = cycleNow() + uint64_t(us) * uint64_t(cpuHz / 1000000); sliceStop = true; };
    }
    ide[1].dev[0].kind = IdeDevice::CDROM;
    ide[1].dev[0].cd = &cd;
    if (cirrus) videoPci.reset(new CirrusPci(*cirrus, vgaRom, videoMoved));
    else videoPci.reset(new VgaPci(vga, vgaRom));
    if (board == BOARD_P5) {
        cpu.stopFlag = &sliceStop;
        onRamWritten = [this](uint32_t pa, uint32_t n) { cpu.ramWritten(pa, n); };
        cpu.useJit(true);
    }
    pci.attach(0, 0, &host);
    pci.attach(1, 0, &isa);
    pci.attach(1, 1, &idePci);
    pci.attach(2, 0, videoPci.get());
    pci.mapChanged = [this] { cpu.flushTlb(); };
    pci.irqChanged = [this] { routePci(); };
    if (board == BOARD_P5) host.shadowChanged = [this] { updateShadowMap(); };
    setClock(board == BOARD_P5 ? 233000000 : 66000000);
    setRam(board == BOARD_P5 ? 64u << 20 : 32u << 20);
    hardReset();
}

// The 3D card goes in or out while the power's off.
void Pc486::fitVoodoo() {
    const bool on = board == BOARD_P5 && voodooOn;
    if (on == (voodoo != nullptr)) return;
    if (on) {
        voodoo.reset(new VoodooPci());
        voodoo->card.clock = [this] { return double(cycleNow()) / double(cpuHz); };
        // The bus is held while the card can't answer: the clock and the devices go on, the processor doesn't.
        voodoo->card.hold = [this](double s) { uint64_t n = uint64_t(s * double(cpuHz)) + 1; now += n; cpu.totalCycles += n; sliceStop = true; };
        pci.attach(3, 0, voodoo.get());
    } else {
        pci.detach(3, 0);
        voodoo.reset();
    }
}

Pc486::~Pc486() { hd.flush(); }

// Fit this much memory (less, if the host hasn't got it), empty.
void Pc486::setRam(uint32_t bytes) {
    while (!ram.alloc(bytes) && bytes > (8u << 20)) bytes /= 2;
    ramSize = bytes;
    setupMaps();
}

void Pc486::setupMaps() {
    uint32_t pages = ramSize >> 12;
    rdMap.assign(pages, nullptr);
    wrMap.assign(pages, nullptr);
    for (uint32_t p = 0; p < pages; p++) {
        if (p >= 0xA0 && p < 0xC0) continue;          // VGA
        rdMap[p] = wrMap[p] = ram.p + (size_t(p) << 12);
    }
    cpu.rdMap = rdMap.data();
    cpu.wrMap = wrMap.data();
    cpu.mapPages = pages;
    updateShadowMap();
}

// C0000-FFFFF on the Pentium board: RAM or ROM, as the host bridge's PAM registers say.
void Pc486::updateShadowMap() {
    if (board == BOARD_P5) {
        shadowRd = shadowWr = 0;
        for (uint32_t i = 0; i < 64; i++) {
            uint32_t pa = 0xC0000 + (i << 12);
            int m = host.pam(pa);
            if (m & 1) shadowRd |= 1ull << i;
            if (m & 2) shadowWr |= 1ull << i;
            rdMap[pa >> 12] = m & 1 ? ram.p + pa : pa >= 0xE0000 ? bios + (pa - 0xE0000) : nullptr;
            wrMap[pa >> 12] = m & 2 ? ram.p + pa : nullptr;
        }
        ramWritten(0xC0000, 0x40000);        // what's there may have changed
    }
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

// Power-on: memory cleared, everything reset.
void Pc486::hardReset() {
    fitVoodoo();
    setRam(ramSize);
    ramWritten(0, ramSize);
    cpu.setModel(board == BOARD_P5 ? CpuX86::M586 : CpuX86::M486, true);
    rtc.powerOn();
    initCmos();
    resetDevices();
}

// The reset line: all of the devices and the processor; memory and the CMOS keep what they hold.
void Pc486::resetDevices() {
    memcpy(ram.p + 0xE0000, bios, sizeof bios);
    cpu.reset();
    for (auto& p : pic) { p.reset(); p.elcr = 0; p.lines = 0; }
    isaLines = pciLines = 0;
    pit.reset();
    dma.reset();
    kbc.reset();
    vga.reset();
    pci.reset();
    for (int i = 0; i < 2; i++) {
        ide[i].resetBus();
        ideEvent[i] = NEVER;
        for (auto& d : ide[i].dev) if (d.kind != IdeDevice::NONE) d.reset();
        ide[i].updateIrq();
    }
    fdc.reset(); fdc.dor = 0; fdc.rate = 0;            // (SeaBIOS takes it that the rate is 500K at power-on)
    sb.reset();
    nic.reset();
    net.reset();
    com1.reset();
    port61 = 0; port92 = 0;
    pitDone = pitNow();
    findPitEvent();
    pendingReset = RESET_NONE;
    updateShadowMap();
    updateBankMap();
    syncA20();
}

void Pc486::reset() { hardReset(); }

// A reset the program asked for. The keyboard controller, port 92h and a triple fault reset
// just the processor; port CF9h the whole board (as does everything on the Pentium's chipset
// when it's that that's written).
void Pc486::softReset() {
    if (pendingReset == RESET_BOARD && board == BOARD_P5) { resetDevices(); return; }
    pendingReset = RESET_NONE;
    cpu.reset();
    kbc.resetRequest = false;
    port92 &= ~1;
    syncA20();
}

void Pc486::initCmos() {
    auto& m = rtc.ram;
    for (int i = 0x0E; i < 0x80; i++) m[i] = 0;
    m[0x0A] = 0x26; m[0x0B] = 0x02; m[0x0D] = 0x80;
    m[0x14] = 0x03;                                   // floppy, FPU, VGA
    m[0x15] = 0x80; m[0x16] = 0x02;                   // 640K base
    uint32_t extKb = std::min<uint32_t>((ramSize >> 10) - 1024, 0xFFFF);
    m[0x17] = m[0x30] = uint8_t(extKb); m[0x18] = m[0x31] = uint8_t(extKb >> 8);
    uint32_t above16 = ramSize > (16u << 20) ? (ramSize - (16u << 20)) >> 16 : 0;
    m[0x34] = uint8_t(above16); m[0x35] = uint8_t(above16 >> 8);
    setFloppyType();
    rtc.updateTime();
}

// Drive A in the CMOS: 1.44 MB, or what the disk in it needs. The BIOS looks at power-on.
void Pc486::setFloppyType() {
    auto& m = rtc.ram;
    m[0x10] = uint8_t(fdc.cmosType(0) << 4);
    uint16_t sum = 0;
    for (int i = 0x10; i <= 0x2D; i++) sum = uint16_t(sum + m[i]);
    m[0x2E] = uint8_t(sum >> 8); m[0x2F] = uint8_t(sum);
}

void Pc486::syncA20() { cpu.setA20(kbc.a20() || (port92 & 2)); }

// ---------------------------------------------------------------- interrupts

void Pc486::irq(int n, bool level) {
    uint16_t m = uint16_t(isaLines & ~(1u << n)) | uint16_t(level ? 1u << n : 0);
    isaLines = m;
    setLine(n);
}

// The sound card's interrupt moves when its mixer says so, and might land on the network card's.
void Pc486::sbIrq() {
    int n = sb.irqNumber();
    if (n != sbIrqNo) { int old = sbIrqNo; sbIrqNo = n; irq(old, old == Ne2000::IRQ && nic.irqLine); }
    irq(n, sb.irqLine || (n == Ne2000::IRQ && nic.irqLine));
}

void Pc486::nicIrq() { irq(Ne2000::IRQ, nic.irqLine || (sbIrqNo == Ne2000::IRQ && sb.irqLine)); }

void Pc486::setLine(int n) {
    bool level = ((isaLines | pciLines) >> n) & 1;
    if (n < 8) pic[0].setLine(n, level);
    else { pic[1].setLine(n - 8, level); updateCascade(); }
    if (level && intr()) sliceStop = true;
}

// The PCI interrupt pins, through the PIIX3's routing, to the interrupt controllers.
void Pc486::routePci() {
    uint16_t m = uint16_t(isa.irqs(pci.pirqs())), diff = m ^ pciLines;
    pciLines = m;
    for (int n = 0; diff; n++, diff >>= 1) if (diff & 1) setLine(n);
}

uint8_t Pc486::inta() {
    int r = pic[0].ack();
    if (r == 2 && (pic[0].lines & 4)) {
        int s = pic[1].ack();
        pic[0].setLine(2, false);            // INT drops with the acknowledge; another request raises it again
        updateCascade();
        return uint8_t(pic[1].base + s);
    }
    return uint8_t(pic[0].base + r);
}

// ---------------------------------------------------------------- memory

uint8_t Pc486::memRead8(uint32_t pa) {
    if (pa < 0x100000 && pa >= 0xA0000) {
        if (pa < 0xC0000) { uint8_t v = vga.memRead(pa); if (vga.bankChanged) updateBankMap(); return v; }
        if (!((shadowRd >> ((pa - 0xC0000) >> 12)) & 1)) return pa >= 0xE0000 ? bios[pa - 0xE0000] : 0xFF;
    }
    if (pa < ramSize) return ram.p[pa];
    if (pa >= BIOS_HIGH) return bios[pa - BIOS_HIGH];
    if (const PciBus::Area* a = pci.memAt(pa)) return a->dev->memRead8(a->bar, pa - a->base);
    return 0xFF;
}

uint16_t Pc486::memRead16(uint32_t pa) {
    if (cirrus && pa >= 0xA0000 && pa < 0xBFFFF) { uint16_t v = cirrus->memRead16(pa); if (vga.bankChanged) updateBankMap(); return v; }
    if (pa >= ramSize && pa < BIOS_HIGH)
        if (const PciBus::Area* a = pci.memAt(pa)) if (pa - a->base <= a->size - 2) return a->dev->memRead16(a->bar, pa - a->base);
    return uint16_t(memRead8(pa) | (memRead8(pa + 1) << 8));
}

uint32_t Pc486::memRead32(uint32_t pa) {
    if (cirrus && pa >= 0xA0000 && pa < 0xBFFFD) { uint32_t v = cirrus->memRead32(pa); if (vga.bankChanged) updateBankMap(); return v; }
    if (pa >= ramSize && pa < BIOS_HIGH)
        if (const PciBus::Area* a = pci.memAt(pa)) if (pa - a->base <= a->size - 4) return a->dev->memRead32(a->bar, pa - a->base);
    return memRead16(pa) | (uint32_t(memRead16(pa + 2)) << 16);
}

void Pc486::memWrite16(uint32_t pa, uint16_t v) {
    if (cirrus && pa >= 0xA0000 && pa < 0xBFFFF) { cirrus->memWrite16(pa, v); if (vga.bankChanged) updateBankMap(); return; }
    if (pa >= ramSize && pa < BIOS_HIGH)
        if (const PciBus::Area* a = pci.memAt(pa)) if (pa - a->base <= a->size - 2) { a->dev->memWrite16(a->bar, pa - a->base, v); return; }
    memWrite8(pa, uint8_t(v)); memWrite8(pa + 1, uint8_t(v >> 8));
}

void Pc486::memWrite32(uint32_t pa, uint32_t v) {
    if (cirrus && pa >= 0xA0000 && pa < 0xBFFFD) { cirrus->memWrite32(pa, v); if (vga.bankChanged) updateBankMap(); return; }
    if (pa >= ramSize && pa < BIOS_HIGH)
        if (const PciBus::Area* a = pci.memAt(pa)) if (pa - a->base <= a->size - 4) { a->dev->memWrite32(a->bar, pa - a->base, v); return; }
    memWrite16(pa, uint16_t(v)); memWrite16(pa + 2, uint16_t(v >> 16));
}

// A device reading and writing memory (DMA). Everything a device writes into
// RAM comes through here, and so through ramWritten().
void Pc486::dmaRead(uint32_t pa, uint8_t* to, uint32_t n) {
    if (uint64_t(pa) + n <= ramSize && (pa >= 0x100000 || uint64_t(pa) + n <= 0xA0000)) { memcpy(to, ram.p + pa, n); return; }
    for (uint32_t i = 0; i < n; i++) to[i] = memRead8(pa + i);
}

void Pc486::dmaWrite(uint32_t pa, const uint8_t* from, uint32_t n) {
    if (!n) return;
    if (uint64_t(pa) + n <= ramSize && (pa >= 0x100000 || uint64_t(pa) + n <= 0xA0000)) {
        memcpy(ram.p + pa, from, n);
        ramWritten(pa, n);
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        memWrite8(pa + i, from[i]);
        if (pa + i < ramSize) ramWritten(pa + i, 1);
    }
}

void Pc486::memWrite8(uint32_t pa, uint8_t v) {
    if (pa < 0x100000 && pa >= 0xA0000) {
        if (pa < 0xC0000) { vga.memWrite(pa, v); if (vga.bankChanged) updateBankMap(); return; }
        if (!((shadowWr >> ((pa - 0xC0000) >> 12)) & 1)) return;
    }
    if (pa < ramSize) { ram.p[pa] = v; return; }
    if (const PciBus::Area* a = pci.memAt(pa)) a->dev->memWrite8(a->bar, pa - a->base, v);
}

uint8_t* Pc486::hostPage(uint32_t pa, bool write) {
    if (pa >= BIOS_HIGH) return write ? nullptr : bios + (pa - BIOS_HIGH);
    const PciBus::Area* a = pci.memAt(pa);
    return a && a->size >= 4096 ? a->dev->hostPage(a->bar, pa - a->base, write) : nullptr;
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
        uint64_t t = pitNow();               // bit 4 turns over with each memory refresh, 15 us apart
        return uint8_t((port61 & 0x0F) | (((t / 18) & 1) ? 0x10 : 0) | (pit.out(2, t) ? 0x20 : 0));
    }
    case 0x70: case 0x71: { uint8_t v = rtc.read(port); irq(8, rtc.irqLine); return v; }
    case 0x92: return uint8_t(port92 | (kbc.a20() ? 2 : 0));
    case 0x201: return joyRead();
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
            vga.beamFrac = cyclesPerLine > 0 ? double(cycleNow() - lineStart) / cyclesPerLine : 0;
        }
        return vga.in(port);
    }
    if (port == 0x1CE || port == 0x1CF) return uint8_t(in16(port & ~1));
    if (port >= 0x220 && port <= 0x22F) { uint8_t v = sb.read(port - 0x220); sbIrq(); return v; }
    if (port >= 0x300 && port <= 0x31F) {
        int r = port - 0x300;
        uint8_t v;
        if (r < 0x10) v = nic.read(r);
        else if (r < 0x18) v = uint8_t(nic.readData(false));
        else { nic.reset(); v = 0; }
        nicIrq();
        return v;
    }
    if (port == 0x330 || port == 0x331) return sb.mpuRead(port & 1);
    if (port >= 0x388 && port <= 0x38B) return sb.opl.status();
    if (port >= 0x3F8 && port <= 0x3FF) { uint8_t v = com1.read(port & 7); irq(4, com1.irq()); return v; }
    // LPT1, with the printer on it: not busy, selected, paper, no error
    if (port == 0x378) return lptData;
    // ...and ACK (bit 6) low once after each byte, which SeaBIOS's INT 17h waits for
    if (port == 0x379) { if (lptAck) { lptAck = false; return 0x98; } return 0xD8; }
    if (port == 0x37A) return uint8_t(lptCtrl | 0xE0);
    if (port >= 0xCFC && port <= 0xCFF) return uint8_t(pci.dataRead(port, 1));
    if (port >= 0xCF8 && port <= 0xCFB) return uint8_t(pci.address >> (8 * (port & 3)));
    if (const PciBus::Area* a = pci.ioAt(port)) return uint8_t(a->dev->ioRead(a->bar, port - a->base, 1));
    return 0xFF;
}

uint16_t Pc486::in16(uint16_t port) {
    if (port == 0x1F0) { uint16_t v = ide[0].readData16(); irq(14, ide[0].irqLine); return v; }
    if (port == 0x170) { uint16_t v = ide[1].readData16(); irq(15, ide[1].irqLine); return v; }
    if (port == 0x1CE) return vga.dispiIndex;
    if (port == 0x1CF) return vga.dispiRead();
    if (port >= 0x310 && port < 0x318) { uint16_t v = nic.readData(true); nicIrq(); return v; }
    if (port >= 0xCFC && port <= 0xCFE) return uint16_t(pci.dataRead(port, 2));
    if (const PciBus::Area* a = pci.ioAt(port)) return uint16_t(a->dev->ioRead(a->bar, port - a->base, 2));
    return uint16_t(in8(port) | (in8(uint16_t(port + 1)) << 8));
}

uint32_t Pc486::in32(uint16_t port) {
    if (port == 0x1F0) { uint32_t a = ide[0].readData16(); uint32_t b = ide[0].readData16(); irq(14, ide[0].irqLine); return a | (b << 16); }
    if (port == 0x170) { uint32_t a = ide[1].readData16(); uint32_t b = ide[1].readData16(); irq(15, ide[1].irqLine); return a | (b << 16); }
    if (port == 0xCF8) return pci.address;
    if (port == 0xCFC) return pci.dataRead(port, 4);
    if (const PciBus::Area* a = pci.ioAt(port)) return a->dev->ioRead(a->bar, port - a->base, 4);
    return in16(port) | (uint32_t(in16(uint16_t(port + 2))) << 16);
}

void Pc486::out8(uint16_t port, uint8_t v) {
    if (port < 0x10 || (port >= 0xC0 && port < 0xE0)) { dma.write(port, v); return; }
    switch (port) {
    case 0x20: case 0x21: pic[0].write(port & 1, v); sliceStop = true; return;
    case 0xA0: case 0xA1: pic[1].write(port & 1, v); updateCascade(); sliceStop = true; return;
    case 0x40: case 0x41: case 0x42: case 0x43: {
        uint64_t t = pitNow();
        if (pit.edges(0, pitDone, t) > 0) { irq(0, true); irq(0, false); }     // one that's just due isn't lost
        pitDone = t;
        pit.write(port & 3, v, t);
        findPitEvent();
        sliceStop = true;
        return;
    }
    case 0x60: kbc.writeData(v); irq(1, kbc.irq1); irq(12, kbc.irq12); syncA20(); if (kbc.resetRequest) askReset(RESET_CPU); return;
    case 0x64: kbc.writeCmd(v); irq(1, kbc.irq1); irq(12, kbc.irq12); syncA20(); if (kbc.resetRequest) askReset(RESET_CPU); return;
    case 0x61: port61 = v; pit.setGate(2, v & 1, pitNow()); return;
    case 0x70: case 0x71: rtc.write(port, v); return;
    case 0x80: postCode = v; return;
    case 0x92:
        port92 = v & 0x02;
        syncA20();
        if (v & 1) askReset(RESET_CPU);
        return;
    case 0x201: joyFire(); return;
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
    if ((port >= 0x3C0 && port <= 0x3DF) || (port >= 0x3B0 && port <= 0x3BF)) { vga.out(port, v); if (vga.bankChanged) updateBankMap(); return; }
    if (port == 0x1CE || port == 0x1CF) { out16(port & ~1, uint16_t(port & 1 ? v << 8 : v)); return; }
    if (port >= 0x220 && port <= 0x22F) { sb.write(port - 0x220, v); sbIrq(); return; }
    if (port >= 0x300 && port <= 0x31F) {
        int r = port - 0x300;
        if (r < 0x10) nic.write(r, v);
        else if (r < 0x18) nic.writeData(v, false);
        nicIrq();
        return;
    }
    if (port == 0x330 || port == 0x331) { sb.mpuWrite(port & 1, v); return; }
    if (port >= 0x388 && port <= 0x38B) { sb.oplWrite(!(port & 1), (port >> 1) & 1, v); return; }
    if (port >= 0x3F8 && port <= 0x3FF) { com1.write(port & 7, v); irq(4, com1.irq()); return; }
    if (port == 0x378) { lptData = v; return; }
    if (port == 0x37A) { if ((v & 1) && !(lptCtrl & 1)) { printer.put(lptData); lptAck = true; } lptCtrl = v & 0x1F; return; }   // the strobe prints
    if (port >= 0xCFC && port <= 0xCFF) { pci.dataWrite(port, v, 1); return; }
    if (port >= 0xCF8 && port <= 0xCFB) {
        // Byte writes to CF9 are the PIIX reset control register.
        if (port == 0xCF9 && (v & 4)) askReset(RESET_BOARD);
        return;
    }
    if (const PciBus::Area* a = pci.ioAt(port)) { a->dev->ioWrite(a->bar, port - a->base, v, 1); return; }
}

void Pc486::out16(uint16_t port, uint16_t v) {
    if (port == 0x510) { cfgKey = v; cfgPos = 0; return; }
    if (port == 0x1F0) { ide[0].writeData16(v); irq(14, ide[0].irqLine); return; }
    if (port == 0x170) { ide[1].writeData16(v); irq(15, ide[1].irqLine); return; }
    if (port == 0x1CE) { vga.dispiIndex = v; return; }
    if (port >= 0x310 && port < 0x318) { nic.writeData(v, true); nicIrq(); return; }
    if (port == 0x1CF) { vga.dispiWrite(v); if (vga.bankChanged) updateBankMap(); return; }
    if (port >= 0xCFC && port <= 0xCFE) { pci.dataWrite(port, v, 2); return; }
    if (const PciBus::Area* a = pci.ioAt(port)) { a->dev->ioWrite(a->bar, port - a->base, v, 2); return; }
    out8(port, uint8_t(v)); out8(uint16_t(port + 1), uint8_t(v >> 8));
}

void Pc486::out32(uint16_t port, uint32_t v) {
    if (port == 0x1F0) { ide[0].writeData16(uint16_t(v)); ide[0].writeData16(uint16_t(v >> 16)); irq(14, ide[0].irqLine); return; }
    if (port == 0x170) { ide[1].writeData16(uint16_t(v)); ide[1].writeData16(uint16_t(v >> 16)); irq(15, ide[1].irqLine); return; }
    if (port == 0xCF8) { pci.address = v; return; }
    if (port == 0xCFC) { pci.dataWrite(port, v, 4); return; }
    if (const PciBus::Area* a = pci.ioAt(port)) { a->dev->ioWrite(a->bar, port - a->base, v, 4); return; }
    out16(port, uint16_t(v)); out16(uint16_t(port + 2), uint16_t(v >> 16));
}

// ---------------------------------------------------------------- fw_cfg

static void be32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 3; i >= 0; i--) v.push_back(uint8_t(x >> (8 * i))); }
static void be16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); }

std::vector<uint8_t> Pc486::cfgItem(uint16_t key) const {
    static const char* files[] = { "bootorder", "etc/boot-menu-wait" };
    auto file = [&](int i) -> std::vector<uint8_t> {
        if (i == 0) {
            std::string cd = "/pci@i0cf8/ide@1,1/drive@1/disk@0\n", hdp = "/pci@i0cf8/ide@1,1/drive@0/disk@0\n", fd = "/pci@i0cf8/isa@1/fdc@03f0/floppy@0\n";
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

void Pc486::setClock(int64_t hz) {
    pitRebase();
    cpuHz = hz;
    pitStep = uint64_t(Pit8254::HZ / double(hz) * double(1ull << PIT_BITS));
    com1.setup(&serial, double(hz));
    findPitEvent();
}

// Bring the 8254's clock up to now (at least every frame, so the sum in pitNow() can't overflow).
void Pc486::pitRebase() {
    uint64_t f = pitFrac + (now - pitAt) * pitStep;
    pitBase += f >> PIT_BITS;
    pitFrac = f & ((1ull << PIT_BITS) - 1);
    pitAt = now;
}

// The first cycle at which channel 0's next edge will have happened.
void Pc486::findPitEvent() {
    uint64_t t = pitNow(), e = pit.nextEdge(0, t);
    if (!e) { pitEvent = NEVER; return; }
    uint64_t ticks = t + e - pitBase;        // the counter goes to 65536, so this is small
    pitEvent = pitAt + ((ticks << PIT_BITS) - pitFrac + pitStep - 1) / pitStep;
}

void Pc486::runEvents() {
    if (now >= pitEvent) {
        pitRebase();
        if (pit.edges(0, pitDone, pitBase) > 0) { irq(0, true); irq(0, false); }
        pitDone = pitBase;
        findPitEvent();
    }
    for (int i = 0; i < 2; i++) {
        if (now < ideEvent[i]) continue;
        ideEvent[i] = NEVER;
        ide[i].runDma();
        irq(14 + i, ide[i].irqLine);
    }
}

// The processor, up to a cycle or until something wants attention.
void Pc486::runSlice(uint64_t until) {
    sliceStop = false;
    if (cpu.jitOn()) {
        const uint64_t want = std::min<uint64_t>(until - now, 1u << 22);
        if (cpuShare >= 256) { now += uint64_t(cpu.run(int(want))); return; }
        // This device can't keep up: fewer clocks' work in the same time.
        const uint64_t used = uint64_t(cpu.run(std::max(1, int(want * unsigned(cpuShare) / 256)))), t = used * 256 / unsigned(cpuShare);
        now += t;
        cpu.totalCycles += t - used;
        return;
    }
    do {
        int n = cpu.step();
        if (cpuShare < 256) { const uint64_t t = uint64_t(n) * 256 / unsigned(cpuShare); cpu.totalCycles += t - uint64_t(n); n = int(t); }
        now += uint64_t(n);
    } while (now < until && !sliceStop && !cpu.halted);
}

void Pc486::runCycles(uint64_t until) {
    while (now < until) {
        uint64_t target = std::min(until, nextEvent());
        if (target > now) {
            if (cpu.halted && !cpu.nmiPending && !((cpu.eflags & CpuX86::IF) && intr())) {
                cpu.totalCycles += target - now;         // asleep until something happens: no work at all
                now = target;
            } else runSlice(target);
        }
        if (pendingReset != RESET_NONE) softReset();
        runEvents();
    }
}

// The game port's one-shots run for 24.2 us and 11 us for each kilohm of the stick's pots (0-100K).
void Pc486::joyFire() {
    auto us = [&](int low, int high) { return joy & low ? 24 : joy & high ? 1124 : 574; };
    uint64_t t = cycleNow(), mhz = uint64_t(cpuHz / 1000000);
    joyUntil[0] = t + uint64_t(us(JOY_LEFT, JOY_RIGHT)) * mhz;
    joyUntil[1] = t + uint64_t(us(JOY_UP, JOY_DOWN)) * mhz;
}

uint8_t Pc486::joyRead() const {
    uint64_t t = cycleNow();
    // The second stick isn't there (its one-shots never end); the buttons are low when pressed.
    return uint8_t((t < joyUntil[0] ? 1 : 0) | (t < joyUntil[1] ? 2 : 0) | 0x0C | (~joy & 0xF0));
}

int16_t Pc486::mixSample() {
    int32_t l = 0, r = 0;
    sb.mix(l, r);
    int32_t cd[2] = { 0, 0 };
    ide[1].cdAudio(cd, 1);
    // CD audio comes in through the sound card's mixer: its volume, its switch and the master volume.
    int cdl = sb.mixer[0x3C] & 4 ? sb.mixer[0x36] >> 3 : 0, cdr = sb.mixer[0x3C] & 2 ? sb.mixer[0x37] >> 3 : 0;
    l += cd[0] * cdl / 31 * (sb.mixer[0x30] >> 3) / 31; r += cd[1] * cdr / 31 * (sb.mixer[0x31] >> 3) / 31;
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
    y = std::max(-32768.0, std::min(32767.0, y));
    return int16_t(y);
}

// Keep to about three quarters of the host's time: when translated code can't go
// at the chosen speed the processor gets slower, not the clock, video and sound.
void Pc486::pace(double took) {
    hostLoad += (took / frameSeconds - hostLoad) * 0.1;
    if (hostLoad > 0.80) cpuShare = std::max(24, cpuShare - cpuShare / 24 - 1);
    else if (hostLoad < 0.65 && cpuShare < 256) cpuShare = std::min(256, cpuShare + 1 + cpuShare / 64);
}

int Pc486::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    const auto began = std::chrono::steady_clock::now();
    pitRebase();
    // While the 3D card has the monitor a frame is one of its own, up to its next
    // retrace (when it swaps buffers), whatever the VGA behind it is doing.
    const bool on3d = voodoo && voodoo->card.active();
    double until3d = 0;
    if (on3d) { until3d = voodoo->card.nextRetrace() * double(cpuHz); frameSeconds = 1 / voodoo->card.refreshHz(); }
    else vgaLine = 0;
    int samples = 0;
    double lineUs = 0;
    double cycAcc = 0;
    uint64_t lineEnd = now;              // the beam keeps time, whatever an instruction overruns by
    for (int count = 1;; count++) {
        const int y = vgaLine;
        if (y == 0 || count == 1) {
            if (y == 0) vga.beginFrame();
            cyclesPerLine = double(cpuHz) * vga.lineSeconds;
            lineUs = vga.lineSeconds * 1e6;
            if (!on3d) frameSeconds = vga.lineSeconds * vga.totalLines;
        }
        vga.beamLine = y;
        lineStart = now;
        vga.renderLine(y);
        cycAcc += cyclesPerLine;
        uint64_t n = uint64_t(cycAcc);
        cycAcc -= double(n);
        runCycles(lineEnd += n);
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
        sbIrq();
        if ((y & 15) == 0) { nic.poll(); nicIrq(); }
        if (vga.bankChanged) updateBankMap();
        if (!pendingType.empty() && --typeDelay <= 0) {
            typeDelay = 600;
        }
        if (++vgaLine >= vga.totalLines) { vgaLine = 0; if (!on3d) break; }
        if (on3d && (double(now) >= until3d || count >= 4000)) break;
    }
    // Hand over the picture (sized as the host was told; it learns the new size next).
    const uint32_t* pic = vga.fb.data();
    int pw = vga.outW, ph = vga.outH;
    double pa = vga.aspect;
    if (voodoo && voodoo->card.active()) {       // the monitor's cable goes through the 3D card
        if (voodooPic.empty()) voodooPic.resize(1024 * 1024);
        voodoo->card.render(voodooPic.data(), pw, ph);
        pic = voodooPic.data(); pa = pw && ph ? 4.0 * ph / (3.0 * pw) : 1;
    }
    int w = std::min(curW, pw), h = std::min(curH, ph);
    for (int y = 0; y < curH; y++) {
        uint32_t* dst = pixels + size_t(y) * curW;
        if (y < h) {
            memcpy(dst, pic + size_t(y) * size_t(pw), size_t(w) * 4);
            if (w < curW) std::fill(dst + w, dst + curW, 0xFF000000u);
        } else std::fill(dst, dst + curW, 0xFF000000u);
    }
    curW = pw; curH = ph; curAspect = pa;
    if (board == BOARD_P5 && paced) pace(std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
    return samples;
}

// ---------------------------------------------------------------- media

bool Pc486::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    int c, h, s;
    if (Fdc82077::geometry(len, c, h, s) && ext != "iso") {
        fdc.insert(0, data, len);
        setFloppyType();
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
        if (board == BOARD_P5) mhz = mhz < 75 ? 233 : std::min(mhz, 233);
        else {
            if (mhz < 16) mhz = 66;
            if (mhz > 200) mhz = 200;
        }
        setClock(int64_t(mhz) * 1000000);
    }
    if (id == OPT_BOOT_CD) bootCdFirst = value != 0;
    if (id == OPT_VOODOO) voodooOn = value != 0;
    if (id == OPT_RAM_MB) {
        uint32_t mb = uint32_t(value < 4 ? 4 : value > 256 ? 256 : value);
        if (board == BOARD_P5) { uint32_t fit = 16; while (fit < mb) fit *= 2; mb = fit; }    // 16, 32, 64, 128 or 256
        if ((mb << 20) != ramSize) {
            ramSize = mb << 20;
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
    case OPT_VOODOO: return board == BOARD_P5 ? voodooOn : -1;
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
