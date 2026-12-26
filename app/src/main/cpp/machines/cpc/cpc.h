// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Amstrad CPC 464 and 6128.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/tape.h"
#include "../../core/ay8912.h"
#include "../../core/fdc765.h"
#include "../../core/taperecorder.h"

class Cpc : public Machine, public Z80Bus {
public:
    enum Model { MODEL_464 = 464, MODEL_6128 = 6128 };

    // roms: 464 OS+BASIC (32K), 6128 OS+BASIC (32K), AMSDOS (16K), Amstrad RS232 (8K).
    // With the WiFi modem on, the Amstrad RS232 interface is fitted: its ROM
    // as upper ROM 1 (|TERMINAL etc.), a Z80 DART at &FADC and an 8253 at &FBDC.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    Cpc(const uint8_t* roms, size_t romLen, Model model);

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 4000000.0 / FRAME_T; }
    double pixelAspect() const override { return 0.5; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override;
    bool tapePlaying() const override { return tape.isPlaying(); }
    bool tapeLoaded() const override { return tape.loaded(); }
    void tapeRewind() override { tape.rewind(); }
    void tapeEject() override { tape.clear(); tapeRaw.clear(); tapeRawExt.clear(); tapeDirty = false; rec.take(); }
    std::vector<uint8_t> tapeImage() override { if (!motor) flushRecording(); return tapeDirty ? tapeRaw : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return tapeRawExt; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;
    std::vector<uint8_t> diskImage() override;
    void diskEject() override { fdc.eject(0); }
    // Drive B, on the computers with drives
    int floppyDrives() const override { return model == MODEL_6128 ? 2 : 1; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override { Disk* k = d == 0 || d == 1 ? fdc.drive(d) : nullptr; return k ? k->save() : std::vector<uint8_t>(); }
    bool driveLoaded(int d) const override { return (d == 0 || d == 1) && const_cast<Fdc765&>(fdc).drive(d); }
    bool driveModified(int d) const override { Disk* k = d == 0 || d == 1 ? const_cast<Fdc765&>(fdc).drive(d) : nullptr; return k && k->modified; }
    void driveEject(int d) override { if (d == 0 || d == 1) fdc.eject(d); }
    void typeForTest(const std::string& text) { typeText(text, frameCount); }

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;

    static constexpr int W = 768, H = 272;       // 48 x 16 pixel characters, 272 lines
    // The standard 40 x 25 character screen.
    void displayArea(int* r) const override { r[0] = 64; r[1] = 36; r[2] = 640; r[3] = 200; }
    static constexpr int FRAME_T = 79872;        // 312 lines x 64 us at 4 MHz

    // key codes = row * 8 + bit
    static constexpr int KEY_RETURN = 18, KEY_SHIFT = 21, KEY_SPACE = 47;

private:
    Model model;
    Z80 cpu;
    uint8_t os[2][0x4000], basic[2][0x4000], amsdos[0x4000], rs232Rom[0x4000];
    bool hasRs232Rom = false;
    // Amstrad RS232: DART channel A to the modem; the 8253 sets its bit rate
    struct Dart {
        uint8_t wr[2][8]; uint8_t ptr[2];
        uint8_t rx; bool rxAvail;
        int32_t rxTime;
    } dart{};
    uint16_t pitCount[3] = {13, 13, 13}; uint8_t pitMode[3] = {3, 3, 3}; bool pitHi[3] = {false, false, false};
    uint8_t dartRead(int reg);
    void dartWrite(int reg, uint8_t v);
    void dartTick(int t);
    uint8_t ram[8][0x4000];

    // gate array
    uint8_t gaPen = 0, gaInk[17] = {0};
    uint8_t gaMode = 1, gaPendingMode = 1;
    bool lowerRom = true, upperRom = true;
    uint8_t ramConfig = 0, romSelect = 0;
    uint8_t lptOut = 0;                 // the last byte on the printer port
    int gaCounter = 0, vsyncDelay = 0;
    bool irq = false;
    uint32_t inkRgb[17];
    void updateInk(int pen);
    int bank(int slot) const;
    const uint8_t* upperRomData() const;
    int sysIdx() const { return model == MODEL_6128 ? 1 : 0; }

    // CRTC 6845
    uint8_t crtcSel = 0, crtc[18] = {0};
    int hcc = 0, vcc = 0, ra = 0, adjustCount = 0;
    bool inAdjust = false, vDisp = true;
    uint16_t maRow = 0;
    bool hsync = false, vsync = false;
    int hsyncLeft = 0, vsyncLeft = 0;
    int crtcT = 0;
    void crtcStep();
    void lineEnd();
    void newFrame();
    void hsyncStart();
    void hsyncEnd();
    void vsyncStart();
    void crtcCatchUp(int t);

    // monitor beam position
    int monX = 1000, monY = 1000;
    uint32_t fb[W * H], fbOut[W * H];

    // PPI 8255
    uint8_t ppiA = 0, ppiC = 0, ppiCtrl = 0x82;
    void ppiWriteC(uint8_t v);
    uint8_t ppiReadA();
    void psgControl();

    AY8912 ay;
    uint8_t keys[10] = {0};
    uint8_t joy = 0;

    Tape tape;
    int64_t tapeFrac = 0;
    bool motor = false, autoTape = true, tapeByMotor = false;

    Fdc765 fdc;
    std::string diskRunName;     // file to RUN after inserting a disk

    // audio
    double tPerSample = 4000000.0 / SAMPLE_RATE;
    double audioPos = 0;
    int audioLastT = 0;
    int16_t audioBuf[2048];
    int audioCount = 0;
    float dcPrevIn = 0, dcPrevOut = 0;
    void audioAdvance(int t);

    // automatic typing
    struct AutoKey { uint32_t frame; int key; bool down; };
    std::vector<AutoKey> autoKeys;
    uint32_t frameCount = 0;
    // Saving to tape: the cassette output (PPI port C bit 5) recorded while the
    // motor runs, added to the loaded .CDT (or a new one) as CSW blocks.
    TapeRecorder rec;
    std::vector<uint8_t> tapeRaw;
    std::string tapeRawExt;
    bool tapeDirty = false;
    void flushRecording();
    void typeText(const std::string& text, uint32_t startFrame);

    bool loadSNA(const uint8_t* d, size_t len, std::string& err);
    std::string pickDiskProgram();
    void setModel(Model m);
};
