// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// iMac G3 (the slot-loading models): PowerPC 750, UniNorth memory and PCI
// bridge, KeyLargo I/O (interrupts, DMA, ATA, serial, the CUDA-style
// controller for the keyboard, mouse and clock). It starts from OpenBIOS, the
// free Open Firmware, so no Apple ROM is needed: the extra devices OpenBIOS
// looks for are here too (its settings port and a plain frame buffer).
#pragma once
#include "../../core/machine.h"
#include "../../core/netstack.h"
#include "../../core/ppc750.h"
#include "../pc486/ide.h"
#include <deque>
#include <functional>
#include <memory>

// The interrupt controller in KeyLargo (OpenPIC), for one processor.
struct OpenPic {
    static constexpr int SOURCES = 64, TIMERS = 4, IPIS = 4, ALL = SOURCES + TIMERS + IPIS;
    uint32_t vpr[ALL], dest[ALL];
    bool inUse() const { for (int i = 0; i < SOURCES; i++) if (!(vpr[i] & 0x80000000u)) return true; return false; }      // is any device's interrupt switched on?
    bool level[ALL], pending[ALL], active[ALL];
    uint32_t ctpr, spurious, gcr, tfrr, tbase[TIMERS];
    std::vector<uint8_t> stack;          // sources being serviced
    uint64_t tstart[TIMERS];             // when each timer began, in its ticks
    bool out = false;
    void reset();
    uint32_t read(uint32_t reg, uint64_t ticks);
    void write(uint32_t reg, uint32_t v, uint64_t ticks);
    void set(int src, bool on);          // a level source's line
    void pulse(int src) { set(src, true); set(src, false); }
    void update();
    uint64_t next(uint64_t ticks) const; // when a timer next interrupts, or ~0
    void tick(uint64_t ticks);
    void serialize(StateIO& s);
private:
    int best() const;
    uint32_t ack();
    void eoi();
    int current() const { return stack.empty() ? -1 : int(vpr[stack.back()] >> 16 & 15); }
};

// The sound chip (sound.cpp).
class Screamer {
public:
    uint32_t control = 0, codec = 0, byteSwap = 0, frames = 0;
    uint16_t r[8] = {};
    struct Stream { uint32_t addr = 0, left = 0; uint64_t at = ~0ull; } dma[2];     // playing and recording: the piece of memory in hand, and when more of it is due, in processor cycles
    void reset();
    int rate() const;
    uint32_t read(uint32_t o);
    void write(uint32_t o, uint32_t v);
    void play(const uint8_t* p, int n);
    void mix(int32_t* to, int n);        // adds to stereo pairs
    void serialize(StateIO& s);
private:
    uint32_t phase = 0; int32_t last = 0; bool going = false;
    std::vector<int16_t> out;
    int gain(int side) const;
};

// The Ethernet controller (gem.cpp), and the private network it's on.
class Gem {
public:
    std::function<uint8_t*(uint32_t, uint32_t)> memory;      // a piece of the Mac's memory, or null
    std::function<void(uint32_t, uint32_t)> written;
    uint64_t at = ~0ull;                 // when to look for frames next, in processor cycles
    void reset(bool power);
    bool listening() const { return r[0x4000 / 4] & r[0x6034 / 4] & 1; }
    bool irq() const;
    uint32_t read(uint32_t o);
    void write(uint32_t o, uint32_t v);
    void poll();
    void serialize(StateIO& s);
private:
    NetStack net;
    uint32_t r[0x9060 / 4] = {};
    uint16_t phy[32] = {};
    std::vector<uint8_t> frame; uint32_t sum = 0;            // the one being put together to send
    void resetPhy();
    uint32_t status() const;
    void send();
    bool wanted(const uint8_t* f) const;
    bool receive(const uint8_t* f, size_t n);
};

