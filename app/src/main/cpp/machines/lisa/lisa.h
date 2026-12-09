// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Apple Lisa 2: 68000 at 5.09 MHz behind the Lisa MMU (4 contexts x 128
// segments), 720x364 black and white display timed by the video state PROM,
// two VIAs (COPS keyboard/mouse/clock controller and the parallel port), a
// ProFile hard disk on the parallel port and the 3.5" Sony drive behind the
// I/O board's 6504 controller. The COPS and the 6504 are emulated at the level
// of their protocols (what the 68000 sees), not their own code.
#pragma once
#include "../../core/machine.h"
#include "../../core/m68000.h"
#include "../../core/via6522.h"
#include "../../core/z8530.h"
#include <string>
#include <vector>

class Lisa : public Machine, public Bus68k {
public:
    // Serial A goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    // roms: the 16K boot ROM (Rev H) then the 256-byte video state PROM.
    Lisa(const uint8_t* roms, size_t romLen);

    static constexpr int W = 720, H = 364;
    static constexpr int CLOCK = 5093760;
    static constexpr int RAM_SIZE = 0x200000;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / frameCycles; }
    // The Lisa's pixels are taller than they are wide (720x364 on a 4:3-ish tube).
    double pixelAspect() const override { return 1.0 / 1.5; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys are Lisa keyboard codes (0x20-0x7F); bit 7 is added for key down.
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    void setMouse(int dx, int dy, int buttons) override;
    bool hasMouse() const override { return true; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override;
    void diskEject() override;
    std::vector<uint8_t> takeHardDisk() override;
    void removeHardDisk() override;
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // A blank ProFile image (DiskCopy 4.2 with tags) of the given size in blocks.
    static std::vector<uint8_t> makeHardDisk(int blocks);

    // Bus68k
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    int iack(int level) override { (void)level; return AUTOVECTOR; }
    void resetDevices() override;

    // test access
    M68000& cpuForTest() { return cpu; }
    uint8_t physPeek(uint32_t a) const { return ram[a & (RAM_SIZE - 1)]; }
    uint8_t logPeek(uint32_t a);              // through the MMU as the supervisor, no side effects
    uint8_t fdcPeek(int i) const { return fdcRam[i & 0x3FF]; }
    bool setHardDisk(const uint8_t* data, size_t len, std::string& err);
    bool insertDisk(const uint8_t* data, size_t len, std::string& err);
    std::string debugInfo();
    std::string mmuInfo(int ctx);
    uint64_t cycles() const { return clock; }
    void runCycles(int n);

private:
    M68000 cpu;
    std::vector<uint8_t> rom;                 // 16K
    uint8_t vprom[256] = {};
    std::vector<uint8_t> ram;
    uint64_t clock = 0;                       // CPU cycles since power on
    int viaFrac = 0;
    void powerOn();
    void step(int c);

    // ---- MMU
    uint16_t sor[512] = {}, slr[512] = {};    // [context * 128 + segment]
    uint32_t segBase[512] = {}, segLimit[512] = {};
    uint8_t segMode[512] = {};
    int seg = 0;                              // SEG1/SEG2: context used for user mode (and register access)
    bool setup = true;
    bool hardError = false, hardErrorMask = true;
    // DIAG2 makes writes store bad parity: one address is remembered and reading it raises a hard error (NMI).
    bool hardForce = false;
    uint32_t hardAddr = 0xFFFFFFFF;
    void parityWrite(uint32_t p) { if (hardForce) hardAddr = p & ~1u; else if ((p & ~1u) == hardAddr) hardAddr = 0xFFFFFFFF; }
    void parityRead(uint32_t p) { if ((p & ~1u) == hardAddr && !hardErrorMask) hardError = true; }
    enum { M_INVALID, M_RO_STACK, M_RO, M_RW_STACK, M_RW, M_IO, M_SPECIAL };
    void setupEntry(int slot);
    // Translates a logical address: returns the mode and sets phys. -1 = bus error.
    int translate(uint32_t a, bool write, uint32_t& phys);
    uint16_t ioRead(uint32_t pa, bool word);
    void ioWrite(uint32_t pa, uint16_t v, bool word);
    uint16_t specialRead(uint32_t la, bool word);
    void specialWrite(uint32_t la, uint16_t v, bool word);
    void latch(int n);                        // $E000-$E01F

    // ---- video
    struct VState { uint16_t addr; uint8_t bits; };
    std::vector<VState> vstates;
    int frameCycles = 83104;
    int vintStart = 0;                        // state index where VINT turns on
    int videoLines = H;
    uint8_t videoBase = 0x3F;
    bool vintRaw = false, vintMasked = false, vtmsk = false;
    int lastStateIdx = 0;
    uint32_t fb[W * H];
    void analyzeVideo();
    int stateIndex() const { return int((clock / 4) % vstates.size()); }
    // The serial number is in bit 7 of the video PROM and is read by sampling an
    // MMU register in a loop timed to the bus cycle. Instead of timing the reads,
    // reads after a vertical interrupt return the bits the boot ROM's loop would
    // have seen (LisaEm takes the same shortcut with a stored bit string; here the
    // bits come from the PROM itself): seven MOVEM.W of eight registers (plus the
    // 68000's extra read) 64 states apart, over a blanking line then a display line.
    uint8_t snSeq[112] = {};
    int snCount = 0;
    bool serialBit() {
        int g = (snCount / 63) & 1, r = snCount % 63;
        int pos = (r / 9) * 8 + r % 9;
        snCount = (snCount + 1) % 126;
        return snSeq[g * 56 + pos % 56] != 0;
    }
    void videoTick();
    void renderFrame();

    // ---- interrupts
    void updateIrq();

    // ---- COPS VIA ($DD81): keyboard, mouse, clock, speaker
    Via6522 copsVia;
    uint8_t copsRead(int reg);
    void copsWrite(int reg, uint8_t v);
    std::vector<uint8_t> copsQueue;
    int copsDelay = 0;                        // cycles until the next byte may be presented
    bool copsPresenting = false;              // a byte is on PA, CA1 raised
    // CRDY (PB6) pulses high briefly every CRDY_PERIOD cycles as the COPS polls
    // for a command; a command byte driven onto PA (DDRA = $FF) is taken at the
    // next rising edge.
    static constexpr int CRDY_PERIOD = 128, CRDY_HIGH = 40;
    uint64_t crdyEdge = 0;                    // period number of the last rising edge seen
    bool copsArmed = false;                   // a new command is on the port
    bool copsReset = false;
    bool copsMouseOn = false;
    int copsMouseInterval = 0;                // cycles between mouse reports
    int copsMouseTimer = 0;
    int mouseDx = 0, mouseDy = 0;
    bool mouseButton = false;
    uint8_t lastCopsPB = 0xFF;
    uint8_t copsLatchedCmd = 0;
    // clock (BCD kept as seconds since the start of the year, plus a year nibble)
    int clockYear = 6;                        // 0-15, added to 1980
    uint32_t clockSecs = 0;
    int clockTenths = 0;
    int clockCycles = 0;
    int clockMode = 0;
    uint8_t clockSet[16] = {};
    int clockSetIdx = 0;
    bool poweredOff = false;
    void copsCommand(uint8_t c);
    void copsSend(uint8_t b) { copsQueue.push_back(b); }
    void copsPoll(int cycles);
    void copsDoReset();

    // ---- parallel VIA ($D901): ProFile
    Via6522 parVia;
    uint8_t parRead(int reg);
    void parWrite(int reg, uint8_t v);
    struct ProFile {
        std::vector<uint8_t> file;            // the whole image file
        size_t dataOff = 0, tagOff = 0;       // DC42: data and tags; raw: 532-byte blocks (tagOff = SIZE_MAX)
        uint32_t blocks = 0;
        bool dc42 = false;
        std::vector<uint8_t> chunkDirty;      // 64K chunks of `file`
        bool dirty = false;
        // protocol
        int state = 0;
        uint8_t out = 0;                      // byte the drive puts on the bus
        bool bsy = true;                      // PB1: 1 = ready
        int bsyDelay = 0;                     // cycles until BSY goes high
        uint8_t buf[600] = {};
        int idx = 0, len = 0;
        uint8_t cmd[6] = {};
        bool cmdLow = false;                  // CMD line asserted
        bool present() const { return blocks != 0; }
    } pro;
    void proPoll(int cycles);
    void proCmdChanged(bool low);
    void proBusy(int delay);
    bool proReadBlock(uint32_t blk, uint8_t* tags20, uint8_t* data512);
    bool proWriteBlock(uint32_t blk, const uint8_t* tags20, const uint8_t* data512);
    void proExecute();

    // ---- SCC (serial A is the WiFi modem; loopback works for the self test)
    Z8530 scc;
    uint8_t sccRead(uint32_t pa);
    void sccWrite(uint32_t pa, uint8_t v);

    // ---- floppy controller (6504 shared RAM at $C000, odd bytes)
    uint8_t fdcRam[1024] = {};
    struct Floppy {
        std::vector<uint8_t> data;            // 512-byte sectors
        std::vector<uint8_t> tags;            // 12 bytes per sector
        std::string name;
        bool inserted = false, dirty = false, dc42 = false;
    } floppy;
    int fdcDelay = 0;                         // cycles until a queued command completes
    uint8_t fdcPending = 0;                   // queued RWTS function + 1 (0 = none)
    bool fdir = false;
    void fdcWrite(int i, uint8_t v);
    void fdcCommand();
    void fdcFinish();
    void fdcIntStat(uint8_t bits, uint8_t status);
    void fdcInit();
    long floppySector(int side, int track, int sector) const;

    // ---- sound (COPS VIA shift register clocked by T2)
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    int audioFrac = 0;
    uint8_t t2lo = 0;
    int spkPhase = 0;                         // VIA cycles into the current bit
    uint8_t spkShift = 0;
    int spkLevel = 0;
    int audioAcc = 0, audioAccN = 0;
    void soundTick(int viaCycles);

    // speed: run ahead while the boot ROM tests the machine and while the ProFile is busy
    bool fastBoot = true;
    uint64_t lastDiskAccess = 0;
    bool turbo() const;
    void runOneFrame();
};
