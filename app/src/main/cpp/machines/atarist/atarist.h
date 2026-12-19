// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Atari 1040 STF/STFM: 68000 at 8 MHz with 1MB, the Shifter (320x200x16,
// 640x200x4, 640x400 mono), MFP 68901 (timers, interrupts), the IKBD keyboard
// processor (keyboard, mouse, joysticks) behind a 6850 ACIA, YM2149 sound, and
// a WD1772 floppy controller fed by the DMA chip (.ST and .MSA images).
// TOS 1.00, 1.02 and 1.04 (UK) are the three models.
#pragma once
#include "../../core/machine.h"
#include "../../core/m68000.h"
#include "../../core/ay8912.h"
#include "../../core/scsidisk.h"
#include <string>
#include <vector>
#include <deque>

class AtariST : public Machine, public Bus68k {
public:
    // The MFP's USART (the modem port) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: TOS 1.00, 1.02, 1.04 (192K each), in that order.
    AtariST(const uint8_t* roms, size_t romLen);

    static constexpr int MODEL_TOS100 = 100, MODEL_TOS102 = 102, MODEL_TOS104 = 104, MODEL_EMUTOS = 200;
    static constexpr int W = 704, H = 480;
    static constexpr int BORDER_X = 32, BORDER_Y = 40;
    static constexpr int CLOCK = 8010613;                 // PAL
    void displayArea(int* r) const override { r[0] = BORDER_X; r[1] = BORDER_Y; r[2] = 640; r[3] = 400; }

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy1 = bits; }
    void setMouse(int dx, int dy, int buttons) override;
    bool hasMouse() const override { return true; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> diskImage() override;
    void diskEject() override { disk = Disk(); }
    // ACSI hard disk (device 0), read and written as a file.
    std::vector<uint8_t> takeHardDisk() override { return hd.take(); }
    void removeHardDisk() override { hd.clear(); }
    int attachHardDiskFile(const std::string& path) override { int r = hd.attachFile(path); if (r == 0) powerOn(); return r; }
    int flushHardDiskFile(const std::string& path) override { return hd.flushFile(path); }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Bus68k
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    int iack(int level) override;
    static bool stBusErrorIo(uint32_t a);
    void resetDevices() override;

    // test access
    uint8_t peek(uint32_t a) { return a < RAM ? ram[a] : 0; }
    M68000& cpuForTest() { return cpu; }

private:
    M68000 cpu;
    static constexpr uint32_t RAM = 0x100000;
    static constexpr uint32_t TOS_SIZE = 0x30000;
    uint8_t ram[RAM];
    std::vector<uint8_t> tosRoms[4];          // TOS 1.00, 1.02, 1.04, EmuTOS
    int tosIndex() const { return model == MODEL_TOS100 ? 0 : model == MODEL_TOS102 ? 1 : model == MODEL_EMUTOS ? 3 : 2; }
    int model = MODEL_TOS104;
    const uint8_t* tos = nullptr;
    uint32_t fb[W * H];

    uint8_t memConfig = 0x05;

    // ---- Shifter / video
    uint16_t palette[16] = {};
    uint8_t res = 0, syncMode = 0x02;
    uint32_t videoBase = 0, videoCounter = 0;
    int line = 0, lineCycle = 0, frames = 0;
    bool vblPending = false, hblPending = false;
    int linesPerFrame() const { return (syncMode & 2) ? 313 : 263; }
    int cyclesPerLine() const { return (syncMode & 2) ? 512 : 508; }
    int firstLine() const { return (syncMode & 2) ? 63 : 34; }
    void endOfLine();
    void renderLine(int y);
    static uint32_t rgb(uint16_t c);

    // ---- MFP 68901
    struct Mfp {
        uint8_t gpip, aer, ddr, iera, ierb, ipra, iprb, isra, isrb, imra, imrb, vr;
        uint8_t tcr[4];          // A, B, C, D control (C and D share TCDCR)
        uint8_t tdr[4], tcount[4];
        uint8_t ucr, rsr, tsr;
        uint32_t prescaleCnt[4];
        uint8_t inputs;          // GPIP input lines
    } mfp{};
    uint64_t mfpFrac = 0;
    uint8_t mfpRead(int reg);
    void mfpWrite(int reg, uint8_t v);
    void mfpRequest(int channel);
    void mfpInput(int bit, bool level);
    void mfpRun(int cpuCycles);
    void mfpTimerTick(int t);
    // USART: the receive buffer and when the shifting bytes are done (MFP clocks).
    uint8_t udrRx = 0, udrTx = 0;
    bool txFull = false;
    int64_t usartTx = 0, usartRx = 0;
    void usartRun(uint32_t mfpTicks);
    int mfpPending() const;
    void updateIpl();

    // ---- ACIA + IKBD
    uint8_t aciaCr = 0, aciaSr = 0x02, aciaRx = 0;
    std::deque<uint8_t> ikbdOut;
    int ikbdDelay = 0;
    std::vector<uint8_t> ikbdCmd;
    int ikbdMouseMode = 0;            // 0 relative, 1 absolute, 2 keycode, 3 off
    bool ikbdJoyEvents = true, ikbdJoyEnabled = true, ikbdYBottom = false, ikbdPaused = false;
    int mouseThreshX = 1, mouseThreshY = 1;
    int absX = 0, absY = 0, absMaxX = 320, absMaxY = 200, absScaleX = 1, absScaleY = 1;
    int mouseDx = 0, mouseDy = 0, mouseButtons = 0, lastMouseButtons = 0;
    int absButtonEvents = 0;
    uint8_t joy1 = 0, lastJoy1 = 0, lastJoy0 = 0;
    void ikbdCommand(uint8_t b);
    void ikbdReset();
    void ikbdPoll(int cycles);
    void ikbdSend(uint8_t b) { ikbdOut.push_back(b); }
    void aciaUpdateIrq();
    uint8_t joyByte(uint8_t bits) const;

    // ---- YM2149
    AY8912 ym;
    uint8_t ymPortA = 0xFF;
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    double sampleAcc = 0, dcIn = 0, dcOut = 0;
    void soundRun(int cycles);

    // ---- DMA + WD1772
    struct Disk {
        std::vector<uint8_t> data;
        int tracks = 80, sides = 2, spt = 9;
        bool dirty = false, msa = false;
    };
    Disk disk;
    uint16_t dmaMode = 0;
    uint32_t dmaAddr = 0;
    uint8_t dmaSectors = 0;
    bool dmaError = false;
    uint8_t fdcStatus = 0, fdcTrack = 0, fdcSector = 1, fdcData = 0, fdcCmd = 0;
    int fdcHead = 0;                  // the head's real position
    int fdcDir = 1;
    int fdcBusy = 0;                  // cycles until the command finishes
    int motorTimer = 0;
    bool fdcIrq = false;
    // ---- ACSI: the hard disk on the DMA port
    ScsiDisk hd;
    bool acsiActive = false;          // a command is being sent to device 0
    bool acsiIrq = false;
    uint8_t acsiStatus = 0;
    void acsiByte(uint8_t b, bool first);
    void acsiTransfer();
    uint16_t dmaRead(int reg);
    void dmaWrite(int reg, uint16_t v);
    void fdcCommand(uint8_t c);
    void fdcFinish();
    void fdcPoll(int cycles);
    long sectorOffset(int track, int side, int sector) const;
    bool parseDisk(const uint8_t* d, size_t len, Disk& out, std::string& err);

    // ---- frame
    int frameCycles = 0;
    uint32_t lastBusError = 0;
    void powerOn();
    void step(int cycles);
};
