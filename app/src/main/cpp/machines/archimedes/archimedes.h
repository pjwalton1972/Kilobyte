// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn Archimedes A3000 (1989): an ARM2 at 8 MHz, MEMC (address translation
// and video/sound DMA), IOC (interrupts, timers, the keyboard link), VIDC
// (video and 8-channel sound) and a WD1772 with a 3.5-inch drive. RISC OS 3.11
// in 2 MB of ROM, 4 MB of RAM, a PCF8583 clock with the CMOS settings.
// Disks are ADFS D/E/L or DOS images (ADF, ADL, IMG).
#pragma once
#include "../../core/machine.h"
#include "../../core/arm2.h"
#include <deque>
#include <string>
#include <vector>

#include "../../core/acia6551.h"
#include "../../core/mc6854.h"

class Archimedes : public Machine, public BusArm {
public:
    // The serial port (a 6551 at &33B0000) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    // roms: RISC OS 3.11 (2 MB), then the 256-byte CMOS defaults.
    Archimedes(const uint8_t* roms, size_t len);

    static constexpr int W = 640, H = 512;
    static constexpr int CLOCK = 8000000;
    int width() const override { return W; }
    bool hasPrinter() const override { return true; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: the Archimedes key numbers (0x00 Escape ... 0x67 keypad Enter).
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
    // Hard disc (ADFS :4) on the ST506 controller: a raw image of 256-byte sectors.
    std::vector<uint8_t> takeHardDisk() override { hdDirty = false; std::fill(hdChunkDirty.begin(), hdChunkDirty.end(), 0); return hd; }
    void removeHardDisk() override { hd.clear(); hdChunkDirty.clear(); hdDirty = false; }
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override;
    // A new, empty ADFS hard disc (E format, 32 sectors x 8 heads), formatted and ready.
    static std::vector<uint8_t> makeHardDisc(int megabytes, const std::string& name);
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;
    ~Archimedes() override { Econet::net().detach(&adlc); }

    // Econet module: the ADLC at &33A0000, its interrupt on IOC FIQ bit 2.
    Mc6854 adlc;
    uint8_t econetStation = 0;
    int econetSub = 0;

    // BusArm
    uint32_t read32(uint32_t a) override;
    uint8_t read8(uint32_t a) override;
    void write32(uint32_t a, uint32_t v) override;
    void write8(uint32_t a, uint8_t v) override;
    uint32_t fetch(uint32_t a) override { return read32(a); }

    // test access
    ARM2& cpuForTest() { return cpu; }
    uint8_t peekPhys(uint32_t a) const { return ram[a & (RAM_SIZE - 1)]; }
    std::string debugInfo();
    int stepForTest() { int n = 0; return stepOne(nullptr, 0, n); }

private:
    ARM2 cpu;
    static constexpr uint32_t RAM_SIZE = 4 * 1024 * 1024;
    std::vector<uint8_t> ram = std::vector<uint8_t>(RAM_SIZE);
    std::vector<uint8_t> rom = std::vector<uint8_t>(2 * 1024 * 1024);
    uint8_t cmosDefault[256] = {};

    // MEMC
    bool latchRom = true;
    int pageSize = 0;                           // 0-3: 4K, 8K, 16K, 32K
    bool videoDma = false, soundDma = false, osMode = false;
    uint32_t vInit = 0, vStart = 0, vEnd = 0, vCur = 0, cInit = 0;
    uint32_t sStart = 0, sEnd = 0, sCur = 0, sEndCur = 0;
    int16_t pages[8192];                        // logical page -> physical page, -1 unmapped
    uint8_t ppl[8192];
    uint32_t ramRead32(uint32_t p) const { return uint32_t(ram[p] | ram[p + 1] << 8 | ram[p + 2] << 16 | ram[p + 3] << 24); }
    bool logical(uint32_t a, bool write, uint32_t& phys);
    void memcRegister(uint32_t a);
    void camWrite(uint32_t a);

    // IOC
    Acia6551 acia;
    void serialIrq();
    void econetIrq();
    uint8_t iocCtrl = 0xFF, irqA = 0x90, irqB = 0x40, fiq = 0x80, maskA = 0, maskB = 0, maskF = 0;
    uint8_t kartTx = 0, kartRx = 0;
    uint16_t timerLatch[4] = {}, timerOut[4] = {};
    int32_t timerCount[4] = {};
    int timerSub = 0;
    bool flyback = false;
    uint8_t iocRead(uint32_t reg);
    void iocWrite(uint32_t reg, uint8_t v);
    void updateIrqs();
    void iocTick(int cycles);

    // Keyboard (high level: the A3000 keyboard's protocol)
    enum KbState { KB_RAK1, KB_RAK2, KB_IDLE, KB_BACK, KB_ACK };
    KbState kbState = KB_RAK1;
    bool kbScanKeys = false, kbScanMouse = false;
    uint8_t kbSecond = 0;
    std::deque<uint8_t> kbEvents;               // key number | 0x80 for release
    int mouseDx = 0, mouseDy = 0, mouseButtons = 0, mouseFx = 0, mouseFy = 0;
    std::deque<uint8_t> toHost;                 // bytes on their way to the IOC
    int toHostDelay = 0, toKbDelay = 0;
    int pendingToKb = -1;
    void kbFromHost(uint8_t b);
    void kbSend(uint8_t b) { toHost.push_back(b); }
    void kbPoll();
    void kbSendMessage(uint8_t first, uint8_t second) { kbSend(first); kbSecond = second; kbState = KB_BACK; }

    // PCF8583 clock and CMOS RAM on I2C
    uint8_t cmos[256];
    bool sclOut = true, sdaOut = true, sdaSlave = true;
    int i2cState = 0, i2cBits = 0;
    uint8_t i2cByte = 0, i2cAddr = 0;
    bool i2cRead = false, i2cNack = false;
    int i2cPurpose = 0;
    void i2cWrite(bool scl, bool sda);
    uint8_t clockReg(int r);

    // VIDC
    uint32_t palette[16] = {}, border = 0, cursorPal[3] = {};
    uint32_t palRaw[20] = {};
    int hcr = 1024, hdsr = 200, hder = 840, hcsr = 0, vcr = 312, vdsr = 40, vder = 296, vcsr = 0, vcer = 0;
    int hRaw[2] = {0, 0};
    int bpp = 0, pixClock = 2;
    bool interlace = false;
    int soundFreq = 0;
    uint8_t stereo[8] = {4, 4, 4, 4, 4, 4, 4, 4};
    void vidcWrite(uint32_t v);
    uint32_t vidcColour(uint32_t v) const;
    int line = 0, lineCycles = 0;
    int cyclesPerLine() const;
    uint32_t fb[W * H];
    int outY = 0;
    void renderLine(int displayLine);
    void endOfDisplay();

    // Sound
    int16_t ulaw[256];
    int soundSub = 0, soundChan = 0;
    int32_t dacL[8] = {}, dacR[8] = {};
    uint8_t soundFifo[16];
    int soundFifoLen = 0, soundFifoPos = 0;
    int64_t sampleAcc = 0;
    int32_t mixL = 0, mixR = 0, mixN = 0;
    void soundTick(int cycles, int16_t* audio, int maxSamples, int& nSamples);

    // WD1772 and the drives
    struct Sector { uint8_t c, h, r, n; uint32_t offset; };
    struct Disk {
        std::vector<uint8_t> data;
        int tracks = 0, sides = 0, spt = 0, size = 0, first = 0;
        bool loaded = false, modified = false;
    };
    Disk disks[2];
    uint8_t prnData = 0;
    uint8_t latchA = 0xFF, latchB = 0;
    int drive = -1, side = 0;
    uint8_t fdcStatus = 0, fdcTrack = 0, fdcSector = 0, fdcData = 0, fdcCmd = 0;
    int headPos[2] = {0, 0};
    int fdcDir = 1;
    bool fdcDrq = false, fdcIntrq = false, fdcBusy = false;
    int fdcDelay = 0, fdcIndex = 0, fdcAddrSector = 0;
    uint64_t totalCycles = 0;
    std::vector<uint8_t> fdcBuf;
    size_t fdcPos = 0;
    bool fdcWriting = false, fdcMulti = false;
    uint32_t fdcWriteOffset = 0;
    int motorFrames = 0;
    uint8_t fdcRead(int reg);
    void fdcWrite(int reg, uint8_t v);
    void fdcCommand(uint8_t c);
    void fdcTick(int cycles);
    void fdcDone(uint8_t status);
    void fdcSetDrq(bool on);
    void fdcSetIntrq(bool on);
    bool findSector(int track, int sideNo, int sector, uint32_t& offset, int& size);
    bool setDisk(int d, const uint8_t* data, size_t len, std::string& err);

    // HD63463 (ST506) controller
    std::vector<uint8_t> hd, hdChunkDirty;
    bool hdDirty = false;
    uint8_t hdcBuf[272] = {};                   // 16 parameter bytes, then a 256-byte sector
    int hdcRp = 0, hdcWp = 0;
    uint8_t hdcStatus = 0, hdcSsb = 0, hdcCmd = 0, hdcOm1 = 0, hdcCul = 0;
    bool hdcDrq = false, hdcFirst = false;
    int hdcCyl = 0, hdcHead = 0, hdcSect = 0, hdcLen = 0, hdcTrack = 0;
    int hdcNc = 0, hdcNh = 0, hdcNs = 0;
    int hdcDelay = 0;
    void hdcWrite(uint32_t reg, uint16_t v);
    uint16_t hdcRead(uint32_t reg);
    void hdcTick(int cycles);
    void hdcIrq();
    void hdcError(uint8_t err);
    void hdcEndCommand();
    bool hdcCheck();
    size_t hdcOffset() const;
    void hdcAdvance();
    void hdcParams();
    void setHardDisc(const uint8_t* data, size_t len);
    void periph5Write(uint32_t a, uint8_t v);
    uint8_t ioRead(uint32_t a);
    void ioWrite(uint32_t a, uint32_t v, bool byte);
    int frames = 0;
    int stepOne(int16_t* audio, int maxSamples, int& nSamples);
};
