// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "imac.h"
#include "../../core/hosttime.h"
#include <algorithm>
#include <ctime>

// Physical addresses
enum : uint32_t { PCI_MEM = 0x80000000u, PCI_IO = 0xF2000000u, FW_PORT = 0xF0000510u, NVRAM_AT = 0xFFF04000u, ROM_AT = 0xFFF00000u, PRD_AT = 0xFFF00000u };
enum { VRAM = 16 << 20, IRQ_VIA = 0x19, IRQ_SCC_B = 0x24, IRQ_SCC_A = 0x25, IRQ_IDE = 0x0D, IRQ_IDE_DMA = 2, IRQ_USB = 0x1C, IRQ_SOUND_OUT = 9, IRQ_NET = 0x1E, DMA_SOUND_OUT = 0x10, DMA_SOUND_IN = 0x12 };
enum { DMA_RUN = 0x8000, DMA_PAUSE = 0x4000, DMA_FLUSH = 0x2000, DMA_WAKE = 0x1000, DMA_DEAD = 0x800, DMA_ACTIVE = 0x400, DMA_BT = 0x100 };
enum { TREQ = 8, TACK = 16, TIP = 32 };          // the VIA's port B, all active low

// Little-endian devices on a big-endian bus
static uint32_t swap(uint32_t v, int size) { return size == 4 ? __builtin_bswap32(v) : size == 2 ? __builtin_bswap16(uint16_t(v)) : v & 0xFF; }
static uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
static uint32_t be32(const uint8_t* p) { return uint32_t(p[3]) | uint32_t(p[2]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[0]) << 24; }
static void put16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }

IMac::IMac(const uint8_t* firmware, size_t len, const uint8_t* driver, size_t driverLen) : elf(firmware, firmware + len) {
    if (driver && driverLen) ndrv.assign(driver, driver + driverLen);
    vram.resize(VRAM); formatNvram();
    ide[0].dev[0].model = "KILOBYTE HARDDISK";
    ide[1].dev[0].kind = IdeDevice::CDROM; ide[1].dev[0].cd = &cd;
    for (int i = 0; i < 2; i++) {
        ide[i].canDma = true;
        ide[i].memRead = [this](uint32_t a, uint8_t* p, uint32_t n) {
            memset(p, 0, n);
            if (a >= PRD_AT) { if (a - PRD_AT + n <= prds.size()) memcpy(p, &prds[a - PRD_AT], n); }
            else if (const uint8_t* q = phys(a, n)) memcpy(p, q, n);
        };
        gem.memory = [this](uint32_t a, uint32_t n) { return phys(a, n); }; gem.written = [this](uint32_t a, uint32_t n) { cpu.ramWritten(a, n); };
        ide[i].memWrite = [this](uint32_t a, const uint8_t* p, uint32_t n) { if (uint8_t* q = phys(a, n)) { memcpy(q, p, n); cpu.ramWritten(a, n); } };
        ide[i].anyByte = true;
        ide[i].dmaReady = [this, i](int t) { ideAt[i] = now() + us(t); soon(); };
    }
    reset();
}

IMac::~IMac() { hd.flush(); }

void IMac::loadFirmware() {
    rom.assign(1 << 20, 0);
    if (elf.size() < 52 || memcmp(elf.data(), "\177ELF\1\2", 6)) { if (elf.size() <= rom.size()) std::copy(elf.begin(), elf.end(), rom.begin()); return; }
    const uint32_t ph = be32(&elf[28]); const int n = elf[44] << 8 | elf[45];
    for (int i = 0; i < n; i++) {
        const size_t p = ph + size_t(i) * 32; if (p + 32 > elf.size()) return;
        const uint32_t off = be32(&elf[p + 4]), at = be32(&elf[p + 12]), size = be32(&elf[p + 16]);
        if (be32(&elf[p]) != 1 || at < ROM_AT || size > rom.size() || at - ROM_AT > rom.size() - size || off > elf.size() || size > elf.size() - off) continue;
        std::copy_n(elf.begin() + off, size, rom.begin() + (at - ROM_AT));
    }
    addSound();
}

void IMac::loadKernel() {
    memset(kernelAt, 0, sizeof kernelAt); if (kernel.size() < 52) return;
    const uint32_t base = 0x01000000; const uint32_t ph = be32(&kernel[28]); const int n = kernel[44] << 8 | kernel[45]; uint32_t end = 0;
    for (int i = 0; i < n; i++) {
        const size_t p = ph + size_t(i) * 32; if (p + 32 > kernel.size()) return;
        const uint32_t off = be32(&kernel[p + 4]), at = base + (be32(&kernel[p + 12]) & 0x0FFFFFFF), size = be32(&kernel[p + 16]);
        uint8_t* q = phys(at, be32(&kernel[p + 20]));
        if (be32(&kernel[p]) != 1 || !q || off > kernel.size() || size > kernel.size() - off) continue;
        memcpy(q, &kernel[off], size); end = std::max(end, at + be32(&kernel[p + 20]));
    }
    if (!end) return;
    const uint32_t rd = (end + 0x10FFF) & ~0xFFFu, args = (rd + uint32_t(ramdisk.size()) + 0xFFF) & ~0xFFFu;
    if (!phys(rd, uint32_t(ramdisk.size()) + 0x2000)) return;
    std::copy(ramdisk.begin(), ramdisk.end(), ram.begin() + rd); memcpy(&ram[args], kernelArgs.c_str(), kernelArgs.size() + 1);
    const uint32_t v[5] = { base, end - base, ramdisk.empty() ? 0 : rd, uint32_t(ramdisk.size()), args }; memcpy(kernelAt, v, sizeof v);
}

// An empty set of Open Firmware variables, and a spare half: CHRP's partitions.
void IMac::formatNvram() {
    memset(nvram, 0, sizeof nvram);
    auto part = [&](int at, int len, uint8_t sig, const char* name) {
        uint8_t* p = nvram + at; p[0] = sig; p[2] = uint8_t(len >> 12); p[3] = uint8_t(len >> 4); memcpy(p + 4, name, std::min<size_t>(strlen(name), 12));
        uint32_t sum = sig; for (int i = 2; i < 16; i++) { sum += p[i]; if (sum > 255) sum -= 255; }
        p[1] = uint8_t(sum);
    };
    part(0, 0xC10, 0x70, "system"); part(0xC10, 0x1000 - 0xC10, 0x7F, "wwwwwwwwwwww"); part(0x1000, 0x1000, 0x5A, "wwwwwwwwwwww");
}

static int64_t macTime() { const time_t t = time(nullptr); return int64_t(t) + hostUtcOffset(t) + 2082844800; }     // seconds since 1904, local time

uint32_t IMac::PciDev::bar(int n) const { return le32(cfg + 0x10 + 4 * n) & ~15u; }

