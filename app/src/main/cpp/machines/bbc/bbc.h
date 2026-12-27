// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn BBC Micro Model B: 6502 at 2 MHz, 6845 CRTC + video ULA (modes 0-6),
// SAA5050 teletext (mode 7), SN76489 sound, two 6522 VIAs, keyboard matrix,
// uPD7002 ADC (analogue joysticks), 6850 ACIA + serial ULA (UEF tapes) and an
// Acorn 1770 disc interface (SSD / DSD disc images) with DFS.
#pragma once
#include <functional>
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/via6522.h"
#include "../../core/uef.h"
#include "../../core/state.h"
#include "acornscsi.h"
#include "../../core/mc6854.h"
#include "../../core/tube.h"
#include "../../core/teletext.h"
#include "i8271.h"
#include "music5000.h"
#include "../../core/torchz80.h"
#include "../../core/livedisc.h"
#include <memory>
#include <string>
#include <vector>

class Bbc : public Machine, public Bus6502, private QuickBus {
public:
    // RS423 (the 6850 with the serial ULA set to RS423) goes to the WiFi modem.
    bool hasSerialPort() const override { return true; }
    // roms: MOS 1.20 (16K), BASIC II (16K), DFS (16K), teletext font (3 x 96 x 10 x 16),
    // then for the Master 128: MOS 3.20 (128K: the MOS and ROMs 9-15) and its default CMOS (64).
    Bbc(const uint8_t* roms, size_t romLen);
    ~Bbc() override { liveDiscDisconnect(); Econet::net().detach(&adlc); }   // a real disc: written back while the image is still here
    static constexpr int MODEL_B = 1, MODEL_A = 2, MODEL_BPLUS = 3, MODEL_BPLUS128 = 4, MODEL_ACW = 5, MODEL_TORCH = 6, MODEL_MASTER = 128, MODEL_COMPACT = 129;

