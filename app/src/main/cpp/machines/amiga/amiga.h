// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore Amiga 500 (OCS, PAL): 68000 at 7.09 MHz, 512K chip RAM + 512K slow
// RAM, Kickstart 1.3 (or 2.04 for an A500+ with ECS Agnus and 1MB chip RAM).
// Agnus: beam counter, copper, blitter (area, fill and line modes), bitplane and
// sprite DMA. Denise: lores/hires, up to 6 planes, EHB, HAM, dual playfield,
// scrolling, 8 sprites (attached), collisions. Paula: interrupts, 4 audio DMA
// channels, disk DMA with MFM tracks built from ADF images, pots. Two 8520 CIAs:
// timers, TOD, keyboard serial, disk control, joystick fire buttons.
// Amiga 1200: 68EC020 at 14 MHz, 2 MB chip RAM, Kickstart 3.1 and the AGA chips
// (8 bitplanes, 256 colours from 24 bits, HAM8, FMODE wide fetches, wide
// sprites), with Gayle's IDE port for a hard disk.
#pragma once
#include "../../core/livetracks.h"
#include "../../core/machine.h"
#include "../../core/m68000.h"
#include <memory>
#include <string>
#include <vector>

class Amiga : public Machine, public Bus68k {
public:
    // Paula's serial port goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: Kickstart 1.3 (256K), then Kickstart 2.04 (512K) and 3.1 for the A1200 (512K) if present.
    Amiga(const uint8_t* roms, size_t romLen);

