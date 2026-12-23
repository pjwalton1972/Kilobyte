// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Two PCs on one class. The 486 PC of the mid-1990s: 486DX2/DX4 with its FPU,
// 32 MB of RAM (8-64); and the Pentium PC of 1997: Pentium MMX at 75-233 MHz,
// 16-256 MB, bus-master IDE. Both have a PCI chipset that SeaBIOS knows (Intel 440FX host bridge, PIIX3 south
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
#include "pcidevs.h"
#include "fdc.h"
#include "sb16.h"
#include "ne2000.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

class Pc486 : public Machine, public BusX86 {
public:
    enum Board { BOARD_486, BOARD_P5 };
    // roms: SeaBIOS (128K) then the video BIOS (SeaVGABIOS for the standard VGA).
    Pc486(const uint8_t* roms, size_t romLen, Board board = BOARD_486);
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
    uint16_t memRead16(uint32_t pa) override;
    uint32_t memRead32(uint32_t pa) override;
    void memWrite16(uint32_t pa, uint16_t v) override;
    void memWrite32(uint32_t pa, uint32_t v) override;
    uint8_t* hostPage(uint32_t pa, bool write) override;
    uint8_t in8(uint16_t port) override;
    uint16_t in16(uint16_t port) override;
    uint32_t in32(uint16_t port) override;
    void out8(uint16_t port, uint8_t v) override;
    void out16(uint16_t port, uint16_t v) override;
    void out32(uint16_t port, uint32_t v) override;
    bool intr() override { return pic[0].pending() >= 0; }
    uint8_t inta() override;
    void shutdown() override { askReset(RESET_CPU); }
    void fpuError() override { irq(13, true); irq(13, false); }

    // Devices' own accesses to memory (bus masters and the DMA controllers).
    void dmaRead(uint32_t pa, uint8_t* to, uint32_t n);
    void dmaWrite(uint32_t pa, const uint8_t* from, uint32_t n);
    // Called after a device (not the CPU) has written RAM: translated or cached code there is stale.
    std::function<void(uint32_t pa, uint32_t len)> onRamWritten;
    void ramWritten(uint32_t pa, uint32_t len) { if (onRamWritten) onRamWritten(pa, len); }

    // A card in a PCI slot (3 and up are free), which stays the caller's; from the next reset
    // the BIOS sets it up. Slots 0-2 are the motherboard's and the video card's.
    bool hasVoodoo() const { return voodoo != nullptr; }
    Voodoo* voodooForTest() { return voodoo ? &voodoo->card : nullptr; }
    void fitVoodoo();                // puts the 3D card in slot 3, or takes it out, as voodooOn says
    void addPciCard(int slot, PciDevice* card) { pci.attach(slot, 0, card); }

    // ---- time, for a CPU core that runs many instructions at a time
    // Cycles since power-on, right inside an I/O access too: while the core is in one call it
    // keeps the cycles it has used in *sliceCycles (null: each instruction is counted as it ends).
    const int* sliceCycles = nullptr;
    uint64_t cycleNow() const { return now + (sliceCycles ? uint64_t(*sliceCycles) : 0) + (cpuShare >= 256 ? uint64_t(cpu.sliceUsed()) : uint64_t(cpu.sliceUsed()) * 256 / unsigned(cpuShare)); }
    // Set by an access that changes when or whether the next interrupt comes: the core
    // should return at the end of this instruction. Cleared before each slice.
    bool sliceStop = false;

    // The 3dfx card's setting (OPT_VOODOO), acted on at the next power-on.
    bool voodooOn = true;

    // For tests
    int cpuShareForTest() const { return cpuShare; }
    bool paced = true;               // off: the full chosen speed, however long this device takes over it
    CpuX86& cpuForTest() { return cpu; }
    std::string debugOut;            // SeaBIOS's debug port (0x402)
    Vga& vgaForTest() { return vga; }
    IdeChannel& ideForTest(int n) { return ide[n]; }
    uint8_t* ramForTest() { return ram.p; }
    void typeForTest(const std::string& s);