void IMac::reset() {
    ram.assign(size_t(ramMb) << 20, 0); std::fill(vram.begin(), vram.end(), 0);
    loadFirmware(); loadKernel();
    cpu.init(this, ram.data(), uint32_t(ram.size()), uint32_t(cpuKhz) * 1000, TB_HZ);
    auto dev = [](PciDev& d, int slot, uint32_t id, uint32_t cls) {
        d = PciDev{}; d.slot = slot;
        d.cfg[0] = uint8_t(id >> 16); d.cfg[1] = uint8_t(id >> 24); d.cfg[2] = uint8_t(id); d.cfg[3] = uint8_t(id >> 8);
        d.cfg[9] = uint8_t(cls); d.cfg[10] = uint8_t(cls >> 8); d.cfg[11] = uint8_t(cls >> 16);
    };
    dev(bridge, 11, 0x106B001F, 0x060000); dev(agp, 11, 0x106B0020, 0x060000); dev(internal, 14, 0x106B001E, 0x060000);
    dev(macio, 12, 0x106B0022, 0xFF0000); dev(vga, 14, 0x12341111, 0x030000);
    for (PciDev* b : { &bridge, &agp, &internal }) { b->cfg[0x0C] = 8; b->cfg[0x0D] = 0x10; }
    bridge.cfg[0x4B] = 1;                // the piece of memory space it answers for: 80000000
    dev(usbDev, 13, 0x106B003F, 0x0C0310); usbDev.barSize[0] = 0x1000; usbDev.cfg[0x3D] = 1; usbDev.cfg[0x3C] = IRQ_USB; usb.reset(); usb.frameAt = ~0ull; snd.reset();
    dev(netDev, 15, 0x106B0021, 0x020000); netDev.barSize[0] = 0x200000; netDev.cfg[0x3D] = 1; netDev.cfg[0x3C] = IRQ_NET; gem.reset(true);
    macio.barSize[0] = 0x80000;
    vga.barSize[0] = VRAM; vga.cfg[0x10] = 8; vga.barSize[2] = 0x1000; vga.cfg[8] = 2;
    memset(cfgAddr, 0, sizeof cfgAddr); fwData.clear(); fwPos = 0;
    pic.reset(); for (auto& d : dma) d = Dma{};
    for (int i = 0; i < 2; i++) { ide[i].resetBus(); ide[i].dev[0].reset(); ide[i].dev[1].reset(); ideAt[i] = ~0ull; ideTiming[i] = ideIrq[i] = 0; }
    for (auto& c : ide) c.dev[0].mediaChanged = c.dev[1].mediaChanged = false;   // the disc that's in is not news: OpenBIOS gives up when told so
    scc[0] = scc[1] = Scc{}; sccTxPending[0] = sccTxPending[1] = false;
    memset(&via, 0, sizeof via); via.b = cudaLastB = TREQ | TACK | TIP; via.dirb = TACK | TIP;        // (OpenBIOS leaves the directions to us)
    via.l1 = via.l2 = 0xFFFF; via.t1 = via.t2 = viaTicks();
    cudaInLen = cudaInPos = cudaOutLen = 0; srAt = pollAt = ~0ull; autopoll = false; pollMask = 0xFFFF; pollMs = 11;
    clockBase = macTime() - int64_t(now() / (uint64_t(cpuKhz) * 1000));
    kbd = { 2, 2 }; mouse = { 3, 2 }; keys.clear(); mdx = mdy = mbtn = mbtnSent = 0;
    memset(dispi, 0, sizeof dispi); bigEndian = true; memset(pal, 0, sizeof pal); palWrite = palRead = 0; dispW = 640; dispH = 480;
    next = 0;
}

// Start from the CD: when told to, or when there's one in and the hard disk has nothing on it yet (no Apple driver map).
bool IMac::fromCd() const {
    uint8_t b[2] = {};
    return bootCd || (cd.present() && !(hd.present() && hd.read(0, b, 2) && b[0] == 'E' && b[1] == 'R'));
}

// ---------------------------------------------------------------- the firmware's settings (QEMU's fw_cfg, which OpenBIOS reads)

std::vector<uint8_t> IMac::setting(uint16_t key) {
    auto n16 = [](uint32_t v) { return std::vector<uint8_t>{ uint8_t(v), uint8_t(v >> 8) }; };
    auto n32 = [](uint32_t v) { return std::vector<uint8_t>{ uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24) }; };
    switch (key) {
    case 0: return { 'Q', 'E', 'M', 'U' };
    case 1: return n32(1);
    case 3: { auto v = n32(uint32_t(ram.size())); v.resize(8); return v; }
    case 4: return n16(textConsole);
    case 5: case 15: return n16(1);      // processors
    case 6: return n16(1);               // the New World Mac
    case 7: return n32(kernelAt[0]); case 8: return n32(kernelAt[1]); case 9: return n32(kernelAt[4]); case 10: return n32(kernelAt[2]); case 11: return n32(kernelAt[3]);
    case 12: return n16(kernelAt[1] ? 'm' : fromCd() ? 'd' : 'c');
    case 0x19: {                         // the files: how many, then each one's size, key and name
        if (ndrv.empty()) return { 0, 0, 0, 0 };
        std::vector<uint8_t> v{ 0, 0, 0, 1, 0, 0, uint8_t(ndrv.size() >> 8), uint8_t(ndrv.size()), 0, 0x20, 0, 0 };
        const char* s = "ndrv/qemu_vga.ndrv"; v.insert(v.end(), s, s + strlen(s)); v.resize(4 + 64); return v;
    }
    case 0x20: return ndrv;
    case 0x8000: return n16(800); case 0x8001: return n16(600); case 0x8002: return n16(32);
    case 0x8003: return n32(TB_HZ); case 0x8004: return n32(uint32_t(cpuKhz) * 1000); case 0x8009: return n32(100000000);
    case 0x8008: return n32(NVRAM_AT);
    default: return n32(0);
    }
}

// ---------------------------------------------------------------- the bus

const uint8_t* IMac::romAt(uint32_t pa) {
    if (pa >= ROM_AT) return &rom[pa - ROM_AT];
    return memAt(pa);
}
uint8_t* IMac::memAt(uint32_t pa) {
    const uint32_t v = vga.bar(0);
    return v && pa >= v && pa - v < VRAM ? &vram[(pa - v) & ~0xFFFu] : nullptr;
}

IMac::PciDev* IMac::pciAt(int bus, uint32_t addr, uint32_t& reg) {
    const uint32_t a = cfgAddr[bus]; int slot, func = 0;
    if (a & 0x80000000u) { if (a >> 16 & 0x7F) return nullptr; slot = int(a >> 11 & 31); func = int(a >> 8 & 7); reg = (a & 0xFC) | (addr & 3); }
    else if (a & 1) return nullptr;      // another bus: there are none behind these
    else { const uint32_t s = a & 0xFFFFF800u; if (!s) return nullptr; slot = __builtin_ctz(s); func = int(a >> 8 & 7); reg = (a & 0xF8) | (addr & 7); }
    if (func) return nullptr;
    if (bus == 0) return slot == 11 ? &agp : nullptr;
    if (bus == 2) return slot == 14 ? &internal : nullptr;
    return slot == 11 ? &bridge : slot == 12 ? &macio : slot == 13 ? &usbDev : slot == 14 ? &vga : slot == 15 ? &netDev : nullptr;
}

uint32_t IMac::cfgRead(int bus, uint32_t off, int size) {
    uint32_t reg; const PciDev* d = pciAt(bus, off, reg); uint32_t v = 0;
    for (int i = size - 1; i >= 0; i--) v = v << 8 | (d ? d->cfg[(reg + uint32_t(i)) & 0xFF] : 0xFF);
    return v;
}

