// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sinclair QL: 68008 at 7.5 MHz, the ZX8301 video chip (512x256 four colours
// or 256x256 eight colours, flashing), the ZX8302 (real-time clock, interrupts,
// the serial link to the IPC, Microdrive control and data), and the 8049 IPC
// running its own firmware (keyboard scanning, BEEP, the speaker). Two
// Microdrives with QLAY .MDV cartridges, read and written at the level of the
// tape: the ROM formats, writes and reads them itself.
// ROMs: JS (QDOS 1.10) and Minerva 1.98, Toolkit II, the IPC firmware.
#pragma once
#include "../../core/machine.h"
#include "../../core/m68000.h"
#include "../../core/mcs48.h"
#include <vector>
#include <string>

class Ql : public Machine, public Bus68k {
public:
    // roms: JS (48K), Minerva 1.98 (48K), Toolkit II (16K), IPC 8049 (2K)
    Ql(const uint8_t* roms, size_t len);

    // Models: the 128K QL with JS; JS with a 512K expansion and Toolkit II; Minerva with 512K.
    enum { MODEL_QL = 128, MODEL_EXPANDED = 640, MODEL_MINERVA = 98 };
    static constexpr int W = 544, H = 288, BORDER_X = 16, BORDER_Y = 16;
    static constexpr int CPU_CLOCK = 7500000;
    static constexpr int FRAME_CYCLES = 149760;          // 312 lines of 480 cycles (50.08 Hz)
    static constexpr int MDV_PAIR_CYCLES = 600;          // one byte pair (80 us) of Microdrive tape
    static constexpr int MDV_DRIVES = 2;

    // SER1/SER2 go to the WiFi modem: out through the ZX8302, in through the IPC.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CPU_CLOCK) / FRAME_CYCLES; }
    double pixelAspect() const override { return 0.65; }
    void displayArea(int* r) const override { r[0] = BORDER_X; r[1] = BORDER_Y; r[2] = 512; r[3] = 256; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}      // joysticks are keys (CTL1 = F1-F5, CTL2 = cursors + SPACE)
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override;          // MDV1 as a QLAY .mdv
    void diskEject() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // A blank (unformatted) cartridge, for FORMAT.
    static std::vector<uint8_t> blankCartridge() { return std::vector<uint8_t>(MDV_IMAGE, 0); }
    // A cartridge for drive 2.
    bool insertMdv(int drive, const uint8_t* data, size_t len, std::string& err);

    // Bus68k
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    int iack(int) override { return AUTOVECTOR; }

    // Logical key codes: matrix row * 8 + column (see QlLayout.kt).
    static constexpr int KEY_F1 = 1, KEY_F2 = 3, KEY_ENTER = 8, KEY_SPACE = 14;

    M68000& cpuForTest() { return cpu; }

private:
    int model = MODEL_QL;
    std::vector<uint8_t> romJs, romMinerva, romTk2, romIpc;
    M68000 cpu;
    Mcs48 ipc;
    const uint8_t* rom = nullptr;     // 48K system ROM
    bool cartRom = false;             // Toolkit II in the ROM port
    std::vector<uint8_t> ram;         // 128K at $20000, plus the expansion above it
    uint32_t ramTop = 0x40000;
    void powerOn();

    // timing
    int frameCyc = 0;
    int waitCycles = 0;               // ZX8301 holding the CPU off the RAM
    int64_t ipcAcc = 0;               // in 1/165 MHz units
    int mdvAcc = 0;
    int64_t rtcAcc = 0;
    int64_t ipcTime = 0;              // IPC machine cycles since power on (for BAUDx4)
    uint32_t frames = 0;
    void advance(int cycles);
    inline void contend(uint32_t a);

    // ZX8301
    uint8_t mc = 0;                   // display control: bit 1 off, bit 3 mode 8, bit 7 screen 2
    bool flash = false;
    uint32_t fb[W * H];
    void render();

    // ZX8302
    uint32_t rtc = 0;
    uint8_t status = 0x08;            // bit 1 TX full, bit 2 RX full, bit 3 MDV gap
    uint8_t irq = 0, irqMask = 0;
    uint8_t tcr = 0;
    int txBusy = 0;                   // cycles until the serial byte has gone
    uint8_t idr = 0;
    int ipcState = 0;
    bool ipcBusy = false, comdataToIpc = true, comdataFromIpc = true, comdataToCpu = true;
    void trigger(uint8_t line);
    void transmitIpc();
    void comctl();

    // IPC wiring
    uint8_t keyLatch = 0;
    uint8_t keys[8] = {};
    uint8_t ipcP2 = 0xFF;
    uint8_t ipcBus();
    uint8_t ipcPort2In();
    void ipcPort2Out(uint8_t v);
    int cpuLevel() const;

    // Microdrives
    static constexpr int MDV_SECTORS = 255, MDV_SECTOR = 686, MDV_IMAGE = MDV_SECTORS * MDV_SECTOR;
    static constexpr int PAIRS_HEADER = 14, PAIRS_BLOCK_GAP = 35, PAIRS_BLOCK = 269, PAIRS_SECTOR_GAP = 60;
    static constexpr int PAIRS_SECTOR = PAIRS_HEADER + PAIRS_BLOCK_GAP + PAIRS_BLOCK + PAIRS_SECTOR_GAP;
    static constexpr int TAPE_PAIRS = MDV_SECTORS * PAIRS_SECTOR;
    struct Mdv {
        std::vector<uint8_t> left, right, erased;   // the tape loop, a byte pair at a time
        bool loaded = false, dirty = false;
        bool selected = false;
        int pos = 0;
        void fromImage(const uint8_t* img);
        void toImage(uint8_t* img) const;
    } mdv[MDV_DRIVES];
    uint8_t mdvCtrl = 0;
    int gapLevel = -1;
    enum { SYNC_IDLE, SYNC_SEARCH, SYNC_DELIVER };
    int syncState = SYNC_IDLE;
    uint8_t mdvData[2] = {};
    uint8_t txBuf[2] = {};
    int txCount = 0;
    int motorFrames = 0;
    Mdv* selectedMdv();
    void mdvControl(uint8_t v);
    void mdvTick();
    void gapLine(bool gap);
    uint16_t txPop();

    // sound: the speaker on IPC P2.1
    bool speaker = false;
    double audioPos = 0, audioSum = 0;
    int audioLastT = 0;
    int16_t audioBuf[2048];
    int audioCount = 0;
    float dcIn = 0, dcOut = 0;
    void audioAdvance(int t);

    // Serial input: the IPC samples P2.0 itself; this is the line's waveform.
    bool rxSending = false;
    uint8_t rxByte = 0;
    int64_t rxStart = 0;
    bool rxLine();                    // the level on P2.0 now (true = mark)

    // typing F1 at the start-up screen (and the cartridge's BOOT runs)
    int autoF1 = 0;
};