    static constexpr int MODEL_DX2_66 = 66, MODEL_DX4_100 = 100;
    // Start from the CD (the boot order SeaBIOS gets), from the next reset.
    void setBootFromCd(bool on) { bootCdFirst = on; }
    bool bootFromCd() const { return bootCdFirst; }

private:
    const Board board;
    CpuX86 cpu;
    // Memory: zeroed by the system, which finds real pages as they're first used.
    struct Ram {
        uint8_t* p = nullptr;        // on a page boundary
        void* block = nullptr;
        Ram() = default;
        Ram(const Ram&) = delete;
        Ram& operator=(const Ram&) = delete;
        ~Ram();
        bool alloc(uint32_t size);
    } ram;
    uint32_t ramSize = 0;
    void setRam(uint32_t bytes);
    std::vector<uint8_t*> rdMap, wrMap;
    uint8_t bios[0x20000];
    std::vector<uint8_t> vgaRom;
    // Chipset
    Pic8259 pic[2];
    Pit8254 pit;
    Rtc146818 rtc;
    Dma8237 dma;
    Kbc8042 kbc;
    std::unique_ptr<Vga> vgaCard;    // the 486's is the standard VGA, the Pentium's a Cirrus GD5446
    Vga& vga;
    Cirrus* cirrus;
    std::function<void()> videoMoved = [this] { updateBankMap(); };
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
    // Game port: four one-shots (two for this stick) that a write starts; how long each runs says where the stick is.
    uint8_t joy = 0;
    uint64_t joyUntil[2] = {};
    void joyFire();
    uint8_t joyRead() const;
    // PCI: 0:0.0 host, 0:1.0 ISA, 0:1.1 IDE, 0:2.0 video
    PciBus pci;
    HostBridge host;
    IsaBridge isa;
    IdePci idePci;
    std::unique_ptr<PciDevice> videoPci;
    std::unique_ptr<VoodooPci> voodoo;
    std::vector<uint32_t> voodooPic;
    uint16_t isaLines = 0, pciLines = 0;     // interrupt levels from the two buses
    void routePci();
    // Timing
    int64_t cpuHz = 66000000;
    uint64_t now = 0;                // CPU cycles since power-on (see cycleNow)
    // The 8254's clock: pitBase ticks (and pitFrac/2^40) at cycle pitAt, then pitStep/2^40 a cycle.
    static constexpr int PIT_BITS = 40;
    uint64_t pitBase = 0, pitFrac = 0, pitAt = 0, pitStep = 0;
    uint64_t pitDone = 0;            // PIT ticks processed (IRQ 0 edges)
    static constexpr uint64_t NEVER = ~0ull;
    uint64_t pitEvent = 0;           // the cycle of the next IRQ 0 (NEVER: none is coming)
    uint64_t ideEvent[2] = { NEVER, NEVER };   // when a DMA transfer ends
    void setClock(int64_t hz);
    void pitRebase();
    void findPitEvent();
    uint64_t nextEvent() const { return std::min(pitEvent, std::min(ideEvent[0], ideEvent[1])); }
    void runEvents();
    uint64_t lineStart = 0;
    double cyclesPerLine = 0;
    int vgaLine = 0;                 // the VGA's beam, which goes on behind the Voodoo's picture
    double frameSeconds = 1.0 / 70;
    double sampleAcc = 0;
    double levelAcc = 0;
    int levelCount = 0;
    double dcIn = 0, dcOut = 0;
    int curW = 720, curH = 400;
    double curAspect = 0.74;
    enum Reset : uint8_t { RESET_NONE, RESET_CPU, RESET_BOARD } pendingReset = RESET_NONE;
    void askReset(Reset r) { pendingReset = std::max(pendingReset, r); sliceStop = true; }
    void softReset();
    void resetDevices();
    std::string pendingType;
    int typeDelay = 0;

    uint64_t pitNow() const { return pitBase + ((pitFrac + (cycleNow() - pitAt) * pitStep) >> PIT_BITS); }
    void irq(int n, bool level);     // from an ISA device
    void setLine(int n);
    int sbIrqNo = 5;
    void sbIrq();
    void nicIrq();
    void updateCascade() { pic[0].setLine(2, pic[1].pending() >= 0); }
    void runCycles(uint64_t until);
    void runSlice(uint64_t until);
    int cpuShare = 256;              // of 256: how much of the chosen speed this device manages
    double hostLoad = 0;
    void pace(double took);
    void hardReset();
    void serialize(StateIO& s, uint32_t version);
    void setupMaps();
    void updateShadowMap();
    uint64_t shadowRd = ~0ull, shadowWr = ~0ull;     // C0000-FFFFF, a bit for each 4K: reads / writes reach RAM
    void updateBankMap();
    void syncA20();
    void initCmos();
    void setFloppyType();
    int16_t mixSample();
};