void IMac::cfgWrite(int bus, uint32_t off, uint32_t v, int size) {
    uint32_t reg; PciDev* d = pciAt(bus, off, reg); if (!d) return;
    for (int i = 0; i < size; i++, v >>= 8) {
        const uint32_t r = (reg + uint32_t(i)) & 0xFF; uint8_t b = uint8_t(v);
        if (r >= 0x10 && r < 0x28) {
            const int n = int(r - 0x10) / 4; const uint32_t s = d->barSize[n], mask = s ? ~(s - 1) : 0; const int sh = 8 * (r & 3);
            const uint8_t m = uint8_t(mask >> sh); d->cfg[r] = uint8_t((b & m) | (d->cfg[r] & ~m & (r & 3 ? 0 : 0x0F)));
        } else if (r == 4 || r == 5 || r == 0x0C || r == 0x0D || r == 0x3C || r >= 0x40) d->cfg[r] = b;
    }
    if (d == &vga) cpu.flushTlb();
}

// How long the processor waits for a device: a microsecond for the VIA, whose own clock is that slow, and some 25 PCI
// clocks for a read of anything else; writes don't wait for an answer.
int IMac::waitFor(uint32_t pa, bool read) const {
    const uint32_t m = macio.bar(0);
    if (m && pa - m >= 0x16000 && pa - m < 0x18000) return cpuKhz / 1000;
    if (pa >= ROM_AT) return 20;
    return read ? cpuKhz / 1300 : cpuKhz / 6600;
}

uint32_t IMac::busRead(uint32_t pa, int size) {
    uint32_t v = 0;
    cpu.charge(waitFor(pa, true));
    if (pa >= ROM_AT) {
        const uint32_t o = pa - ROM_AT;
        if (o >= 0x4000 && o < 0x8000) { for (int i = 0; i < size; i++) v = v << 8 | nvram[(o + uint32_t(i)) >> 1 & 0x1FFF]; return v; }
        for (int i = 0; i < size; i++) v = v << 8 | rom[(o + uint32_t(i)) & 0xFFFFF];
        return v;
    }
    if (pa >= PCI_MEM && pa < 0x90000000u) {
        const uint32_t m = macio.bar(0), g = vga.bar(2), u = usbDev.bar(0);
        if (m && pa - m < 0x80000) v = ioRead(pa - m, size);
        else if (g && pa - g < 0x1000) v = swap(vgaRead(pa - g, size), size);
        else if (const uint32_t e = netDev.bar(0); e && pa - e < 0x200000) { v = swap(gem.read(pa - e), size); lines(); }
        else if (u && pa - u < 0x1000) v = swap(usb.read(pa - u, now(), us(1000)), size);
        else v = 0xFFFFFFFFu;
    } else if (pa >= FW_PORT + 2 && pa < FW_PORT + 6) { for (int i = 0; i < size; i++) { v = v << 8 | (fwPos < fwData.size() ? fwData[fwPos] : 0); fwPos++; } return v; }
    else if (pa >= 0xF0800000u && pa < 0xF5000000u && (pa & 0x01800000u)) {
        const int bus = int(pa >> 25 & 3);
        v = swap(pa & 0x00400000u ? cfgRead(bus, pa & 7, size) : cfgAddr[bus], size);
    } else if (pa >= PCI_IO && pa < PCI_IO + 0x800000) {
        const uint32_t p = pa - PCI_IO;
        if (p >= 0x1CE && p <= 0x1D1) v = swap(p == 0x1CE ? dispiIndex : dispiIndex < 16 ? vgaRead(0x500 + 2u * dispiIndex, 2) : 0, size);
        else if (p >= 0x3C0 && p < 0x3E0) v = vgaPort(int(p));
        else v = 0xFFFFFFFFu;
    } else if (pa >= 0xF8000000u && pa < 0xF8001000u) v = (pa & 0xFFF) == 0 ? 7 : 0;      // UniNorth 1.0
    else if (traceIo) fprintf(stderr, "read %08x size %d at %08x\n", pa, size, cpu.pc);
    return size == 4 ? v : v & ((1u << (8 * size)) - 1);
}

void IMac::busWrite(uint32_t pa, uint32_t v, int size) {
    cpu.charge(waitFor(pa, false));
    if (pa >= ROM_AT) {
        const uint32_t o = pa - ROM_AT;
        if (o >= 0x4000 && o < 0x8000) for (int i = 0; i < size; i++) nvram[(o + uint32_t(i)) >> 1 & 0x1FFF] = uint8_t(v >> (8 * (size - 1 - i)));
        return;
    }
    if (pa >= PCI_MEM && pa < 0x90000000u) {
        const uint32_t m = macio.bar(0), g = vga.bar(2), u = usbDev.bar(0);
        if (m && pa - m < 0x80000) ioWrite(pa - m, v, size);
        else if (g && pa - g < 0x1000) vgaWrite(pa - g, swap(v, size), size);
        else if (const uint32_t e = netDev.bar(0); e && pa - e < 0x200000) { gem.write(pa - e, swap(v, size)); if (gem.listening() && gem.at == ~0ull) { gem.at = now(); soon(); } lines(); }
        else if (u && pa - u < 0x1000) { usb.write(pa - u, swap(v, size), now(), us(1000)); lines(); soon(); }
    } else if (pa == FW_PORT) { fwData = setting(uint16_t(v & 0x3FFF ? v & 0xBFFF : v)); fwPos = 0; }
    else if (pa >= 0xF0800000u && pa < 0xF5000000u && (pa & 0x01800000u)) {
        const int bus = int(pa >> 25 & 3);
        if (pa & 0x00400000u) cfgWrite(bus, pa & 7, swap(v, size), size); else cfgAddr[bus] = swap(v, size);
    } else if (pa >= PCI_IO && pa < PCI_IO + 0x800000) {
        const uint32_t p = pa - PCI_IO;
        if (p == 0x1CE) dispiIndex = uint16_t(swap(v, size)); else if (p == 0x1CF || p == 0x1D0) { if (dispiIndex < 16) vgaWrite(0x500 + 2u * dispiIndex, swap(v, size), 2); }
        else if (p >= 0x3C0 && p < 0x3E0) { const uint32_t x = swap(v, size); for (int i = 0; i < size; i++) vgaPort(int(p) + i, uint8_t(x >> (8 * i))); }
    } else if (traceIo && pa < 0xF8000000u) fprintf(stderr, "write %08x = %08x size %d at %08x\n", pa, v, size, cpu.pc);
}

// ---------------------------------------------------------------- KeyLargo

uint32_t IMac::ioRead(uint32_t o, int size) {
    if (o >= 0x40000) return swap(pic.read(o - 0x40000, picTicks()), size);
    if (o >= 0x20000 && o < 0x22000) {
        const int n = int(o >> 12 & 1), reg = int(o >> 4 & 0xFF); IdeChannel& c = ide[n]; uint32_t v = 0xFFFFFFFFu;
        if (reg == 0) {
            const uint16_t a = c.readData16(); v = __builtin_bswap16(a);
            if (size == 4) v = v << 16 | __builtin_bswap16(c.readData16());
            if (size == 1) v = a & 0xFF;
        } else if (reg < 8) v = c.read(reg);
        else if (reg == 0x16 || reg == 8) v = c.readAlt();
        else if (reg == 0x20) v = swap(ideTiming[n], size);
        else if (reg == 0x30) v = swap(ideIrq[n], size);
        lines(); return v;
    }
    if (o >= 0x16000 && o < 0x18000) { const uint8_t v = viaRead(int(o >> 9 & 15)); lines(); return v * 0x01010101u; }
    if (o >= 0x13000 && o < 0x13040) { const uint8_t v = sccRead(int(o >> 5 & 1), o & 0x10); lines(); return v; }
    if (o >= 0x12000 && o < 0x12010) { const uint8_t v = sccRead(int(o >> 1 & 1), o & 4); lines(); return v; }
    if (o >= 0x8000 && o < 0x9000) return swap(dmaRead(int(o >> 7 & 31), int(o >> 2 & 31)), size);
    if (o >= 0x14000 && o < 0x15000) return swap(snd.read(o & 0xFF0), size);
    if ((o & ~7u) == 0x15038) {          // the 18.432 MHz counter
        const uint64_t t = uint64_t(double(now()) * (18432000.0 / (cpuKhz * 1000.0)));
        return swap(uint32_t(o & 4 ? t >> 32 : t), size);
    }
    if (traceIo && o != 0x38) fprintf(stderr, "KeyLargo read %05x size %d at %08x\n", o, size, cpu.pc);
    return 0;
}