// The USB controller (usb.cpp).
class Ohci {
public:
    static constexpr int PORTS = 2, REGS = 21 + PORTS;
    uint32_t r[REGS] = {};
    uint64_t frameAt = ~0ull;            // when the frame ends, in processor cycles
    bool running() const { return (r[1] & 0xC0) == 0x80; }
    void reset();
    uint32_t read(uint32_t off, uint64_t now, uint64_t frameLen) const;
    void write(uint32_t off, uint32_t v, uint64_t now, uint64_t frameLen);
    void frame(uint8_t* ram, uint32_t ramSize, uint64_t frameLen);
    bool irq() const;
    void serialize(StateIO& s);
};

class IMac : public Machine, private Ppc750::Bus {
public:
    // firmware: openbios-ppc (an ELF file); driver: the frame buffer's Mac OS driver, or nothing.
    IMac(const uint8_t* firmware, size_t len, const uint8_t* driver, size_t driverLen);
    // Both in one, as the app hands over a computer's ROMs: the driver begins with Apple's mark for its kind of file.
    IMac(const uint8_t* roms, size_t len) : IMac(roms, driverAt(roms, len), roms + driverAt(roms, len), len - driverAt(roms, len)) {}
    static size_t driverAt(const uint8_t* p, size_t len) { for (size_t i = 0; i + 8 <= len; i += 4) if (!memcmp(p + i, "Joy!peff", 8)) return i; return len; }
    ~IMac() override;

    int width() const override { return dispW; }
    int height() const override { return dispH; }
    double frameRate() const override { return 60; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    void setMouse(int dx, int dy, int buttons) override;
    bool hasMouse() const override { return true; }
    bool hasSerialPort() const override { return true; }
    bool load(const uint8_t*, size_t, const std::string&, bool, std::string& err) override { err = "The iMac takes CD and hard disk images"; return false; }
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    int floppyDrives() const override { return 0; }
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string&) override { return hd.present() ? (hd.flush() ? 0 : 1) : -1; }
    void removeHardDisk() override;
    int attachCdFile(const std::string& path, std::string& err) override;
    void ejectCd() override;
    std::vector<uint8_t> nonVolatile() const override { return std::vector<uint8_t>(nvram, nvram + sizeof nvram); }
    void setNonVolatile(const uint8_t* d, size_t n) override { if (n == sizeof nvram) memcpy(nvram, d, n); }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // For tests
    Ppc750 cpu;
    bool textConsole = false;            // the firmware and what it starts use the serial port
    bool traceIo = false;
    // A kernel (an ELF file for address 0) for the firmware to start, as QEMU's -kernel: from the next reset.
    void setKernel(std::vector<uint8_t> k, std::vector<uint8_t> initrd, const std::string& cmdline) { kernel = std::move(k); ramdisk = std::move(initrd); kernelArgs = cmdline; }
    void typeForTest(const char* s) { while (*s) serial.toMachine.push_back(uint8_t(*s++)); }

private:
    uint32_t busRead(uint32_t pa, int size) override;
    void busWrite(uint32_t pa, uint32_t v, int size) override;
    const uint8_t* romAt(uint32_t pa) override;
    uint8_t* memAt(uint32_t pa) override;

    std::vector<uint8_t> elf, ndrv, rom, ram, vram;
    uint8_t nvram[0x2000];
    int ramMb = 128, cpuKhz = 400000, bootCd = 0;
    static constexpr uint32_t TB_HZ = 25000000;
    std::vector<uint8_t> kernel, ramdisk; std::string kernelArgs; uint32_t kernelAt[5] = {};    // its address and size, the disc's, the arguments'
    void loadKernel();
    int waitFor(uint32_t pa, bool read) const;
    bool fromCd() const;
    void loadFirmware();
    void formatNvram();

    // time, in processor cycles
    uint64_t now() const { return cpu.nowCycles(); }
    uint64_t us(double u) const { return uint64_t(u * cpuKhz / 1000.0); }
    uint64_t viaTicks() const { return uint64_t(double(now()) * (783333.33 / (cpuKhz * 1000.0))); }
    uint64_t picTicks() const { return uint64_t(double(now()) * (4166666.0 / (cpuKhz * 1000.0))); }
    uint64_t next = 0;                   // the next thing to do
    bool resetAsked = false;
    void soon() { cpu.stopSoon(); }
    void events();
    void lines();

