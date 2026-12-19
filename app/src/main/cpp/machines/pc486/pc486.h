// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A 486 PC of the mid-1990s: 486DX2/DX4 with its FPU, 32 MB of RAM (8-64),
// a PCI chipset that SeaBIOS knows (Intel 440FX host bridge, PIIX3 south
// bridge with IDE), a Bochs/QEMU VGA with VBE SVGA modes, Sound Blaster 16
// with OPL3, IDE hard disk, ATAPI CD-ROM and a 1.44 MB floppy drive.
// SeaBIOS and SeaVGABIOS (LGPL) are the firmware.
#pragma once
#include "../../core/machine.h"
#include "../../core/i386.h"
#include "../../core/uart16450.h"
#include "chipset.h"
#include "kbc.h"
#include "ide.h"
#include "vga.h"
#include "fdc.h"
#include "sb16.h"
#include "ne2000.h"
#include <string>
#include <vector>

class Pc486 : public Machine, public BusX86 {
public:
    // roms: SeaBIOS (128K) then SeaVGABIOS for the standard VGA.
    Pc486(const uint8_t* roms, size_t romLen);
    ~Pc486() override;

    int width() const override { return curW; }
    int height() const override { return curH; }
    double frameRate() const override { return 1.0 / frameSeconds; }
    double pixelAspect() const override { return curAspect; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys are set 1 scan codes; +0x100 for the E0-prefixed keys, 0x200 Pause, 0x201 Print Screen.
    void setKey(int key, bool down) override { kbc.key(key, down); }
    void setJoystick(uint8_t bits) override { joy = bits; }
    void setMouse(int dx, int dy, int buttons) override { kbc.mouse(dx, dy, buttons); }
    bool hasMouse() const override { return true; }
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    uint8_t lptData = 0, lptCtrl = 0;        // LPT1 (378h)
    bool lptAck = false;
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override { return fdc.drives[0].data; }
    void diskEject() override { fdc.eject(0); }
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override;
    void removeHardDisk() override;
    // A CD image file (ISO, or the CUE sheet of a BIN/CUE): 0 done, 1 failed.
    int attachCdFile(const std::string& path, std::string& err) override;
    void ejectCd() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // BusX86
    uint8_t memRead8(uint32_t pa) override;
    void memWrite8(uint32_t pa, uint8_t v) override;
    uint8_t* hostPage(uint32_t pa, bool write) override;
    uint8_t in8(uint16_t port) override;
    uint16_t in16(uint16_t port) override;
    uint32_t in32(uint16_t port) override;
    void out8(uint16_t port, uint8_t v) override;
    void out16(uint16_t port, uint16_t v) override;
    void out32(uint16_t port, uint32_t v) override;
    bool intr() override { return pic[0].pending() >= 0; }
    uint8_t inta() override;
    void shutdown() override { pendingReset = true; }
    void fpuError() override { irq(13, true); irq(13, false); }

    // For tests
    CpuX86& cpuForTest() { return cpu; }
    std::string debugOut;            // SeaBIOS's debug port (0x402)
    Vga& vgaForTest() { return vga; }
    uint8_t* ramForTest() { return ram.data(); }
    void typeForTest(const std::string& s);

    static constexpr int MODEL_DX2_66 = 66, MODEL_DX4_100 = 100;
    // Start from the CD (the boot order SeaBIOS gets), from the next reset.
    void setBootFromCd(bool on) { bootCdFirst = on; }
    bool bootFromCd() const { return bootCdFirst; }

private:
    CpuX86 cpu;
    std::vector<uint8_t> ram;
    uint32_t ramSize = 32u << 20;
    std::vector<uint8_t*> rdMap, wrMap;
    uint8_t bios[0x20000];
    std::vector<uint8_t> vgaRom;
    // Chipset
    Pic8259 pic[2];
    Pit8254 pit;
    Rtc146818 rtc;
    Dma8237 dma;
    Kbc8042 kbc;
    Vga vga;
    IdeChannel ide[2];
    DiskImage hd;
    CdImage cd;
    Fdc82077 fdc;
    Sb16 sb;
    NetStack net;
    Ne2000 nic;
    Uart16450 com1;
    bool com1Irq = false;
    uint8_t port61 = 0, port92 = 0;
    // QEMU fw_cfg (boot order and the boot menu pause for SeaBIOS)
    uint16_t cfgKey = 0;
    uint32_t cfgPos = 0;
    std::vector<uint8_t> cfgItem(uint16_t key) const;
    bool bootCdFirst = false;
    uint8_t postCode = 0;
    uint8_t joy = 0;
    // PCI
    struct PciFn {
        uint8_t cfg[256];
        uint8_t wmask[256];
        uint32_t barSize[7];         // 0-5 BARs, 6 = expansion ROM
        bool present = false;
    } pci[4];                        // 0:0.0 host, 0:1.0 ISA, 0:1.1 IDE, 0:2.0 VGA
    uint32_t pciAddr = 0;
    int pciIndex(int dev, int fn) const;
    uint32_t pciRead(int idx, int reg, int size);
    void pciWrite(int idx, int reg, uint32_t v, int size);
    void pciSetup();
    uint32_t vgaLfb() const { return (uint32_t(pci[3].cfg[0x10]) | (uint32_t(pci[3].cfg[0x11]) << 8) | (uint32_t(pci[3].cfg[0x12]) << 16) | (uint32_t(pci[3].cfg[0x13]) << 24)) & 0xFF000000u; }
    uint32_t vgaRomAddr() const;
    // Timing
    int64_t cpuHz = 66000000;
    uint64_t now = 0;                // CPU cycles since power-on
    uint64_t pitDone = 0;            // PIT ticks processed (IRQ 0 edges)
    double pitPerCycle = 0;
    uint64_t lineStart = 0;
    double cyclesPerLine = 0;
    double frameSeconds = 1.0 / 70;
    double sampleAcc = 0;
    double levelAcc = 0;
    int levelCount = 0;
    double dcIn = 0, dcOut = 0;
    int curW = 720, curH = 400;
    double curAspect = 0.74;
    bool pendingReset = false;
    std::string pendingType;
    int typeDelay = 0;

    uint64_t pitNow() const { return uint64_t(double(now) * pitPerCycle); }
    void irq(int n, bool level);
    void updateCascade() { pic[0].setLine(2, pic[1].pending() >= 0); }
    void runCycles(uint64_t until);
    void hardReset();
    void setupMaps();
    void updateBankMap();
    void syncA20();
    void initCmos();
    int16_t mixSample();
};