void IMac::ioWrite(uint32_t o, uint32_t v, int size) {
    if (o >= 0x40000) { pic.write(o - 0x40000, swap(v, size), picTicks()); lines(); soon(); return; }
    if (o >= 0x20000 && o < 0x22000) {
        const int n = int(o >> 12 & 1), reg = int(o >> 4 & 0xFF); IdeChannel& c = ide[n];
        if (reg == 0) { if (size == 4) c.writeData16(__builtin_bswap16(uint16_t(v >> 16))); c.writeData16(__builtin_bswap16(uint16_t(v))); }
        else if (reg < 8) c.write(reg, uint8_t(v));
        else if (reg == 0x16 || reg == 8) c.writeControl(uint8_t(v));
        else if (reg == 0x20) ideTiming[n] = swap(v, size);
        else if (reg == 0x30 && (swap(v, size) & 0x80000000u)) ideIrq[n] &= 0x7FFFFFFFu;
        lines(); return;
    }
    if (o >= 0x16000 && o < 0x18000) { viaWrite(int(o >> 9 & 15), uint8_t(v)); lines(); return; }
    if (o >= 0x13000 && o < 0x13040) { sccWrite(int(o >> 5 & 1), o & 0x10, uint8_t(v)); lines(); return; }
    if (o >= 0x12000 && o < 0x12010) { sccWrite(int(o >> 1 & 1), o & 4, uint8_t(v)); lines(); return; }
    if (o >= 0x14000 && o < 0x15000) { snd.write(o & 0xFF0, swap(v, size)); return; }
    if (o >= 0x8000 && o < 0x9000) { dmaWrite(int(o >> 7 & 31), int(o >> 2 & 31), swap(v, size)); lines(); return; }
    if (traceIo) fprintf(stderr, "KeyLargo write %05x = %08x size %d at %08x\n", o, v, size, cpu.pc);
}

void IMac::lines() {
    for (int i = 0; i < 2; i++) {
        pic.set(IRQ_IDE + i, ide[i].irqLine);
        ideIrq[i] = (ideIrq[i] & 0x80000000u) | (ide[i].irqLine ? 0x40000000u : 0);
    }
    pic.set(IRQ_USB, usb.irq());
    pic.set(IRQ_NET, gem.irq());
    pic.set(IRQ_VIA, via.ifr & via.ier & 0x7F);
    for (int c = 0; c < 2; c++) {
        const Scc& s = scc[c]; bool on = false;
        if (scc[1].wr[9] & 8) on = (sccTxPending[c] && (s.wr[1] & 2)) || (c == 1 && !serial.toMachine.empty() && (s.wr[1] & 0x18) && (s.wr[3] & 1));
        pic.set(c ? IRQ_SCC_A : IRQ_SCC_B, on);
    }
    if (pic.out != cpu.irq) cpu.setIrq(pic.out);
}

// ---- DBDMA: lists of commands in memory for each device

uint32_t IMac::dmaRead(int ch, int reg) {
    const Dma& d = dma[ch];
    switch (reg) { case 0: case 1: return d.status; case 3: return d.cmd; case 4: return d.intSel; case 5: return d.brSel; case 6: return d.waitSel; default: return 0; }
}

void IMac::dmaWrite(int ch, int reg, uint32_t v) {
    Dma& d = dma[ch];
    if (reg == 0) {
        const uint32_t mask = v >> 16, val = v & mask;
        d.status = (d.status & ~(mask & (DMA_RUN | DMA_PAUSE | 0xFF))) | (val & (DMA_RUN | DMA_PAUSE | 0xFF));
        if ((mask & DMA_RUN) && !(val & DMA_RUN)) d.status &= ~DMA_DEAD;
        // Told to write back how far it's got, or to stop, while waiting for input that hasn't come: none of it has.
        if (((val & DMA_FLUSH) || !(d.status & DMA_RUN)) && (d.status & DMA_ACTIVE) && ch != 0x16 && ch != 0x1A && ch != DMA_SOUND_IN)
            if (uint8_t* p = phys(d.cmd, 16)) if ((p[3] >> 4) == 2 || (p[3] >> 4) == 3) { put16(p + 12, uint16_t(p[0] | p[1] << 8)); put16(p + 14, d.status); cpu.ramWritten(d.cmd, 16); }
        const bool sound = ch == DMA_SOUND_OUT || ch == DMA_SOUND_IN;
        if (sound && ((val & DMA_FLUSH) || !(d.status & DMA_RUN)) && (d.status & DMA_ACTIVE) && snd.dma[ch == DMA_SOUND_IN].left)
            if (uint8_t* p = phys(d.cmd, 16)) { put16(p + 12, uint16_t(snd.dma[ch == DMA_SOUND_IN].left)); put16(p + 14, d.status); cpu.ramWritten(d.cmd, 16); }
        if ((d.status & DMA_PAUSE) || !(d.status & DMA_RUN)) {
            if (sound) { auto& w = snd.dma[ch == DMA_SOUND_IN]; if (!(d.status & DMA_RUN)) w.left = 0; w.at = ~0ull; }
            d.status &= ~DMA_ACTIVE;
            if (ch == 0x16 || ch == 0x1A) { const int i = ch == 0x1A; ide[i].bmWrite(0, 0, 1); ideAt[i] = ~0ull; }
        } else if ((mask & (DMA_RUN | DMA_PAUSE)) || (val & DMA_WAKE)) { d.status |= DMA_ACTIVE; dmaRun(ch); }
    } else if (reg == 3) { if (!(d.status & DMA_ACTIVE)) d.cmd = v & ~15u; }
    else if (reg == 4) d.intSel = v; else if (reg == 5) d.brSel = v; else if (reg == 6) d.waitSel = v;
}

void IMac::dmaInterrupt(int ch, uint16_t c) {
    const int k = c >> 4 & 3; const bool cond = dmaCond(dma[ch], dma[ch].intSel);
    if (!(k == 3 || (k == 1 && cond) || (k == 2 && !cond))) return;
    if (ch == 0x16 || ch == 0x1A) { const int i = ch == 0x1A; ideIrq[i] |= 0x80000000u; pic.pulse(IRQ_IDE_DMA + i); }
    if (ch == DMA_SOUND_OUT) pic.pulse(IRQ_SOUND_OUT);
    if (ch == DMA_SOUND_IN) pic.pulse(IRQ_SOUND_OUT + 1);
}

