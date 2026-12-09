// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Apple Macintosh Plus and 512Ke: 68000 at 7.8336 MHz, 512x342 black and white
// display, VIA 6522 (keyboard, real-time clock, sound and screen buffers, mouse
// button), Z8530 SCC (mouse movement), IWM with two 800K Sony drives (disks
// rebuilt as GCR tracks, so the ROM's own disk driver reads and writes them),
// and the PWM sound buffer. Both models use the Plus ROM (v3).
// The System disk sits in the internal drive and a game's disk in the external one.
#pragma once
#include "../../core/machine.h"
#include "../../core/m68000.h"
#include "../../core/via6522.h"
#include "../../core/ncr5380.h"
#include <string>
#include <vector>

class Mac : public Machine, public Bus68k {
public:
    // The modem port (SCC channel A) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    // roms: the Plus ROM (128K), then the System 6.0.8 disk (800K), then the System 3 disk (800K).
    Mac(const uint8_t* roms, size_t romLen);

    static constexpr int MODEL_PLUS = 1, MODEL_512KE = 2;
    static constexpr int W = 512, H = 342;
    static constexpr int CLOCK = 7833600;
    static constexpr int LINE = 352, LINES = 370, FRAME = LINE * LINES;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / FRAME; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys are Mac key codes (0-0x3A main keyboard, 0x40+ keypad and arrows).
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
    // The game disk (external drive), in the format it was loaded in.
    std::vector<uint8_t> diskImage() override;
    void diskEject() override;
    // SCSI hard disk (ID 0), read and written as a file.
    std::vector<uint8_t> takeHardDisk() override { return hd.take(); }
    void removeHardDisk() override { hd.clear(); }
    int attachHardDiskFile(const std::string& path) override { int r = hd.attachFile(path); if (r == 0) powerOn(); return r; }
    int flushHardDiskFile(const std::string& path) override { return hd.flushFile(path); }
    bool hdBootable() const;                 // an HFS partition with boot blocks: start from it, not the floppy
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Bus68k
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    int iack(int level) override { (void)level; return AUTOVECTOR; }
    void resetDevices() override;

    // test access
    uint8_t peek(uint32_t a) { return ram[a & (ramSize - 1)]; }
    M68000& cpuForTest() { return cpu; }
    void stepForTest() { step(cpu.step()); }
    bool insertDisk(int drive, const uint8_t* data, size_t len, std::string& err);

private:
    M68000 cpu;
    std::vector<uint8_t> rom;                // 128K
    std::vector<uint8_t> system6, system3;   // bundled System disks
    static constexpr uint32_t RAM_MAX = 0x400000;
    std::vector<uint8_t> ram;
    uint32_t ramSize = RAM_MAX;
    int model = MODEL_PLUS;
    bool overlay = true;
    uint32_t fb[W * H];
    uint64_t clock = 0;                      // CPU cycles since power on
    int lineCycle = 0, line = 0, frames = 0;
    int viaFrac = 0;
    int secondTimer = 0;
    void powerOn();
    void step(int c);
    void runOneFrame();
    // Run flat out through the memory test and while a disk drive is spinning.
    bool fastDisk = true;
    bool diskSeen = false;
    int keysDown = 0;                        // no turbo while typing: keys would repeat
    bool turbo() const {
        bool spinning = (drives[0].motor && drives[0].inserted) || (drives[1].motor && drives[1].inserted);
        return fastDisk && keysDown == 0 && (!diskSeen || spinning);
    }
    void endOfLine();
    void updateIrq();

    // ---- VIA
    Via6522 via;
    uint8_t viaRead(int reg);
    void viaWrite(int reg, uint8_t v);
    uint8_t portAOut() const { return uint8_t((via.ora & via.ddra) | (~via.ddra & 0x7F)); }
    uint8_t portBOut() const { return uint8_t((via.orb & via.ddrb) | (~via.ddrb & 0x87)); }
    uint8_t lastPortB = 0xFF;
    void portBChanged();