    // PCI
    struct PciDev { int slot; uint8_t cfg[256]; uint32_t barSize[6]; uint32_t bar(int n) const; };
    PciDev bridge, agp, internal, macio, vga, usbDev, netDev;
    Ohci usb;
    Screamer snd;
    Gem gem;
    static constexpr int STATE_NOW = 2; int stateVersion = STATE_NOW;    // 0: up to 0.99.100, 1: with sound, 2: with a network
    void addSound();
    void soundStep(int recording);
    uint32_t cfgAddr[3];
    PciDev* pciAt(int bus, uint32_t addr, uint32_t& reg);
    uint32_t cfgRead(int bus, uint32_t off, int size);
    void cfgWrite(int bus, uint32_t off, uint32_t v, int size);

    // The firmware's settings
    std::vector<uint8_t> setting(uint16_t key);
    std::vector<uint8_t> fwData; size_t fwPos = 0;

    // KeyLargo
    OpenPic pic;
    uint32_t ioRead(uint32_t off, int size);
    void ioWrite(uint32_t off, uint32_t v, int size);
    struct Dma { uint32_t status = 0, cmd = 0, intSel = 0, brSel = 0, waitSel = 0; } dma[32];
    IdeChannel ide[2];
    uint64_t ideAt[2] = { ~0ull, ~0ull };
    uint32_t ideTiming[2] = {}, ideIrq[2] = {};
    std::vector<uint8_t> prds;           // the DMA list of the transfer in hand, as the ATA controller reads them
    void dmaWrite(int ch, int reg, uint32_t v);
    uint32_t dmaRead(int ch, int reg);
    void dmaRun(int ch);
    void ideDma(int i);
    void dmaInterrupt(int ch, uint16_t command);
    void dmaDone(int ch, uint8_t* p);
    bool dmaCond(const Dma& d, uint32_t sel) const { return ((d.status ^ sel) & (sel >> 16) & 0xFF) == 0; }
    uint8_t* phys(uint32_t pa, uint32_t n) { return pa < ram.size() && n <= ram.size() - pa ? ram.data() + pa : nullptr; }

    DiskImage hd; CdImage cd;

    // Serial port (channel 0 = B, 1 = A, the one the console uses)
    struct Scc { uint8_t ptr = 0, wr[16] = {}; } scc[2];
    uint8_t sccRead(int ch, bool data);
    void sccWrite(int ch, bool data, uint8_t v);
    bool sccTxPending[2] = {};

    // The VIA, and the controller behind it
    struct Via { uint8_t b, a, dirb, dira, sr, acr, pcr, ifr, ier; uint16_t l1, l2; uint64_t t1, t2; bool run1, run2; } via;
    uint8_t viaRead(int reg);
    void viaWrite(int reg, uint8_t v);
    void viaTimers();
    uint8_t cudaIn[32], cudaOut[32]; int cudaInLen = 0, cudaInPos = 0, cudaOutLen = 0;
    uint8_t cudaLastB = 0;
    uint64_t srAt = ~0ull, pollAt = ~0ull;
    bool autopoll = false; uint16_t pollMask = 0xFFFF; int pollMs = 11;
    int64_t clockBase = 0;               // Mac time (since 1904) at power-on
    void cudaUpdate();
    void cudaSend(const uint8_t* p, int n);
    void cudaPacket(const uint8_t* p, int n);
    void cudaPoll();
    struct Adb { uint8_t addr, handler; } kbd, mouse;
    std::deque<uint8_t> keys;
    int mdx = 0, mdy = 0, mbtn = 0, mbtnSent = 0;
    int adb(const uint8_t* in, int n, uint8_t* out);

    // The frame buffer
    uint16_t dispi[16]; uint16_t dispiIndex = 0; bool bigEndian = true;
    uint8_t pal[768]; int palWrite = 0, palRead = 0;
    int dispW = 640, dispH = 480;
    uint32_t vgaRead(uint32_t off, int size);
    void vgaWrite(uint32_t off, uint32_t v, int size);
    uint8_t vgaPort(int port);
    void vgaPort(int port, uint8_t v);
    void render(uint32_t* px, int roomW, int roomH);

    void serialize(StateIO& s);
};