// Carry on down the list as far as a transfer that has to wait for its device.
void IMac::dmaRun(int ch) {
    Dma& d = dma[ch];
    for (int guard = 0; guard < 4096 && (d.status & DMA_ACTIVE); guard++) {
        uint8_t* p = phys(d.cmd, 16);
        if (!p) { d.status = (d.status & ~DMA_ACTIVE) | DMA_DEAD; return; }
        const uint16_t c = uint16_t(p[2] | p[3] << 8); const int op = c >> 12;
        if (op == 7) { d.status &= ~DMA_ACTIVE; return; }
        if (op < 4 && (ch == 0x16 || ch == 0x1A)) {
            IdeChannel& i = ide[ch == 0x1A];
            i.bmWrite(0, 0, 1); i.bmWrite(0, op >= 2 ? 9 : 1, 1); return;
        }
        if (op < 4 && (ch == DMA_SOUND_OUT || ch == DMA_SOUND_IN)) {         // at the chip's own pace
            auto& w = snd.dma[ch == DMA_SOUND_IN];
            if (!w.left) { w.addr = le32(p + 4); w.left = uint32_t(p[0] | p[1] << 8); }
            if (w.left >= 4) { if (w.at == ~0ull) w.at = now(); soon(); return; }
            w.left = 0;
        }
        else if (op == 2 || op == 3) return;              // input from the serial ports and so on: it waits, and nothing comes
        if (op == 4 || op == 5) {
            const int n = p[0] & 4 ? 4 : p[0] & 2 ? 2 : 1; const uint32_t a = le32(p + 4);
            if (uint8_t* q = phys(a, uint32_t(n))) { if (op == 4) memcpy(q, p + 8, size_t(n)); else memcpy(p + 8, q, size_t(n)); cpu.ramWritten(a, uint32_t(n)); }
        }
        dmaDone(ch, p);
    }
}

// A command is over: say so in memory, interrupt if it asks for that, and move to the next one.
void IMac::dmaDone(int ch, uint8_t* p) {
    Dma& d = dma[ch]; const uint16_t c = uint16_t(p[2] | p[3] << 8); const int op = c >> 12;
    put16(p + 14, d.status); if (op < 4) put16(p + 12, 0);
    dmaInterrupt(ch, c);
    const int b = c >> 2 & 3; const bool cond = dmaCond(d, d.brSel);
    if ((op < 4 || op == 6) && (b == 3 || (b == 1 && cond) || (b == 2 && !cond))) { d.cmd = le32(p + 8) & ~15u; d.status |= DMA_BT; }
    else { d.status &= ~DMA_BT; d.cmd += 16; }
}

// The next millisecond of sound.
void IMac::soundStep(int recording) {
    const int ch = recording ? DMA_SOUND_IN : DMA_SOUND_OUT;
    Dma& d = dma[ch]; auto& w = snd.dma[recording];
    if (!(d.status & DMA_ACTIVE) || w.left < 4) { w.at = ~0ull; return; }
    const uint32_t n = std::min(w.left / 4, uint32_t(std::max(1, snd.rate() / 1000)));
    static const uint8_t NOTHING[256] = {};
    uint8_t* q = phys(w.addr, n * 4);
    if (!recording) snd.play(q ? q : NOTHING, int(n));
    else if (q) { memset(q, 0, n * 4); cpu.ramWritten(w.addr, n * 4); }
    if (!recording || snd.dma[0].at == ~0ull) snd.frames += n;
    w.addr += n * 4; w.left -= n * 4;
    w.at += uint64_t(n) * uint64_t(cpuKhz) * 1000 / uint64_t(snd.rate());
    if (w.left < 4) {
        w.left = 0;
        if (uint8_t* p = phys(d.cmd, 16)) { dmaDone(ch, p); dmaRun(ch); }
        if (!w.left) w.at = ~0ull;
        lines();
    }
}

// The drive has its data ready: the list's transfers, as far as the one marked last, become its table of memory pieces.
void IMac::ideDma(int i) {
    const int ch = i ? 0x1A : 0x16; Dma& d = dma[ch];
    if (!(d.status & DMA_ACTIVE) || !ide[i].dmaWaiting()) return;
    prds.clear();
    std::vector<uint32_t> used; uint32_t at = d.cmd;
    for (int guard = 0; guard < 8000; guard++) {
        const uint8_t* p = phys(at, 16); if (!p) break;
        const int op = p[3] >> 4; if (op > 3) break;
        used.push_back(at);
        const uint32_t n = uint32_t(p[0] | p[1] << 8);
        if (n) { prds.insert(prds.end(), p + 4, p + 8); prds.insert(prds.end(), { uint8_t(n), uint8_t(n >> 8), 0, 0 }); }
        at += 16;
        if (op & 1) break;
    }
    if (prds.empty()) return;
    prds[prds.size() - 1] = 0x80;
    ide[i].bmWrite(4, PRD_AT, 4);
    ide[i].runDma();
    for (uint32_t a : used) {
        uint8_t* p = phys(a, 16); const uint16_t c = uint16_t(p[2] | p[3] << 8);
        put16(p + 12, 0); put16(p + 14, d.status);
        dmaInterrupt(ch, c);
        const int b = c >> 2 & 3; const bool cond = dmaCond(d, d.brSel);
        d.cmd = b == 3 || (b == 1 && cond) || (b == 2 && !cond) ? le32(p + 8) & ~15u : a + 16;
    }
    dmaRun(ch);
}

// ---------------------------------------------------------------- serial (the parts of an 8530 its drivers use)

uint8_t IMac::sccRead(int ch, bool data) {
    Scc& s = scc[ch];
    if (data) { if (ch != 1 || serial.toMachine.empty()) return 0; const uint8_t b = serial.toMachine.front(); serial.toMachine.pop_front(); return b; }
    const int r = s.ptr; s.ptr = 0;
    const bool rx = ch == 1 && !serial.toMachine.empty();
    switch (r) {
    case 0: return uint8_t(0x2C | (rx ? 1 : 0));                                // ready to send, CTS and DCD
    case 1: return 1;
    case 2: return scc[1].wr[2];
    case 3: return ch == 1 ? uint8_t((rx && (s.wr[1] & 0x18) ? 0x20 : 0) | (sccTxPending[1] && (s.wr[1] & 2) ? 0x10 : 0) | (sccTxPending[0] && (scc[0].wr[1] & 2) ? 2 : 0)) : 0;
    default: return s.wr[r & 15];
    }
}

void IMac::sccWrite(int ch, bool data, uint8_t v) {
    Scc& s = scc[ch];
    if (data) { if (ch == 1 && serial.toHost.size() < 1 << 20) serial.toHost.push_back(v); sccTxPending[ch] = true; return; }
    const int r = s.ptr;
    if (r == 0) { s.ptr = uint8_t((v & 7) | ((v & 0x38) == 8 ? 8 : 0)); if ((v & 0x38) == 0x28) sccTxPending[ch] = false; return; }
    s.ptr = 0; s.wr[r] = v;
    if (r == 9 || r == 2) scc[ch ^ 1].wr[r] = v;
}

// ---------------------------------------------------------------- the VIA and the CUDA-style controller