    // ---- keyboard (M0110A, through the VIA shift register)
    std::vector<uint8_t> keyQueue;
    int kbCmd = -1;                          // command being answered
    int kbTimer = 0;                         // cycles until the keyboard answers
    int kbInquiryLeft = 0;                   // an Inquiry waits up to 1/4 s for a key
    void kbPoll(int cycles);
    void kbReply(uint8_t v);

    // ---- real-time clock and parameter RAM (256 bytes, Plus style)
    uint8_t pram[256] = {};
    uint32_t rtcSeconds = 0;
    uint8_t rtcShift = 0;
    int rtcCount = 0;
    bool rtcReading = false;                 // sending a byte to the Mac
    int rtcState = 0;                        // 0 command, 1 extended 2nd byte, 2 write data
    int rtcAddr = 0;                         // pending address (-1 seconds etc.)
    uint8_t rtcCmd = 0;
    bool rtcDataOut = true;                  // the clock's data line, when it drives it
    void rtcByte(uint8_t b);

    // ---- SCC (mouse only: DCD interrupts)
    struct Scc {
        uint8_t wr[2][16];
        uint8_t ptr;
        bool dcd[2];                         // current DCD levels (A = X1, B = Y1)
        bool extPending[2];                  // external/status interrupt pending
        uint8_t rr0Latch[2];
        bool latched[2];
        // Channel A data (the modem port): received byte, interrupts pending.
        uint8_t rxA;
        bool rxAvail, rxIP, txIP;
        int32_t rxTime;
    } scc{};
    void sccSerial(int cycles);
    uint8_t sccRead(uint32_t a);
    void sccWrite(uint32_t a, uint8_t v);
    bool sccIrq() const;
    uint8_t sccRr0(int ch) const;

    // ---- mouse
    int mouseDx = 0, mouseDy = 0;
    bool mouseButton = false;
    bool mouseX2 = false, mouseY2 = false;
    int mouseTimer = 0;
    void mousePoll(int cycles);

    // ---- IWM and the two Sony drives
    struct Drive {
        std::vector<uint8_t> image;          // 400K or 800K of sectors
        std::vector<uint8_t> tags;           // 12 bytes per sector (DC42), else zeros
        bool dc42 = false;
        std::string dcName;
        bool present = false, inserted = false, locked = false, dirty = false, switched = false;
        int track = 0, sides = 2;
        bool stepIn = false;                  // DIRTN: 0 = towards higher tracks
        bool motor = false;
        // GCR track cache
        int cachedTrack = -1, cachedSide = -1;
        std::vector<uint8_t> nibs;
        bool nibsDirty = false;
    };
    Drive drives[2];
    uint8_t iwmLines = 0;                    // bit 0..3 CA0 CA1 CA2 LSTRB, 4 ENABLE, 5 SELECT, 6 Q6, 7 Q7
    uint8_t iwmMode = 0;
    uint64_t iwmEpoch = 0;
    int iwmLastPos = -1;
    uint64_t iwmWriteReady = 0;
    int motorOffTimer = 0;
    uint8_t iwmRead(int reg);
    void iwmWrite(int reg, uint8_t v);
    void iwmAccess(int reg);
    bool driveSense(const Drive& d) const;
    void driveControl(Drive& d);
    Drive& curDrive() { return drives[(iwmLines & 0x20) ? 1 : 0]; }
    int headSel() const { return (portAOut() & 0x20) ? 1 : 0; }
    static int sectorsOnTrack(int t) { return 12 - t / 16; }
    long sectorIndex(const Drive& d, int t, int side, int s) const;
    void buildTrack(Drive& d, int t, int side);
    void flushTrack(Drive& d);
    void ensureTrack(Drive& d);
    int trackPos(const Drive& d) const;

    // ---- SCSI: an NCR 5380 with one hard disk at ID 0
    Ncr5380 scsi;
    ScsiDisk hd;
    uint8_t scsiRead(uint32_t a) { return (a & 0x200) ? scsi.dmaRead() : scsi.read((a >> 4) & 7); }
    void scsiWrite(uint32_t a, uint8_t v) { if (a & 0x200) scsi.dmaWrite(v); else scsi.write((a >> 4) & 7, v); }

    // ---- video and sound
    void renderFrame();
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    int audioFrac = 0;
    double dcLevel = 0;
    int16_t lineSample = 0;
};
