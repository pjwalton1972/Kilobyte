// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sinclair ZX Spectrum 16K, 48K and 128K, the Amstrad-built grey +2 (a 128K
// with its own ROMs), the +2A/+2B and +3 (new paging, four ROMs, and on the +3
// a uPD765 with .DSK disks), and the Pentagon 128 clone with its Beta 128
// disk interface (TR-DOS, .TRD/.SCL). Tapes: TAP, TZX, PZX, CSW; snapshots:
// SNA, Z80, SZX; RZX input recordings play back.
#pragma once
#include "../../core/zxprinter.h"
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/tape.h"
#include "../../core/ay8912.h"
#include "../../core/fdc765.h"
#include "betadisk.h"
#include "interface1.h"

class Spectrum : public Machine, public Z80Bus {
public:
    enum Model { MODEL_16K = 16, MODEL_48K = 48, MODEL_128K = 128, MODEL_PLUS2 = 2, MODEL_PLUS2A = 4,
                 MODEL_PLUS3 = 3, MODEL_PENTAGON = 5 };

    // roms: 48K ROM, then 128K ROM 0 and ROM 1 (16K each), then the four +3 ROMs (64K),
    // then the two +2 ROMs, the two Pentagon ROMs, TR-DOS (16K) and the Interface 1 ROM (8K).
    Spectrum(const uint8_t* roms, size_t romLen, Model model);