void IMac::viaTimers() {
    const uint64_t t = viaTicks();
    if (via.run1 && t - via.t1 > uint64_t(via.l1) + 1) { via.ifr |= 0x40; if (via.acr & 0x40) via.t1 += (t - via.t1) / (uint64_t(via.l1) + 2) * (uint64_t(via.l1) + 2); else via.run1 = false; }
    if (via.run2 && t - via.t2 > uint64_t(via.l2) + 1) { via.ifr |= 0x20; via.run2 = false; }
}

uint8_t IMac::viaRead(int reg) {
    viaTimers();
    const uint64_t t = viaTicks();
    const uint16_t c1 = uint16_t(via.l1 - (t - via.t1)), c2 = uint16_t(via.l2 - (t - via.t2));
    switch (reg) {
    case 0: return via.b;
    case 1: case 15: return via.a;
    case 2: return via.dirb; case 3: return via.dira;
    case 4: via.ifr &= ~0x40; return uint8_t(c1); case 5: return uint8_t(c1 >> 8);
    case 6: return uint8_t(via.l1); case 7: return uint8_t(via.l1 >> 8);
    case 8: via.ifr &= ~0x20; return uint8_t(c2); case 9: return uint8_t(c2 >> 8);
    case 10: via.ifr &= ~4; return via.sr;
    case 11: return via.acr; case 12: return via.pcr;
    case 13: return uint8_t(via.ifr | (via.ifr & via.ier & 0x7F ? 0x80 : 0));
    default: return via.ier | 0x80;
    }
}

void IMac::viaWrite(int reg, uint8_t v) {
    viaTimers();
    switch (reg) {
    case 0: via.b = uint8_t((via.b & ~via.dirb) | (v & via.dirb)); cudaUpdate(); break;
    case 1: case 15: via.a = uint8_t((via.a & ~via.dira) | (v & via.dira)); break;
    case 2: via.dirb = v; break; case 3: via.dira = v; break;
    case 4: case 6: via.l1 = uint16_t((via.l1 & 0xFF00) | v); break;
    case 5: via.l1 = uint16_t((via.l1 & 0xFF) | v << 8); via.ifr &= ~0x40; via.t1 = viaTicks(); via.run1 = true; break;
    case 7: via.l1 = uint16_t((via.l1 & 0xFF) | v << 8); via.ifr &= ~0x40; break;
    case 8: via.l2 = uint16_t((via.l2 & 0xFF00) | v); break;
    case 9: via.l2 = uint16_t((via.l2 & 0xFF) | v << 8); via.ifr &= ~0x20; via.t2 = viaTicks(); via.run2 = true; break;
    case 10: via.sr = v; via.ifr &= ~4; break;
    case 11: via.acr = v; break; case 12: via.pcr = v; break;
    case 13: via.ifr &= ~v; break;
    case 14: if (v & 0x80) via.ier |= v & 0x7F; else via.ier &= ~v; break;
    }
    if (reg == 5 || reg == 9 || reg == 14 || reg == 11) soon();
}

// The handshake: the Mac moves TACK for each byte while TIP is low.
void IMac::cudaUpdate() {
    int packet = 0;
    const bool out = via.acr & 0x10; const uint8_t moved = uint8_t((via.b ^ cudaLastB) & (TACK | TIP));
    auto ready = [&] { srAt = now() + us(20); soon(); };
    if (!(via.b & TIP)) {
        if (out) { if (moved && cudaOutLen < int(sizeof cudaOut)) { cudaOut[cudaOutLen++] = via.sr; ready(); } }
        else if (cudaInPos < cudaInLen && moved) {
            via.sr = cudaIn[cudaInPos++];
            if (cudaInPos >= cudaInLen) via.b |= TREQ;
            ready();
        }
    } else if ((cudaLastB & TIP) && ((via.b ^ cudaLastB) & TACK)) {
        if (via.b & TACK) via.b |= TREQ; else via.b &= ~TREQ;
        ready();
    } else {
        if (!(cudaLastB & TIP)) { packet = cudaOutLen; ready(); }
        if (cudaInPos < cudaInLen) via.b &= ~TREQ;
    }
    cudaLastB = via.b;
    if (packet) { cudaOutLen = 0; uint8_t p[32]; memcpy(p, cudaOut, sizeof p); cudaPacket(p, packet); }
}

void IMac::cudaSend(const uint8_t* p, int n) {
    memcpy(cudaIn, p, size_t(n)); cudaInLen = n; cudaInPos = 0;
    cudaUpdate(); srAt = now() + us(20); soon();
}

void IMac::cudaPacket(const uint8_t* p, int n) {
    uint8_t o[24];
    if (p[0] == 0) {                     // for the ADB bus
        const int k = adb(p + 1, n - 1, o + 3);
        o[0] = 0; o[1] = uint8_t(k < 0 ? -k : 0); o[2] = n > 1 ? p[1] : 0; cudaSend(o, 3 + std::max(k, 0)); return;
    }
    if (p[0] != 1 || n < 2) return;
    const int c = p[1], args = n - 2; int len = 3; bool ok = true; const uint8_t* a = p + 2;
    o[0] = 1; o[1] = 0; o[2] = uint8_t(c);
    const int64_t up = int64_t(now() / (uint64_t(cpuKhz) * 1000));
    switch (c) {
    case 0x01: ok = args == 1; if (ok) { autopoll = a[0]; pollAt = autopoll ? now() + us(1000.0 * pollMs) : ~0ull; } break;
    case 0x03: { ok = args == 0; const uint32_t t = uint32_t(clockBase + up); for (int i = 0; i < 4; i++) o[3 + i] = uint8_t(t >> (24 - 8 * i)); len = 7; break; }
    case 0x09: ok = args == 4; if (ok) clockBase = int64_t(be32(a)) - up; break;
    case 0x0A: case 0x11: case 0x13: case 0x21: break;       // power off, restart, the file server's flag, power messages
    case 0x14: ok = args == 1 && a[0]; if (ok) pollMs = a[0]; break;
    case 0x19: ok = args == 2; if (ok) pollMask = uint16_t(a[0] << 8 | a[1]); break;
    default: o[0] = 2; o[1] = 2; o[2] = 1; o[3] = uint8_t(c); cudaSend(o, 4); return;
    }
    if (!ok) { o[0] = 2; o[1] = 5; o[2] = 1; o[3] = uint8_t(c); cudaSend(o, 4); return; }
    cudaSend(o, len);
    if (c == 0x11) { cpu.stopSoon(); next = 0; resetAsked = true; }
}