    static constexpr int MODEL_A500 = 500, MODEL_A500PLUS = 501, MODEL_A1200 = 1200;
    // Output: hires pixels across, lines doubled (interlace fills both fields).
    static constexpr int W = 720, H = 568;
    static constexpr int FIRST_X = 0xDC;            // hires pixel at the left edge (lores 0x6E)
    static constexpr int FIRST_LINE = 0x1A;
    static constexpr int CLOCK = 7093790;            // PAL CPU clock
    static constexpr int LINE_CCK = 227, LINES = 312;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (2.0 * LINE_CCK * LINES); }
    void displayArea(int* r) const override { r[0] = 2 * (0x81 * 2 - FIRST_X) / 2; r[1] = (0x2C - FIRST_LINE) * 2; r[2] = 640; r[3] = 512; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys are Amiga raw key codes (0x00-0x67).
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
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
    // DF1: (drive 1), when OPT_SECOND_DRIVE connects it
    int floppyDrives() const override { return df1Connected ? 2 : 1; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override;
    bool driveLoaded(int d) const override { return (d == 0 || d == 1) && drv[d].inserted; }
    bool driveModified(int d) const override { return (d == 0 || d == 1) && (drv[d].dirty || drv[d].trackDirty); }
    void driveEject(int d) override;
    // A real disk through a Greaseweazle, as DF0: or DF1:
    bool liveDiscConnect(const std::string& port, int bus, int unit, bool drive80, std::string& err, int drive) override;
    void liveDiscDisconnect() override;
    std::string liveDiscStatus() const override { return drv[0].live ? drv[0].live->status() : drv[1].live ? drv[1].live->status() : std::string(); }
    bool liveDiscConnected() const override { return drv[0].live || drv[1].live; }
    void liveDiscReread() override { for (auto& d : drv) if (d.live) d.live->discChanged(); }
    bool liveDiscCopy(bool start) override;
    int liveDiscCopied(std::vector<uint8_t>& image, int& bad) override;
    // A hard disk (an HDF image, with or without a Rigid Disk Block): the A1200's on its IDE port, the others' on a board (hdboard.cpp).
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override;
    std::vector<uint8_t> takeHardDisk() override;
    void removeHardDisk() override;
    // A new hard file: one empty FFS (DOS\1) partition, as WinUAE makes them.
    // (Kickstart 1.3 has only the old file system: oldFs makes one it can use.)
    static std::vector<uint8_t> makeHardDisk(int megabytes, const std::string& name, bool oldFs = false);
    bool hdUnreadable() const;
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
    uint16_t peek16(uint32_t a) const { a &= chipMask & ~1u; return uint16_t(chip[a] << 8 | chip[a + 1]); }
    uint8_t peek(uint32_t a) const { return chip[a & chipMask]; }
    M68000& cpuForTest() { return cpu; }
    void stepForTest() { step(cpu.step()); }
    // Paula serial (in colour clocks).
    uint16_t serper = 0x174, serRx = 0;
    uint8_t serTxData = 0;
    bool serTxFull = false;
    int32_t serTxTime = 0, serRxTime = 0;
    void serialCck();
    int vposForTest() const { return vpos; }
    int hposForTest() const { return hpos; }
    int framesForTest() const { return frames; }
    void dumpRegs() const {
        printf("bplcon0 %04X con1 %04X con2 %04X mod %d/%d ddf %02X-%02X diw %04X-%04X dmacon %04X intena %04X intreq %04X cop1 %06X cop2 %06X\n",
               bplcon0, bplcon1, bplcon2, bpl1mod, bpl2mod, ddfstrt, ddfstop, diwstrt, diwstop, dmacon, intena, intreq, cop1lc, cop2lc);
        for (int i = 0; i < 8; i++) printf("bpl%d %06X ", i + 1, bplpt[i]);
        printf("\ncolors:"); for (int i = 0; i < 8; i++) printf(" %06X", color[i]); printf(" fmode %04X con3 %04X con4 %04X\n", fmode, bplcon3, bplcon4);
    }

private:
    M68000 cpu;
    std::vector<uint8_t> kick13, kick204, kick31;
    const uint8_t* kick = nullptr;
    uint32_t kickMask = 0x3FFFF;
    int model = MODEL_A500;
    bool aga() const { return model == MODEL_A1200; }
    bool ecs() const { return model != MODEL_A500; }
    std::vector<uint8_t> chip, slow;
    uint32_t chipMask = 0x7FFFF;
    bool overlay = true;
    uint32_t fb[W * H];
    int frames = 0;
    uint64_t clock = 0;
    int cpuFrac = 0;                                 // CPU cycles not yet turned into colour clocks
    void powerOn();
    void step(int cycles);
    void cck();                                      // advance the chipset one colour clock
    void endOfLine();
    void startFrame();
    void updateIpl();
    void runOneFrame();
    bool fastDisk = true;
    int keysDown = 0;
    // Loading runs flat out, but not while sound is playing: demos and games that
    // stream from disk with music going (9 Fingers) must run at real speed.
    int soundFrames = 0;                             // frames since audio was last heard
    bool turbo() const {
        if ((drv[0].live && drv[0].motor) || (drv[1].live && drv[1].motor)) return false;      // a real drive has its own speed
        return fastDisk && keysDown == 0 && soundFrames > 50 && ((drv[0].motor && drv[0].inserted) || (drv[1].motor && drv[1].inserted));
    }

    uint16_t chipRead16(uint32_t a) const { a &= chipMask & ~1u; return uint16_t(chip[a] << 8 | chip[a + 1]); }
    void chipWrite16(uint32_t a, uint16_t v) { a &= chipMask & ~1u; chip[a] = uint8_t(v >> 8); chip[a + 1] = uint8_t(v); }

    // ---- custom registers
    uint16_t customRead(uint32_t reg);
    void customWrite(uint32_t reg, uint16_t v, bool fromCopper = false);
    uint16_t dmacon = 0, intena = 0, intreq = 0, adkcon = 0;
    bool dmaOn(int bit) const { return (dmacon & 0x200) && (dmacon & (1 << bit)); }
    uint16_t potgo = 0;
    uint16_t lastBus = 0;

    // ---- beam
    int hpos = 0, vpos = 0;
    bool lof = true;                                 // long frame (interlace)
    int linesThisFrame() const { return (bplcon0 & 4) && lof ? LINES + 1 : LINES; }

    // ---- copper
    uint32_t cop1lc = 0, cop2lc = 0, copPc = 0;
    enum CopState { COP_STOP, COP_FETCH, COP_WAIT, COP_SKIP_CHECK } copState = COP_STOP;
    uint16_t copIr1 = 0, copIr2 = 0;
    int copDelay = 0;
    bool copDanger = false;
    void copperCycle();
    bool copperCompare(uint16_t ir1, uint16_t ir2) const;

    // ---- blitter
    uint16_t bltcon0 = 0, bltcon1 = 0, bltafwm = 0xFFFF, bltalwm = 0xFFFF;
    uint32_t bltpt[4] = {};                          // A B C D
    int16_t bltmod[4] = {};
    uint16_t bltdat[3] = {};                         // A B C data registers
    int bltBusy = 0;                                 // colour clocks until the blit "finishes"
    bool bltZero = true;
    bool bltPending = false;
    uint16_t bltsizeH = 0, bltsizeV = 0;
    void blitStart(int h, int v);
    void blitArea(int w, int h);
    void blitLine(int h);

    // ---- bitplanes (Agnus fetch)
    uint16_t bplcon0 = 0, bplcon1 = 0, bplcon2 = 0, bplcon3 = 0x0C00, bplcon4 = 0x0011, fmode = 0, diwhigh = 0;
    bool diwhighValid = false;
    uint32_t bplpt[8] = {};
    int16_t bpl1mod = 0, bpl2mod = 0;
    uint16_t ddfstrt = 0, ddfstop = 0, diwstrt = 0, diwstop = 0;
    bool vdiw = false;                               // inside the vertical display window
    int fetchStart = -1, fetchWords = 0, fetchDone = 0, fetchHires = 0, fetchPlanes = 0;
    int fetchUnit = 8, fetchMult = 1, fetchRes = 0;   // CCKs per unit, words per unit, 0 lores 1 hires 2 shres
    int planeCount(uint16_t con0) const;
    void lineFetchSetup();
    void fetchUpTo(int h);
    // Plane data laid out per super-hires pixel for the current line (bit n = plane n+1).
    static constexpr int LINE_BITS = 2048;
    uint8_t lineBits[LINE_BITS];
    int lineBitsMin = LINE_BITS, lineBitsMax = 0;

    // ---- Denise: register changes during the line, applied as pixels are drawn
    struct DEvent { int hx; uint16_t reg; uint32_t val; };   // reg 0x1000+n: palette entry n
    std::vector<DEvent> events;
    uint32_t color[256] = {};                        // 24-bit RGB
    uint32_t dColor[256] = {};                       // Denise's copy while drawing
    uint16_t dBplcon0 = 0, dBplcon1 = 0, dBplcon2 = 0, dBplcon3 = 0x0C00, dBplcon4 = 0x0011, dFmode = 0;
    void deniseWrite(uint16_t reg, uint16_t v);
    void renderLine();
    static uint32_t rgb12(uint16_t v) {
        uint32_t r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
        return (r * 17) << 16 | (g * 17) << 8 | (b * 17);
    }
    void colorWrite(int reg, uint16_t v);
    uint16_t clxcon = 0, clxdat = 0;

    // ---- sprites
    struct Sprite {
        uint32_t pt = 0;
        uint16_t pos = 0, ctl = 0;
        uint64_t data = 0, datb = 0;
        int vstart = 0, vstop = 0;
        bool dmaActive = false;                      // between vstart and vstop
        bool fetchedCtl = false;
        // Denise side
        bool armed = false;
        uint16_t dPos = 0, dCtl = 0;
        uint64_t dData = 0, dDatb = 0;
        int shiftLeft = 0, width = 16;
        uint64_t shA = 0, shB = 0;
    } spr[8];
    void spriteDma();

    // ---- Paula: audio
    struct Audio {
        uint32_t lc = 0, pt = 0;
        uint16_t len = 0, per = 0, vol = 0, dat = 0;
        int lenLeft = 0;
        int counter = 0;
        int state = 0;                               // 0 idle, 2/3 playing high/low byte
        bool dmaWas = false;
        int8_t out = 0;
        uint16_t buf = 0;
    } aud[4];
    void audioTick(int n);
    void audioDmaChange();
    int audioAcc = 0;
    double filtL = 0, dcBlock = 0, dcIn = 0;
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    void audioSample();

    // ---- Paula: disk
    struct Disk {
        std::vector<uint8_t> image;                  // 901120 bytes (ADF)
        bool inserted = false, writeProtected = false, dirty = false;
        bool motor = false, selected = false;
        bool changed = true;                         // /CHNG low until a step with a disk in
        int cyl = 0, side = 0;
        bool dirIn = false;
        std::vector<uint16_t> track;                 // MFM words of the current track
        int trackCyl = -1, trackSide = -1;
        bool trackDirty = false;
        int pos = 0;                                 // word under the head
        int wordTimer = 0;
        uint32_t id = 0xFFFFFFFF;
        int idBit = 0;
        bool newWord = false;                        // diskTick: a word has just come under the head
        // a real disk through a Greaseweazle: its track as cells, read and written bit by bit
        std::unique_ptr<LiveTracks> live;
        LiveTracks::Ptr liveTrack;                   // the track as it came, and as it is if the Amiga has written to it
        LiveTracks::Cells written;
        size_t bitPos = 0, writeStart = 0;
        int liveChanges = 0, liveOut = 0;            // liveOut: frames the Amiga still sees an empty drive after a change
    } drv[2];                                        // DF0: and the external DF1:
    Disk& dsk = drv[0];
    bool df1Connected = false;                       // an external drive on SEL1 (OPT_SECOND_DRIVE)
    int loadDrive = 0;                               // the drive load() puts an ADF in
    uint32_t dskpt = 0;
    uint16_t dsklen = 0, dsklenPrev = 0, dsksync = 0x4489, dskbytr = 0;
    int dskDmaLeft = 0;
    bool dskDmaWrite = false, dskWaitSync = false;
    void diskTick();
    bool liveTurn(Disk& d, int unit);
    void livePaula(Disk& d);
    void liveWritten(Disk& d);
    void liveFrame(Disk& d);
    void diskWord(uint16_t w, bool sync);
    uint16_t liveShift = 0;
    int liveBits = 0;
    void buildTrack(Disk& dsk);
    void flushTrack(Disk& dsk);
    void flushTracks() { flushTrack(drv[0]); flushTrack(drv[1]); }
    void diskStep(Disk& dsk);
    uint8_t lastCiaBPrb = 0xFF;

    // ---- CIAs
    struct Cia {
        uint8_t pra = 0xFF, prb = 0xFF, ddra = 0, ddrb = 0;
        uint16_t ta = 0xFFFF, tb = 0xFFFF, taLatch = 0xFFFF, tbLatch = 0xFFFF;
        uint8_t cra = 0, crb = 0;
        uint8_t icr = 0, icrMask = 0;
        uint32_t tod = 0, todLatch = 0, alarm = 0;
        bool todLatched = false, todStopped = false;
        uint8_t sdr = 0;
        bool taReload = false, tbReload = false;
    } cia[2];
    int eclockFrac = 0;
    uint8_t ciaRead(int n, int reg);
    void ciaWrite(int n, int reg, uint8_t v);
    void ciaTick(int n);
    void ciaTod(int n);
    void ciaIrqCheck();
    uint8_t ciaAPortA();

    // ---- keyboard
    std::vector<uint8_t> keyQueue;
    int kbTimer = 0;
    bool kbWaitAck = false;
    int kbAckTimer = 0;
    void kbPoll(int n);

    // ---- Gayle and its IDE port (A1200)
    std::vector<uint8_t> hdImage;                    // what the drive sees (a synthetic RDB in front if needed)
    size_t hdPrefix = 0;                             // bytes of synthetic RDB before the file's data
    std::vector<uint8_t> hdChunkDirty;
    bool hdDirty = false;
    int hdCyl = 0, hdHeads = 16, hdSecs = 63;
    uint8_t ideReg[8] = {};                          // error/feature, count, sector, cyl lo, cyl hi, drive/head, status
    uint8_t ideCmd = 0, ideStatus = 0x50, ideError = 0, ideDevCtl = 0;
    uint8_t ideBuf[512];
    int ideBufPos = 0, ideBufLen = 0, ideSectorsLeft = 0;
    bool ideWriting = false, ideMulti = false;
    int ideMultiCount = 1;
    uint8_t gayleCs = 0, gayleIrq = 0, gayleInten = 0, gayleCfg = 0, gayleIdCount = 0;
    uint8_t gayleRead(uint32_t a);
    void gayleWrite(uint32_t a, uint8_t v);
    uint16_t ideRead16(uint32_t a);
    void ideWrite16(uint32_t a, uint16_t v);
    uint8_t ideReadReg(int r);
    void ideWriteReg(int r, uint8_t v);
    void ideCommand(uint8_t c);
    uint32_t ideLba() const;
    void ideSetLba(uint32_t lba);
    bool ideReadSector();
    void ideWriteSector();
    void ideIrq();
    void setHardDisk(const uint8_t* data, size_t len);
    // ---- the A500's hard disk board (hdboard.cpp)
    bool hdBoard = false, hdHold = false;            // hdBoard: there since it was switched on or reset
    uint32_t hdBoardBase = 0;                        // where Kickstart has put it, 0 if it hasn't
    uint8_t hdBoardLow = 0, hdSense = 0, hdAsc = 0;
    uint16_t hdBoardHigh = 0;
    bool onBoard(uint32_t a) const { return hdBoard && (hdBoardBase ? (a & 0xFF0000) == hdBoardBase : a >= 0xE80000 && a < 0xE90000); }
    uint8_t boardRead(uint32_t a);
    void boardWrite(uint32_t a, uint8_t v);
    void boardWrite16(uint32_t a, uint16_t v);
    uint32_t busLong(uint32_t a);
    void busLong(uint32_t a, uint32_t v);
    const uint8_t* hdBlock(uint32_t n, const char* id) const;
    const uint8_t* hdRdb() const;
    const uint8_t* hdFileSystem(uint32_t type, bool& missing) const;
    uint32_t hdLoadSeg(const uint8_t* fshd, uint32_t at);
    void hdPartition(uint32_t rec);
    void hdFsLoad(uint32_t rec);
    void hdRequest(uint32_t io);
    void hdScsi(uint32_t io);
    bool hdMove(uint64_t at, uint32_t mem, uint32_t len, bool write);

    // ---- input
    uint8_t joy = 0;
    int mouseX = 0, mouseY = 0;                      // counters (8 bits each)
    int mouseDx = 0, mouseDy = 0;
    int mouseButtons = 0;
};