    // Machine
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(clockHz) / frameT; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    // The 128K models' RS232 port (AY port A) goes to the WiFi modem.
    bool hasSerialPort() const override { return is128() && model != MODEL_PENTAGON; }
    // the ZX Printer, the 128's RS232 port (with the modem off) and the +2A and +3's printer port
    bool hasPrinter() const override { return true; }
    ZxPrinter zxPrinter;
    uint8_t lptData = 0, lptStrobe = 0;
    void setJoystick(uint8_t bits) override { kempston = bits & 0x1F; }
    // Kempston mouse.
    void setMouse(int dx, int dy, int buttons) override;
    bool hasMouse() const override { return true; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override;
    bool tapePlaying() const override { return tape.isPlaying(); }
    bool tapeLoaded() const override { return tape.loaded(); }
    void tapeRewind() override { tape.rewind(); }
    void tapeEject() override { tape.clear(); tapeAutoStarted = false; tapeRaw.clear(); tapeRawExt.clear(); tapeDirty = false; }
    std::vector<uint8_t> tapeImage() override { return tapeDirty ? tapeRaw : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return tapeRawExt; }
    std::vector<uint8_t> diskImage() override;
    void diskEject() override { fdc.eject(0); beta.eject(); if1.eject(0); }
    // Drive B, on the +3 (diskKind only bears on drive A)
    int floppyDrives() const override { return model == MODEL_PLUS3 ? 2 : 1; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override { if (d == 0) return diskImage(); Disk* k = d == 1 ? fdc.drive(1) : nullptr; return k ? k->save() : std::vector<uint8_t>(); }
    bool driveLoaded(int d) const override { return d == 0 ? getOption(OPT_DISK_LOADED) > 0 : d == 1 && const_cast<Fdc765&>(fdc).drive(1); }
    bool driveModified(int d) const override { if (d == 0) return getOption(OPT_DISK_MODIFIED) > 0; Disk* k = d == 1 ? const_cast<Fdc765&>(fdc).drive(1) : nullptr; return k && k->modified; }
    void driveEject(int d) override { if (d == 0) diskEject(); else if (d == 1) fdc.eject(1); }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Z80Bus
    uint8_t read(uint16_t a) override { return page[a >> 14][a & 0x3FFF]; }
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;

    Z80& cpuForTest() { return cpu; }

    // Keyboard matrix index = halfRow * 5 + bit (see SpectrumLayout.kt).
    static constexpr int KEY_CAPS = 0, KEY_SYM = 36, KEY_ENTER = 30, KEY_SPACE = 35;
    static constexpr int W = 320, H = 240;          // 32px / 24 lines of border
    void displayArea(int* r) const override { r[0] = 32; r[1] = 24; r[2] = 256; r[3] = 192; }

private:
    Model model;
    Z80 cpu;
    uint8_t rom48[0x4000], rom128[2][0x4000], romP3[4][0x4000], romP2[2][0x4000], romPent[2][0x4000], romTrdos[0x4000];
    uint8_t noMem[0x4000];       // unpopulated (the 16K's top 32K)
    bool hasPlus3 = false, hasPlus2 = false, hasPentagon = false;
    bool is128() const { return model != MODEL_48K && model != MODEL_16K; }
    bool amstrad() const { return model == MODEL_PLUS3 || model == MODEL_PLUS2A; }   // +2A/+3 paging
    uint8_t* rom128Page(int i) { return model == MODEL_PLUS2 ? romP2[i] : model == MODEL_PENTAGON ? romPent[i] : rom128[i]; }
    Model available(Model m) const;
    // Beta 128 (Pentagon): TR-DOS ROM appears while code runs at 3Dxx in the 48K ROM.
    BetaDisk beta;
    bool betaActive = false;
    // Interface 1 (16K, 48K, 128K and +2): plugged in once a cartridge goes in.
    Interface1 if1;
    uint8_t romIf1[0x4000];      // the 8K ROM, seen twice
    bool hasIf1 = false, if1Present = false, if1Active = false;
    bool if1Model() const { return model == MODEL_16K || model == MODEL_48K || model == MODEL_128K || model == MODEL_PLUS2; }
    int diskKind = 0;            // the drive the menu's disk actions mean: 0 +3/Beta, 1 Microdrive 1
    void betaPaging();
    uint8_t mouseX = 0, mouseY = 0, mouseButtons = 0;
    // .RZX playback: per frame, the opcode fetches before the interrupt and the port reads.
    struct Rzx {
        bool active = false;
        std::vector<uint32_t> fetches, inStart, inCount;
        std::vector<uint8_t> ins;
        size_t frame = 0, inPos = 0;
    } rzx;
    void runRzxFrame();
    // 128K RS232 on AY port A (bit 3 out, bit 7 in), for the WiFi modem.
    bool rsTxLevel = true, rsRxActive = false;
    bool rsIf1 = false;                    // the Interface 1's port (not the 128's) is in use
    int rsTxBit = -1;
    uint8_t rsTxByte = 0, rsRxByte = 0;
    int64_t rsTxStart = 0, rsRxStart = 0;
    int rsBitT() const;
    int64_t rsNow(int t) const;
    void rsTxWrite(bool level, int t);
    void rsTxAdvance(int64_t now);
    bool rsRxLine();
    uint8_t ram[8][0x4000];
    uint8_t* page[4];            // current memory map, 16K slots
    bool pageWritable[4];
    uint8_t port7ffd = 0, port1ffd = 0;
    int romIndex() const { return ((port1ffd >> 1) & 2) | ((port7ffd >> 4) & 1); }
    Fdc765 fdc;
    int motorFrames = 0;
    bool pagingLocked = false;
    uint8_t* screenRam() { return ram[(is128() && (port7ffd & 8)) ? 7 : 5]; }
    int intLen() const { return model == MODEL_PENTAGON ? 32 : is128() ? 36 : 32; }
    void updatePaging();
    bool rom48Paged() const;
    // Saving to tape: the loaded .TAP/.TZX (or a new .TAP) with the ROM's SAVEs added
    std::vector<uint8_t> tapeRaw;
    std::string tapeRawExt;
    bool tapeDirty = false;
    void trapSave();     // is the 48K BASIC ROM (with LD-BYTES) in slot 0?

    // timings (set per model)
    int frameT = 69888, lineT = 224, paperT = 14336;
    int clockHz = 3500000;
    void applyModel();

    uint8_t keys[8] = {0};       // 1 = pressed
    uint8_t kempston = 0;
    uint8_t border = 7;
    bool earOut = false;
    Tape tape;
    int64_t tapeFrac = 0;        // tape runs in 3.5 MHz T-states
    AY8912 ay;

    bool fastLoad = true, autoTape = true;
    bool tapeAutoStarted = false;
    int feReads = 0, quietFrames = 0;
    int romSteps = 0, allSteps = 0;
    bool uiMode = false;         // 128K menu / editor (ROM 0) is in charge

    // video
    uint32_t fb[W * H];
    int nextCell = 0;
    uint32_t frameCount = 0;
    int cellT(int cell) const;
    void updateDisplay(int t);
    void renderCell(int cell);

    // audio
    double tPerSample = 0;
    double audioPos = 0, audioSum = 0;
    int audioLastT = 0;
    int16_t audioBuf[2048];
    int audioCount = 0;
    float dcPrevIn = 0, dcPrevOut = 0;
    float beeperLevel() const;
    void audioAdvance(int t);

    // automatic typing (e.g. LOAD "" after inserting a tape)
    struct AutoKey { uint32_t frame; int key; bool down; };
    std::vector<AutoKey> autoKeys;
    void queueLoadCommand();

    void advanceTape(int dt);
    bool trapLoad();
    bool loadSNA(const uint8_t* d, size_t len, std::string& err);
    bool loadZ80(const uint8_t* d, size_t len, std::string& err);
    bool loadSZX(const uint8_t* d, size_t len, std::string& err);
    bool loadRZX(const uint8_t* d, size_t len, std::string& err);
    void setModel(Model m);      // switches model and resets
};