// One ADB command; the reply's length, or -2 if nobody answers.
int IMac::adb(const uint8_t* in, int n, uint8_t* out) {
    if (n < 1) return -2;
    const int addr = in[0] >> 4, cmd = in[0] & 15, reg = cmd & 3;
    if (cmd == 0) { kbd = { 2, 2 }; mouse = { 3, 2 }; keys.clear(); mdx = mdy = 0; return 0; }
    Adb* d = addr == kbd.addr ? &kbd : addr == mouse.addr ? &mouse : nullptr;
    if (!d) return -2;
    if (cmd == 1) { if (d == &kbd) keys.clear(); else mdx = mdy = 0; return 0; }
    if ((cmd & 12) == 8) {               // listen
        if (reg == 3 && n >= 3) {
            if (in[2] == 0 || in[2] == 0xFE) d->addr = in[1] & 15;
            else if (in[2] != 0xFF && (d == &kbd ? in[2] <= 3 : in[2] <= 2)) d->handler = in[2];
        }
        return 0;
    }
    if ((cmd & 12) != 12) return -2;
    if (reg == 3) { out[0] = d->addr; out[1] = d->handler; return 2; }
    if (d == &kbd) {
        if (reg == 2) { out[0] = 0xFF; out[1] = 0xFF; return 2; }
        if (reg || keys.empty()) return 0;
        out[0] = keys.front(); keys.pop_front(); out[1] = 0xFF;
        if (out[0] == 0x7F || out[0] == 0xFF) out[1] = out[0];                  // the power key is sent twice
        else if (!keys.empty() && (keys.front() & 0x7F) != 0x7F) { out[1] = keys.front(); keys.pop_front(); }
        return 2;
    }
    if (reg == 0) {
        if (!mdx && !mdy && mbtn == mbtnSent) return 0;
        const int x = std::max(-63, std::min(63, mdx)), y = std::max(-63, std::min(63, mdy));
        mdx -= x; mdy -= y; mbtnSent = mbtn;
        out[0] = uint8_t((y & 0x7F) | (mbtn & 1 ? 0 : 0x80)); out[1] = uint8_t((x & 0x7F) | (mbtn & 2 ? 0 : 0x80)); return 2;
    }
    return 0;
}

void IMac::cudaPoll() {
    pollAt = autopoll ? now() + us(1000.0 * pollMs) : ~0ull;
    if (!autopoll || cudaInPos < cudaInLen || cudaOutLen || !(via.b & TIP)) return;        // busy
    for (const Adb* d : { &mouse, &kbd }) {
        if (!(pollMask >> d->addr & 1)) continue;
        uint8_t o[16]; const uint8_t c = uint8_t(d->addr << 4 | 12);
        const int n = adb(&c, 1, o + 3); if (n <= 0) continue;
        o[0] = 0; o[1] = 0x40; o[2] = c; cudaSend(o, n + 3); return;
    }
}

void IMac::setKey(int key, bool down) { if (key >= 0 && key < 128 && keys.size() < 64) keys.push_back(uint8_t(key | (down ? 0 : 0x80))); }
void IMac::setMouse(int dx, int dy, int b) { mdx += dx; mdy += dy; mbtn = b; }

// ---------------------------------------------------------------- the picture: Bochs's simple frame buffer

uint32_t IMac::vgaRead(uint32_t o, int size) {
    if (o >= 0x400 && o < 0x420) { uint32_t v = 0; for (int i = size - 1; i >= 0; i--) v = v << 8 | vgaPort(int(o - 0x400) + 0x3C0 + i); return v; }
    if (o >= 0x500 && o < 0x520) {
        const int r = int(o - 0x500) >> 1;
        if (r == 0) return 0xB0C5;
        if (r == 10) return VRAM >> 16;
        if ((dispi[4] & 2) && r >= 1 && r <= 3) return r == 1 ? 1920 : r == 2 ? 1200 : 32;
        return dispi[r];
    }
    if (o == 0x600) return 8;
    if (o == 0x604) return bigEndian ? 0xBEBEBEBEu : 0x1E1E1E1Eu;
    return 0;
}

void IMac::vgaWrite(uint32_t o, uint32_t v, int size) {
    if (o >= 0x400 && o < 0x420) { for (int i = 0; i < size; i++) vgaPort(int(o - 0x400) + 0x3C0 + i, uint8_t(v >> (8 * i))); return; }
    if (o >= 0x500 && o < 0x520) {
        const int r = int(o - 0x500) >> 1; const uint16_t was = dispi[4];
        if (r == 0) return;
        dispi[r] = uint16_t(v);
        if (r == 4 && (v & 1) && !(was & 1)) {
            dispi[6] = dispi[1]; dispi[7] = dispi[2]; dispi[8] = dispi[9] = 0;
            if (!(v & 0x80)) std::fill(vram.begin(), vram.end(), 0);
        }
        return;
    }
    if (o == 0x604) { if (v == 0xBEBEBEBEu) bigEndian = true; else if (v == 0x1E1E1E1Eu) bigEndian = false; }
}

uint8_t IMac::vgaPort(int p) {
    if (p == 0x3C9) { const uint8_t v = pal[palRead]; palRead = (palRead + 1) % 768; return v; }
    if (p == 0x3C8) return uint8_t(palWrite / 3);
    if (p == 0x3DA) return uint8_t((now() / (us(16667) + 1) & 1) ? 9 : 0);
    return 0;
}
void IMac::vgaPort(int p, uint8_t v) {
    if (p == 0x3C8) palWrite = v * 3; else if (p == 0x3C7) palRead = v * 3;
    else if (p == 0x3C9) { pal[palWrite] = v; palWrite = (palWrite + 1) % 768; }
}

// Into a picture of roomW by roomH. When the screen's size has changed, that one is black and the next is the new size.
void IMac::render(uint32_t* px, int roomW, int roomH) {
    const int w = dispi[1], h = dispi[2], bpp = dispi[3], bytes = bpp == 15 ? 2 : (bpp + 7) / 8;
    if (!(dispi[4] & 1) || w < 64 || h < 64 || w > 1920 || h > 1200 || !bytes) { std::fill_n(px, roomW * roomH, 0xFF000000u); return; }
    dispW = w; dispH = h;
    if (w != roomW || h != roomH) { std::fill_n(px, roomW * roomH, 0xFF000000u); return; }
    const size_t line = size_t(std::max<int>(dispi[6], w)) * size_t(bytes), start = dispi[9] * line + size_t(dispi[8]) * size_t(bytes);
    uint32_t c[256];
    if (bpp == 8) { const int sh = dispi[4] & 0x20 ? 0 : 2; for (int i = 0; i < 256; i++) c[i] = 0xFF000000u | uint32_t(uint8_t(pal[3 * i] << sh)) << 16 | uint32_t(uint8_t(pal[3 * i + 1] << sh)) << 8 | uint8_t(pal[3 * i + 2] << sh); }
    for (int y = 0; y < h; y++, px += w) {
        const size_t at = start + size_t(y) * line;
        if (at + size_t(w) * size_t(bytes) > vram.size()) { std::fill_n(px, w, 0xFF000000u); continue; }
        const uint8_t* s = &vram[at];
        if (bpp == 8) for (int x = 0; x < w; x++) px[x] = c[s[x]];
        else if (bytes == 4) for (int x = 0; x < w; x++, s += 4) px[x] = 0xFF000000u | (bigEndian ? be32(s) : le32(s));
        else if (bytes == 2) for (int x = 0; x < w; x++, s += 2) {
            const uint32_t v = bigEndian ? uint32_t(s[0] << 8 | s[1]) : uint32_t(s[1] << 8 | s[0]);
            const uint32_t r = bpp == 15 ? v >> 10 & 31 : v >> 11, g = bpp == 15 ? (v >> 5 & 31) * 2 : v >> 5 & 63, b = v & 31;
            px[x] = 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
        } else for (int x = 0; x < w; x++, s += 3) px[x] = 0xFF000000u | (bigEndian ? uint32_t(s[0] << 16 | s[1] << 8 | s[2]) : uint32_t(s[2] << 16 | s[1] << 8 | s[0]));
    }
}

// ---------------------------------------------------------------- running

