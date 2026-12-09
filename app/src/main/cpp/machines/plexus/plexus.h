// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Plexus P/20 (1984): a multi-user UNIX System V box. Two 68010s at 10 MHz
// share the memory: the DMA processor boots from the ROMs and runs the disk
// and serial I/O, the JOB processor runs UNIX. Between them and the RAM sits a
// paging MMU (4K pages, 2048 user and 2048 system entries, per-page RWX and a
// user id). Around them: four MK68564 dual UARTs (the console is the first
// one's channel B), an MC146818 clock, the CSR block and a SCSI port with an
// OMTI 5200 bridge to the hard disk. The console is drawn here as an 80 x 24
// VT100-style terminal.
//
// The hardware model follows Sprite_tm's plexus-p20 emulator (MIT licence).
#pragma once
#include "../../core/machine.h"
#include "../../core/m68000.h"
#include <deque>
#include <string>
#include <vector>

class Plexus : public Machine {
public:
    // The second serial port (UART A, channel A) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    // roms: U17 (32K, at 800000h), U15 (32K, at 808000h), then the 8 x 8 font (2K).
    Plexus(const uint8_t* roms, size_t len);

    static constexpr int COLS = 80, ROWS = 24, W = COLS * 8, H = ROWS * 16;
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 60.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys: ASCII (letters as capitals) or one of the KEY_ codes below.
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return false; }
    void tapeRewind() override {}
    void tapeEject() override {}
    std::vector<uint8_t> takeHardDisk() override { hdDirty = false; std::fill(hdChunkDirty.begin(), hdChunkDirty.end(), 0); return hd; }
    void removeHardDisk() override { hd.clear(); hdChunkDirty.clear(); hdDirty = false; }
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int, int) override {}
    int getOption(int id) const override;

    enum : int {
        KEY_SHIFT = 0x100, KEY_CTRL, KEY_CAPS,
        KEY_UP = 0x110, KEY_DOWN, KEY_RIGHT, KEY_LEFT,
        KEY_PF1 = 0x120, KEY_PF2, KEY_PF3, KEY_PF4,
    };

    // test access
    void typeForTest(const std::string& s) { for (char c : s) keyQueue.push_back(uint8_t(c)); }
    std::string screenText() const;
    M68000& cpuForTest(int i) { return cpu[i]; }
    int stepForTest(int i) { curCpu = i; return cpu[i].step(); }
    uint8_t peekPhys(uint32_t a) const { return ram[a & ramMask]; }