    static constexpr int W = 768, H = 272;
    void displayArea(int* r) const override { r[0] = 64; r[1] = 8; r[2] = 640; r[3] = 256; }
    static constexpr int CLOCK = 2000000;
    static constexpr int KEY_BREAK = 0x80;
    // Key codes are the BBC's own key numbers: row * 16 + column (0x00-0x79).
    static constexpr int KEY_SHIFT = 0x00, KEY_CTRL = 0x01, KEY_RETURN = 0x49, KEY_SPACE = 0x62;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (128 * 312); }
    // One framebuffer pixel is a 16 MHz dot.
    double pixelAspect() const override { return 7.375 / 16.0; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override { tapeDeckPlay = play && !tapeEvents.empty(); }
    bool tapePlaying() const override { return tapeDeckPlay && motor && tapePos < tapeEvents.size(); }
    bool tapeLoaded() const override { return !tapeEvents.empty(); }
    void tapeRewind() override { tapePos = 0; tapeTimer = 0; }
    void tapeEject() override { tapeEvents.clear(); tapePos = 0; tapeDeckPlay = false; tapeDirty = false; }
    std::vector<uint8_t> tapeImage() override { return tapeDirty ? uefWrite(tapeEvents) : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "uef"; }
    std::vector<uint8_t> diskImage() override { return discModified && !live ? disc : std::vector<uint8_t>(); }
    void diskEject() override { liveDiscDisconnect(); disc.clear(); discModified = false; }
    // Drive 1 (the DFS's drives 1 and 3). A real disc through a Greaseweazle is always in drive 0.
    int floppyDrives() const override { return 2; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override { return d == 1 ? (drives[1].modified ? drives[1].data : std::vector<uint8_t>()) : d ? std::vector<uint8_t>() : diskImage(); }
    bool driveLoaded(int d) const override { return d >= 0 && d < 2 && !drives[d].data.empty(); }
    bool driveModified(int d) const override { return d >= 0 && d < 2 && drives[d].modified && !(d == 0 && live); }
    void driveEject(int d) override { if (d == 1) drives[1] = Drive(); else if (d == 0) diskEject(); }
    // a real disc through a Greaseweazle in drive 0
    bool liveDiscConnect(const std::string& port, int bus, int unit, bool drive80, std::string& err, int drive = 0) override;
    void liveDiscDisconnect() override;
    std::string liveDiscStatus() const override { return live ? live->status() : std::string(); }
    bool liveDiscConnected() const override { return live != nullptr; }
    void liveDiscReread() override { if (live) live->reread(); }
    // a Domesday LaserVision disc side in the VP415
    bool laserDiscInsert(const std::string& path, std::string& err) override;
    void laserDiscEject() override { vp.eject(); scsi.lv = nullptr; scsi.reset(); }
    std::string laserDiscStatus() const override;
    bool hasMouse() const override { return amxOn(); }
    void setMouse(int dx, int dy, int buttons) override;
    // Acorn Winchester (SASI) hard disc on the 1 MHz bus, for ADFS.
    int attachHardDiskFile(const std::string& path) override;
    int flushHardDiskFile(const std::string& path) override { (void)path; return hd.flush() ? 0 : 1; }
    void removeHardDisk() override;
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    const uint8_t* eepromForTest() const { return eeprom; }
    uint8_t peek(uint16_t a) { return a < 0x8000 ? ram[a & ramMask] : memRead(a); }
    void poke(uint16_t a, uint8_t v) { if (a < 0x8000) ram[a & ramMask] = v; }
    uint16_t pcForTest() const { return cpu.PC; }
    uint64_t cyclesForTest() const { return cycles; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    bool typingForTest() const { return !typeQueue.empty(); }
    // The printer on the parallel port (user VIA port A, ACK on CA1)
    bool hasPrinter() const override { return true; }
    // Type this in once the machine has started (a frame count from now).
    void typeLater(const std::string& s, int frames) { typeQueue += s; typeAtFrame = frameCount + uint32_t(frames); }
    const uint8_t* crtcForTest() const { return crtc; }
    uint8_t ulaForTest() const { return ulaCtrl; }

private:
    M6502 cpu;
    Via6522 sysVia, userVia;
    uint8_t ram[0x8000];
    uint8_t os[0x4000];
    std::vector<uint8_t> romSlot[16];
    // The user's sideways ROMs put in a socket they chose (ahead of the built-in
    // ones there), and ROM images loaded into sideways RAM banks, put back at power-on.
    std::vector<uint8_t> userRom[16], swImage[16];
    bool swOn = false;                  // Model A, B and B+: 64K of sideways RAM in banks 4-7
    int nextSocket = -1;                // (OPT_ROM_SOCKET)
    int swBank(int b) const;            // the sideways RAM bank's index in swram, or -1
    uint8_t romSel = 0;
    bool dfsFitted = true;              // the disc ROM is fitted (off for tapes, so PAGE is &E00)
    uint8_t ttxFont[3 * 96 * 160];
    uint64_t frameStartCycle = 0;
    bool frameDone = false;
    uint32_t frameCount = 0;

    uint8_t memRead(uint16_t a);
    const uint8_t* memAt(uint16_t a) const;
    const uint8_t* masterAt(uint16_t a) const;
    bool mapped = false;                // (page[]: see mapPages)
    void mapPages();
    void unmapPages();
    bool fast8271 = false, extras = false;      // what clock() has to look after (see noteFitted)
    void noteFitted();
    uint64_t served = 0, drawnTo = 0;       // cycles: chips run up to, picture drawn up to (see service)
    void service();
    uint64_t chipsDue = 0, extrasServed = 0;    // the same for the computer's own chips, and the add-ons
    bool chipsIrq = false;
    void whenDue();
    void dueNow() { due = chipsDue = 0; }
    void serviceExtras(int eighths, int sixteenths);
    int untilExtras() const;
    int netLag = 0;
    void drawUpToNow();
    void memWrite(uint16_t a, uint8_t v);
    uint8_t fredRead(uint16_t a);
    void fredWrite(uint16_t a, uint8_t v);

    // Winchester: on the Model B, ADFS 1.30 goes in ROM slot 13 while a hard disc is attached.
    DiskImage hd;
    AcornScsi scsi;
    // The Domesday system's LaserVision player on that SCSI bus (Master AIV)
    Vp415 vp;
    // A trackball (AMX mouse wiring) on the user port: X pulses on CB1 with the
    // direction on PB0, Y on CB2 with PB2, buttons on PB5 (left) and PB7 (right), low when pressed.
    bool amxOn() const { return scsi.lv != nullptr || amxWanted; }
    bool amxWanted = false;
    int amxDx = 0, amxDy = 0, amxButtons = 0, amxTimer = 0;
    double amxFracX = 0, amxFracY = 0;
    uint8_t amxPB = 0xFF;
    void amxStep();

    // Econet module: the ADLC at &FEA0, the station links read at &FE18 (Master
    // &FE38, both INTOFF), INTON at &FE20 (Master &FE3C). The network ROM goes in
    // socket 12 on the Model B (DNFS, or Amcom E-Net 6.14B) and 8 on the Master
    // (ANFS 4.25, or E-Net 6.23M).
    uint8_t econetStation = 0;          // 0 = no Econet module
    int econetRomKind = 0;              // 0 = Acorn, 1 = Amcom E-Net
    bool econetNmiOn = false;
    std::vector<uint8_t> netRom[4];     // DNFS, ANFS 4.25, E-Net B, E-Net M
    const std::vector<uint8_t>* econetRom() const {
        if (!econetStation) return nullptr;
        const auto& r = netRom[(econetRomKind ? 2 : 0) + (master ? 1 : 0)];
        return r.empty() ? nullptr : &r;
    }
    int econetSlot() const { return master ? 8 : 12; }
    void econetPower();
public:
    Mc6854 adlc;
    // The 6502 Second Processor, on the Tube at &FEE0 (Model B and Master).
    Tube tube;
    // Acorn's Teletext Adapter on the 1 MHz bus (option OPT_TELETEXT), with
    // its ATS ROM in sideways slot 0 (the Master's bank 0) while it's fitted.
    TeletextAdapter ttx;
    std::vector<uint8_t> ats;
    // The original disc interface: the Intel 8271 with Acorn's DFS for it
    // (0.90, 0.98 or 1.20), on the Model A and B when chosen.
    std::vector<uint8_t> dfs8271;
    I8271 fdc8271;
    Music5000 m5000;
    bool want8271 = false;
    bool on8271() const { return want8271 && !dfs8271.empty() && !master && !bplus && !acw; }
    bool atsOn() const { return ttx.fitted && ats.size() == 0x4000; }
    bool tubeOn = false;
    // The second processor: 0 none, 1 the 6502, 2 the 32016, 3 the Z80, 4 the Torch, 5 the 80186. The Cambridge
    // Workstation always has its 32016; the Compact has no Tube.
    int copro = 0, userCopro = 0;
    // The Torch Z80 Communicator (copro 4): its own board on the Tube
    // connector, driven by Torch's MCP ROM in the BBC (bank 15, BASIC moving to 11; 3 on the Master).
    TorchZ80 torch;
    bool torchOn = false;
    std::vector<uint8_t> mcpB, mcpBplus, mcpMaster;
    // (The Model B here has the 1770 disc upgrade, as the B+ has: the B+'s MCP
    // drives it; MCP ABL is for the B's original 8271.)
    const std::vector<uint8_t>& mcp() const { return master ? mcpMaster : !mcpBplus.empty() ? mcpBplus : mcpB; }
    bool hasTorch() const { return torch.hasRom() && mcp().size() >= 0x4000; }
    // SJ Research's ZNOS (freeware) runs the Z80 on Econet: fitted in bank 13
    // (10 when ADFS is there; 2 on the Master) while the Z80 Second Processor
    // and Econet are both on.
    bool adfsFitted() const { return hd.present() || discAdfs || acw; }
    std::vector<uint8_t> znos;
    bool znosOn() const { return copro == 3 && econetStation && znos.size() >= 0x4000; }
    // This BBC keeps the virtual wire's time as it runs (one machine should:
    // RetroBeeb Server runs several).
    bool keepsNetTime = true;
private:

    // ---- BBC Master 128
    bool master = false;
    int model = MODEL_B;
    // The B+: MOS 2.00, 20K of shadow screen RAM (lynne) that the display and
    // the MOS's screen code in &C000-&DFFF use when &FE34 bit 7 is set, 12K
    // of private RAM at &8000-&AFFF when ROMSEL bit 7 is, and on the B+ 128
    // sideways RAM in banks 0, 1, 12 and 13.
    // The Master Compact: a Master 128 without the Tube or the clock chip,
    // and Econet only with its add-on module; MOS 5.10 with ADFS 2.10, BASIC and UTILS in banks 13-15; its
    // settings in a PCD8572 EEPROM on the System VIA's PB4 (data) and PB5
    // (clock), I2C; a digital joystick on the user port.
    bool compact = false, hasCompact = false;
    uint8_t mos510[0x4000];
    std::vector<uint8_t> compactRom[16];
    uint8_t eeprom[128];
    struct I2c { bool scl = true, sda = true, out = true; int state = 0, bits = 0; uint8_t shift = 0, addr = 0; bool reading = false; } i2c;
    void i2cUpdate();
    bool bplus = false, hasBplus = false;
    uint8_t mosBplus[0x4000];
    // The Acorn Cambridge Workstation (the ABC 210 relaunched): the Business
    // Computer's B+ main board and its MOS 2.00 as the I/O processor, a 32016
    // with 4MB at 8 MHz running Panos, a Winchester and an ADFS floppy.
    bool acw = false, hasAcw = false;
    // The Torch CF240: a Model B with Torch's Z80 card built in, starting CPN from its MCP.
    bool torchModel = false;
    uint8_t mosAbc[0x4000];
    void applyCopro();
    std::unique_ptr<LiveDisc> live;
    static bool imdToRaw(const uint8_t* d, size_t n, std::vector<uint8_t>& out, std::string& kind);
    uint8_t bpRam[0x3000];
    uint8_t bpShadow = 0;
    bool bpShadowCpu() const { return (bpShadow & 0x80) && cpu.PC >= 0xC000 && cpu.PC < 0xE000; }
    int bpSwram(int bank) const {
        if (model != MODEL_BPLUS128) return -1;
        return bank == 0 ? 0 : bank == 1 ? 1 : bank == 12 ? 2 : bank == 13 ? 3 : -1;
    }
    uint16_t ramMask = 0x7FFF;          // the Model A has 16K: &4000-&7FFF is the same RAM again
    bool hasMaster = false;
    uint8_t mos320[0x4000];
    std::vector<uint8_t> masterRom[16];     // ROMs 9-15 from the MOS 3.20 image
    uint8_t lynne[0x5000];                  // shadow screen RAM, &3000-&7FFF
    uint8_t andy[0x1000];                   // private RAM at &8000-&8FFF
    uint8_t hazel[0x2000];                  // filing system RAM at &C000-&DFFF
    uint8_t swram[4][0x4000];               // sideways RAM: banks 4-7 (Master, Compact, a Model B's board); the B+ 128's 0, 1, 12, 13
    uint8_t acccon = 0;
    uint8_t cmos[64], cmosDefault[64];
    int cmosAddr = 0;
    bool cmosCe = false, cmosAs = false, cmosDs = false;
    bool shadowCpu() const {
        return (acccon & 4) || ((acccon & 2) && cpu.PC >= 0xC000 && cpu.PC < 0xE000);
    }
    uint8_t vram(uint16_t a) const {
        if (a >= 0x3000 && ((master && (acccon & 1)) || (bplus && (bpShadow & 0x80)))) return lynne[a - 0x3000];
        return ram[a & ramMask];
    }
    void masterWrite(uint16_t a, uint8_t v);
    uint8_t cmosRead(int reg) const;
    void cmosUpdate();
    uint8_t sheilaRead(uint16_t a);
    void sheilaWrite(uint16_t a, uint8_t v);
    static bool slowDevice(uint16_t a);
    void clock() { if (++cycles >= due) whenDue(); }
    void slowAccess();

    // system VIA: slow data bus, IC32 latch, keyboard
    uint8_t ic32 = 0xFF;
    bool keys[128] = {false};
    bool bootShift = false;             // SHIFT held for SHIFT+BREAK booting
    uint8_t joy = 0;
    void sysViaWritten(int reg);
    void updateSlowBus();
    bool keyDown(int row, int col) const;
    void setModel(int m) {
        model = m; compact = m == MODEL_COMPACT; master = m == MODEL_MASTER || compact;
        acw = m == MODEL_ACW;
        torchModel = m == MODEL_TORCH;
        bplus = m == MODEL_BPLUS || m == MODEL_BPLUS128 || acw;
        ramMask = m == MODEL_A ? 0x3FFF : 0x7FFF;
    }

    // CRTC 6845 and video ULA
    uint8_t crtcAddr = 0, crtc[18] = {0};
    uint8_t ulaCtrl = 0, ulaPal[16] = {0};
    int hc = 0, vc = 0, sc = 0, vadj = 0, vsyncLines = 0;
    uint16_t ma = 0, maBack = 0;
    bool hdisp = false, vdisp = false;
    bool cursorLine = false, cursorBlinkOn = false;
    int cursorDraw = 0;
    uint32_t crtcFrames = 0;
    int beamLine = 0, lineX = 0;
    uint32_t* fb = nullptr;             // the picture being drawn: runFrame's
    int fbLines = 0;                    // (none between frames)
    void crtcTick();
    void renderChar(bool displayed);
    bool renderRun(int k);
    void putPixels(int x, int n, uint32_t c);

    // SAA5050
    int ttxCol = 7, ttxBg = 0, ttxBank = 0, ttxHeldBank = 0;
    bool ttxGfx = false, ttxSep = false, ttxHold = false, ttxFlash = false, ttxDbl = false;
    bool ttxWasDbl = false, ttxNextDbl = false, ttxFlashOn = true;
    uint8_t ttxHeld = 0x20, ttxBuf[2] = {0xFF, 0xFF};
    int ttxFlashTime = 0;
    uint32_t colour[16];                // the palette as it shows now
    bool coloursReady = false;
    bool redrawn = false;               // the beam has been back to the top within this frame
    void ttxLineStart();
    void ttxRender(int x, uint8_t dat);

    // SN76489
    uint16_t snPeriod[4] = {0, 0, 0, 0};
    uint16_t snCount[4] = {0, 0, 0, 0};
    uint8_t snVol[4] = {15, 15, 15, 15};
    bool snOut[4] = {false, false, false, false};
    uint8_t snNoise = 0, snLatch = 0;
    uint16_t snLfsr = 0x4000;
    void snWrite(uint8_t v);
    void soundTick();
    float sampleAcc = 0;
    int sampleTicks = 0;
    double samplePos = 0;
    float dcIn = 0, dcOut = 0;
    int16_t audioBuf[2048];
    int audioCount = 0;

    // ACIA 6850, serial ULA and the cassette (UEF), one event per byte time
    uint8_t aciaCtrl = 0, aciaStatus = 0x02, aciaRx = 0, serialUla = 0;
    int32_t rsTxTime = 0, rsRxTime = 0;      // RS423: cycles until the byte in the shifter is done
    bool rs423() const { return (serialUla & 0x40) != 0; }
    int32_t rsByteTime(bool rx) const;
    void rsTick();
    bool motor = false;
    bool aciaIrq() const { return ((aciaStatus & 0x80) && (aciaCtrl & 0x80)) || ((aciaStatus & 0x02) && (aciaCtrl & 0x60) == 0x20); }
    std::vector<uint16_t> tapeEvents;   // 0x0xx byte, 0x100 carrier tone, 0x200 gap, 0x3xx baud /10
    size_t tapePos = 0;
    // Saving: the ACIA's bytes while the cassette motor runs go on the end of the tape
    bool tapeDirty = false;
    uint64_t lastTapeTx = 0;
    void tapeRecord(uint8_t b);
    int32_t tapeTimer = 0, byteTime = CLOCK / 120;
    bool tapeDeckPlay = false, fastTape = true;
    void tapeTick();
    bool loadUef(const uint8_t* d, size_t len, std::string& err);

    // uPD7002 ADC
    uint8_t adcStatus = 0x40, adcHigh = 0, adcLow = 0;
    int32_t adcTime = 0;
    void adcTick();

    // Acorn 1770 disc interface
    struct Drive {
        std::vector<uint8_t> data;
        bool dbl = false, modified = false;
        bool adfs = false;            // an ADFS disc (.adf, .adl): double density, 16 sectors a track
        bool fromImd = false;
        uint8_t head = 0;             // the track its head is over
    } drives[2];
    std::vector<uint8_t>& disc = drives[0].data;      // drive 0's, by their old names
    bool &discDouble = drives[0].dbl, &discModified = drives[0].modified, &discAdfs = drives[0].adfs, &discFromImd = drives[0].fromImd;
    uint8_t& headTrack = drives[0].head;
    // The drive the 1770 has selected; -1 with neither (or both).
    int fdcDrive() const { return (fdcCtrl & 3) == 1 ? 0 : (fdcCtrl & 3) == 2 ? 1 : -1; }
    bool rawDisc(Drive& d, const uint8_t* data, size_t len, const std::string& ext, std::string& err);
    uint8_t fdcCtrl = 0, fdcStatus = 0, fdcTrack = 0, fdcSector = 0, fdcData = 0, fdcCmd = 0;
    int stepDir = 1;
    int fdcPhase = 0;                   // 0 idle, 1 seeking, 2 reading, 3 writing, 4 read address
    int32_t fdcTimer = 0;
    int fdcPos = 0;
    bool fdcIntrq = false, fdcDrq = false, fdcType1 = true, motorOn = false, nmiLast = false;
    int32_t motorTimer = 0;
    uint8_t fdcBuf[256];
    std::vector<uint8_t> fdcTrackData;             // a track being written (formatted), as the computer sends it
    int fdcWait = 0;                            // how long the 1770 has waited for the computer's next byte
    void fdcFormatted(int side, bool fm);       // that track's sectors to the disc
public:
    void formatForTest(const std::vector<uint8_t>& stream, int track, int side, bool fm) { fdcCtrl = uint8_t(1 | (side << 2) | (fm ? 8 : 0)); headTrack = uint8_t(track); fdcTrackData = stream; fdcFormatted(side, fm); }
    uint8_t fdcStatusForTest() const { return fdcStatus; }
private:
    void fdcWrite(int reg, uint8_t v);
    uint8_t fdcRead(int reg);
    void fdcCommand(uint8_t v);
    void fdcTick();
    void fdcDone(uint8_t status);
    int sectorOffset(int drive, int track, int side, int sector) const;
    uint8_t type1Status() const;

    // autostart: keys typed through the keyboard matrix
    std::string typeQueue;
    int typeState = 0, typeTimer = 0;
    uint32_t typeAtFrame = 0;
    int shiftFrames = 0;
    void typeStep();
    static bool asciiKey(char c, int& key, bool& shift);
    void powerOn();
};