void IMac::events() {
    const uint64_t t = now();
    if (srAt <= t) { srAt = ~0ull; via.ifr |= 4; }
    if (pollAt <= t) cudaPoll();
    for (int i = 0; i < 2; i++) if (ideAt[i] <= t) { ideAt[i] = ~0ull; ideDma(i); }
    if (gem.at <= t) { gem.at = gem.listening() ? t + us(1000) : ~0ull; gem.poll(); lines(); }
    while (usb.frameAt <= t) usb.frame(ram.data(), uint32_t(ram.size()), us(1000));
    for (int i = 0; i < 2; i++) while (snd.dma[i].at <= t) soundStep(i);
    viaTimers(); pic.tick(picTicks()); lines();
    uint64_t n = std::min(std::min(srAt, pollAt), std::min(ideAt[0], ideAt[1]));
    n = std::min(n, usb.frameAt); n = std::min({ n, snd.dma[0].at, snd.dma[1].at, gem.at });
    const double perVia = cpuKhz * 1000.0 / 783333.33;
    if (via.run1 && (via.ier & 0x40)) n = std::min(n, uint64_t(double(via.t1 + via.l1 + 2) * perVia) + 1);
    if (via.run2 && (via.ier & 0x20)) n = std::min(n, uint64_t(double(via.t2 + via.l2 + 2) * perVia) + 1);
    const uint64_t p = pic.next(picTicks()); if (p != ~0ull) n = std::min(n, uint64_t(double(p) * (cpuKhz * 1000.0 / 4166666.0)) + 1);
    next = n;
}

int IMac::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    const uint64_t end = now() + uint64_t(cpuKhz) * 1000 / 60;
    const int wasW = dispW, wasH = dispH;                    // the size of the picture there's room for
    while (now() < end) {
        if (resetAsked) { resetAsked = false; reset(); break; }
        events();
        const uint64_t to = std::min(end, next);
        cpu.run(int(std::max<int64_t>(1, int64_t(to - now()))));
    }
    const int n = std::min(maxSamples, SAMPLE_RATE / 60);
    std::vector<int32_t> mix(size_t(n) * 2);
    ide[1].cdAudio(mix.data(), n);
    snd.mix(mix.data(), n);
    for (int i = 0; i < n; i++) audio[i] = int16_t(std::max(-32768, std::min(32767, (mix[size_t(i) * 2] + mix[size_t(i) * 2 + 1]) / 2)));
    render(pixels, wasW, wasH);
    return n;
}

// ---------------------------------------------------------------- discs and options

int IMac::attachHardDiskFile(const std::string& path) {
    hd.flush(); if (!hd.open(path, true)) return 1;
    IdeDevice& d = ide[0].dev[0]; d.kind = IdeDevice::DISK; d.disk = &hd; d.sectors = hd.size / 512; d.heads = 16; d.spt = 63;
    d.cyls = uint32_t(std::min<uint64_t>(d.sectors / (16 * 63), 16383));
    reset(); return 0;
}
void IMac::removeHardDisk() { hd.flush(); hd.close(); ide[0].dev[0].kind = IdeDevice::NONE; ide[0].dev[0].disk = nullptr; }
int IMac::attachCdFile(const std::string& path, std::string& err) {
    std::string l = path; for (auto& c : l) c = char(tolower(c));
    bool ok = l.size() > 4 && l.compare(l.size() - 4, 4, ".cue") == 0 ? cd.openCue(path, err) : cd.openIso(path);
    if (!ok && err.empty()) err = "Can't open the CD image";
    ide[1].dev[0].mediaChanged = pic.inUse();                // an operating system's news; OpenBIOS, which has no use for interrupts, gives up when told
    return ok ? 0 : 1;
}
void IMac::ejectCd() { cd.clear(); ide[1].dev[0].mediaChanged = pic.inUse(); }

void IMac::setOption(int id, int v) {
    if (id == OPT_BOOT_CD) bootCd = v != 0;
    else if (id == OPT_RAM_MB) { const int m = std::max(32, std::min(v, 512)); if (m != ramMb) { ramMb = m; reset(); } }
    else if (id == OPT_CPU_KHZ) { const int k = v ? std::max(233000, std::min(v, 700000)) : 400000; if (k != cpuKhz) { cpuKhz = k; reset(); } }
}
int IMac::getOption(int id) const {
    switch (id) { case OPT_BOOT_CD: return bootCd; case OPT_RAM_MB: return ramMb; case OPT_CPU_KHZ: return cpuKhz; case OPT_HD_MODIFIED: return hd.dirty; default: return 0; }
}

void IMac::serialize(StateIO& s) {
    cpu.serialize(s); s.sparse(ram.data(), ram.size()); s.sparse(vram.data(), vram.size()); s.arr(nvram);
    for (PciDev* d : { &bridge, &agp, &internal, &macio, &vga, &usbDev }) s.arr(d->cfg);
    usb.serialize(s); if (stateVersion > 0) snd.serialize(s); if (stateVersion > 1) { s.arr(netDev.cfg); gem.serialize(s); }
    s.arr(cfgAddr); s.bytes(fwData); uint32_t p = uint32_t(fwPos); s.v(p); fwPos = p;
    pic.serialize(s); s.arr(dma); for (auto& c : ide) c.serialize(s);
    s.arr(ideAt); s.arr(ideTiming); s.arr(ideIrq); s.arr(scc); s.arr(sccTxPending); s.v(via); s.arr(cudaIn); s.arr(cudaOut); s.v(cudaInLen); s.v(cudaInPos); s.v(cudaOutLen); s.v(cudaLastB);
    s.v(srAt); s.v(pollAt); s.v(autopoll); s.v(pollMask); s.v(pollMs); s.v(clockBase); s.v(kbd); s.v(mouse); s.deque(keys); s.v(mdx); s.v(mdy); s.v(mbtn); s.v(mbtnSent);
    s.arr(dispi); s.v(dispiIndex); s.v(bigEndian); s.arr(pal); s.v(palWrite); s.v(palRead); s.v(dispW); s.v(dispH);
    if (!s.saving) {
        auto within = [](int& v, int hi) { if (v < 0 || v > hi) v = 0; };
        within(cudaInLen, 32); within(cudaInPos, 32); within(cudaOutLen, 32); within(palWrite, 767); within(palRead, 767); within(dispW, 1920); within(dispH, 1200);
        if (!dispW || !dispH) { dispW = 640; dispH = 480; }
        if (pollMs < 1) pollMs = 11;
        for (auto& c : scc) c.ptr &= 15;
        cpu.flushTlb(); next = 0; cpu.setIrq(pic.out);
    }
}

std::vector<uint8_t> IMac::saveState() {
    std::vector<uint8_t> v; StateIO s(v); uint32_t magic = 0x4D693032 + STATE_NOW, mb = uint32_t(ramMb), khz = uint32_t(cpuKhz);
    s.v(magic); s.v(mb); s.v(khz); serialize(s); return v;
}
bool IMac::loadState(const uint8_t* data, size_t len) {
    StateIO s(data, len); uint32_t magic = 0, mb = 0, khz = 0; s.v(magic); s.v(mb); s.v(khz);
    if (magic < 0x4D693032 || magic > 0x4D693032 + STATE_NOW || mb < 32 || mb > 512 || khz < 233000 || khz > 700000) return false;
    ramMb = int(mb); cpuKhz = int(khz); reset();
    stateVersion = int(magic - 0x4D693032); serialize(s);
    stateVersion = STATE_NOW;
    if (!s.ok) reset();
    return s.ok;
}