private:
    struct CpuBus : Bus68k {
        Plexus* m = nullptr; int id = 0;
        uint8_t read8(uint32_t a) override { return uint8_t(m->access(id, a, 1, false, 0)); }
        uint16_t read16(uint32_t a) override { return uint16_t(m->access(id, a, 2, false, 0)); }
        void write8(uint32_t a, uint8_t v) override { m->access(id, a, 1, true, v); }
        void write16(uint32_t a, uint16_t v) override { m->access(id, a, 2, true, v); }
        int iack(int level) override { return m->iack(id, level); }
    };
    CpuBus bus[2];
    M68000 cpu[2];
    int curCpu = 0;
    bool cpuInReset[2] = {false, false};
    int carry[2] = {0, 0};
    bool endSlice = false;

    // Memory
    static constexpr uint32_t RAM_SIZE = 2 * 1024 * 1024;
    static constexpr uint32_t ramMask = RAM_SIZE - 1;
    std::vector<uint8_t> ram = std::vector<uint8_t>(RAM_SIZE);
    uint8_t sram[0x4000] = {};
    uint8_t u17[0x8000], u15[0x8000];
    uint8_t font[0x800];
    uint32_t access(int id, uint32_t a, int size, bool write, uint32_t v);
    uint32_t device(int id, uint32_t a, int size, bool write, uint32_t v, uint8_t fc);
    int iack(int id, int level);

    // Interrupts: the level each vector is raised at, per CPU.
    uint8_t vectors[2][256] = {};
    void raiseInt(int vector, int level, int cpuId);
    void updateIpl(int cpuId);
    void raiseRtcInt();

    // MMU
    struct Desc { uint16_t w0, w1; };
    Desc desc[4096] = {};
    uint8_t mapId = 0;
    bool mapperOn = false;
    int forceA23 = 3;
    int mapAccess(uint32_t a, uint32_t flags) const;
    uint32_t mapAddr(uint32_t a, bool write, bool sys);
    void mapperWrite16(uint32_t off, uint16_t v);
    uint16_t mapperRead16(uint32_t off) const;

    // Parity error diagnostics
    int parityForce = 0;
    uint32_t parityErr[8] = {};
    int parityCount = 0;
    void parityCheck(int id, uint32_t a, int len);
    void parityWrite(uint32_t a, int len);

    // CSR
    uint16_t csr[16] = {};
    bool mbDiag = false;
    bool cpuIsReset(int id) const;
    void accessError(int id, int type, uint32_t addr, bool write);
    void csrUpdateScsi();
    void csrWrite16(uint32_t off, uint16_t v);
    uint16_t csrRead16(uint32_t off);
    void mmioWrite(uint32_t off);

    // Multibus (only its diagnostic loopback)
    void mbusError(uint32_t addr, bool read, bool busErr);

    // UARTs
    struct Uart {
        uint8_t regs[2][32];
        uint8_t rx[2], hasRx[2];
        int loopUs[2];
        bool intRaised;
    };
    Uart uart[4] = {};
    std::deque<uint8_t> keyQueue;
    void uartWrite(int n, uint32_t off, uint8_t v);
    uint8_t uartRead(int n, uint32_t off);
    void uartCheckInts(int n);
    void uartPoll(int n, int ch);
    void uartTick(int n, int us);

    // Clock
    uint8_t rtc[14] = {};
    int rtcUs = 0, rtcIntrUs = 0, rtcIntrMax = 0;
    uint8_t rtcRam[64] = {};
    void rtcSanitize();
    void rtcWrite(uint32_t off, uint8_t v);
    uint8_t rtcRead(uint32_t off);
    void rtcTick(int us);

    // SCSI and the hard disk (target 0)
    struct Scsi {
        uint8_t buf[4];
        int bytecount, pointer, reg, diag, state, stashed, lastReq, ptrMsb;
        uint8_t cmd[10];
        int selected, timeoutUs;
    } scsi = {};
    std::vector<uint8_t> databuf = std::vector<uint8_t>(256 * 512);
    std::vector<uint8_t> hd;
    std::vector<uint8_t> hdChunkDirty;                 // per 64K of the disk: written since the last flush
    bool hdDirty = false;
    void setHardDisk(const uint8_t* data, size_t len);
    uint8_t hdCmd[10] = {};
    int dmaRead(uint32_t a);
    int dmaWrite(uint32_t a, uint8_t v);
    void scsiSetReg(uint32_t v);
    void scsiInterrupts();
    void scsiPointerInt(int flags, bool on);
    void scsiTick(int us);
    bool hasDev(int id) const { return id == 0 && !hd.empty(); }
    int hdCommand(const uint8_t* cd, int len);
    int hdDataIn(uint8_t* msg, int buflen);
    void hdDataOut(const uint8_t* msg, int len);

    // The console terminal
    struct Cell { uint8_t ch, attr; };
    Cell screen[ROWS][COLS];
    int curX = 0, curY = 0, savedX = 0, savedY = 0, top = 0, bottom = ROWS - 1;
    uint8_t attr = 0, savedAttr = 0;
    bool wrapPending = false, autoWrap = true, cursorOn = true, appCursor = false, origin = false;
    int escState = 0;
    std::string escBuf;
    bool shift = false, ctrl = false, caps = false;
    int frames = 0;
    uint32_t fb[W * H];
    void termReset();
    void termPut(uint8_t c);
    void termCsi(char final);
    void lineFeed();
    void scrollUp(int t, int b, int n);
    void scrollDown(int t, int b, int n);
    void clearCells(int y, int x0, int x1);
    void sendString(const char* s) { while (*s) keyQueue.push_back(uint8_t(*s++)); }
    void render(uint32_t* pixels);
};
