// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore PET / CBM: 2001 (BASIC 1), 3032 (BASIC 2), 4032, 8032, 8096,
// 8296 (BASIC 4) and the SuperPET SP9000 (its 6809, Waterloo ROMs, bank RAM).
// 6502 at 1 MHz, two 6520 PIAs, a 6522 VIA, the 6545 CRTC on the 4032 and
// up, graphics or business keyboard, the CB2 speaker, the datasette, and a
// disk drive on the IEEE-488 bus at the level of its DOS commands.
#pragma once
#include "../../core/machine.h"
#include "../../core/m6502.h"
#include "../../core/m6809.h"
#include "../../core/taperecorder.h"
#include "../../core/via6522.h"
#include "cbmdos.h"
#include "../../core/cbmprinter.h"
#include <string>
#include <vector>

// MOS 6520 PIA (as wired in the PET).
struct Pia6520 {
    uint8_t ora = 0, orb = 0, ddra = 0, ddrb = 0, cra = 0, crb = 0;
    uint8_t inA = 0xFF, inB = 0xFF;          // levels on the pins (inputs)
    bool ca1 = true, cb1 = true;
    void reset() { ora = orb = ddra = ddrb = cra = crb = 0; }
    uint8_t pinsA() const { return uint8_t((ora & ddra) | (inA & ~ddra)); }
    uint8_t pinsB() const { return uint8_t((orb & ddrb) | (inB & ~ddrb)); }
    uint8_t read(int r) {
        switch (r & 3) {
            case 0: if (cra & 4) { cra &= 0x3F; return pinsA(); } return ddra;
            case 1: return cra;
            case 2: if (crb & 4) { crb &= 0x3F; return pinsB(); } return ddrb;
            default: return crb;
        }
    }
    void write(int r, uint8_t v) {
        switch (r & 3) {
            case 0: if (cra & 4) ora = v; else ddra = v; break;
            case 1: cra = uint8_t((cra & 0xC0) | (v & 0x3F)); break;
            case 2: if (crb & 4) orb = v; else ddrb = v; break;
            default: crb = uint8_t((crb & 0xC0) | (v & 0x3F)); break;
        }
    }
    void setCA1(bool level) {
        if (level != ca1 && level == ((cra & 2) != 0)) cra |= 0x80;
        ca1 = level;
    }
    void setCB1(bool level) {
        if (level != cb1 && level == ((crb & 2) != 0)) crb |= 0x80;
        cb1 = level;
    }
    // CA2/CB2 as outputs: manual mode gives the level in bit 3; other modes read as high.
    bool ca2Out() const { return (cra & 0x30) == 0x30 ? (cra & 8) != 0 : true; }
    bool cb2Out() const { return (crb & 0x30) == 0x30 ? (crb & 8) != 0 : true; }
    bool irq() const { return ((cra & 0x81) == 0x81) || ((crb & 0x81) == 0x81); }
};

class Pet : public Machine, public Bus6502, public Bus6809 {
public:
    // roms: see the Pet constructor (BASIC 1, 2 and 4 sets, then the SuperPET's)
    Pet(const uint8_t* roms, size_t len);

    enum { MODEL_2001 = 2001, MODEL_3032 = 3032, MODEL_4032 = 4032, MODEL_8032 = 8032,
           MODEL_8096 = 8096, MODEL_8296 = 8296, MODEL_SUPERPET = 9000 };
    static constexpr int W = 640, H = 288;
    static constexpr int CLOCK = 1000000;
    static constexpr int KEY_SHIFT_LOCK = 80;

    bool hasPrinter() const override { return true; }
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (double(cyclesPerLine()) * frameLines()); }
    double pixelAspect() const override { return 4.0 * shownH / (3.0 * shownW); }
    void displayArea(int* r) const override { r[0] = 0; r[1] = 0; r[2] = shownW; r[3] = shownH; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override { tapeDeckPlay = play && !tapePulses.empty(); }
    bool tapePlaying() const override { return (tapeDeckPlay && motorOn()) || drive.busy; }
    bool tapeLoaded() const override { return !tapePulses.empty(); }
    void tapeRewind() override { tapePos = 0; tapeRemain = 0; }
    void tapeEject() override { tapePulses.clear(); tapeDeckPlay = false; tapRaw.clear(); tapDirty = false; rec.take(); }
    std::vector<uint8_t> tapeImage() override { if (!motorOn()) flushRecording(); return tapDirty ? tapRaw : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "tap"; }
    std::vector<uint8_t> diskImage() override { return drive.disk.img; }
    void diskEject() override { drive.disk.close(); }
    std::string keyboardDisplay() override { return shiftLock ? "SHIFT LOCK" : ""; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;

    // test access
    uint8_t peek(uint16_t a) { return busRead(a, false); }
    void poke(uint16_t a, uint8_t v) { busWrite(a, v, false); }
    uint16_t pcForTest() const { return sp6809 ? cpu9.PC : cpu.PC; }
    bool is6809() const { return sp6809; }
    const uint8_t* videoRam() const { return vram; }
    CbmDrive& driveForTest() { return drive; }
    const uint8_t* crtcForTest() const { return crtc; }

    static std::vector<uint8_t> makeDisk(int kind, const std::string& name);   // 0 D64, 1 D80, 2 D82

private:
    std::vector<uint8_t> rom;
    int model = MODEL_4032;
    int basicVer() const { return model == MODEL_2001 ? 1 : model == MODEL_3032 ? 2 : 4; }
    bool hasCrtc() const { return model != MODEL_2001 && model != MODEL_3032; }
    bool cols80() const { return model >= MODEL_8032; }
    bool business() const { return model >= MODEL_8032; }
    bool hasExp() const { return model == MODEL_8096 || model == MODEL_8296; }
    void powerOn();

    M6502 cpu;
    M6809 cpu9;
    Via6522 via;
    Pia6520 pia1, pia2;
    uint8_t ram[0x8000];
    uint8_t vram[0x800];
    std::vector<uint8_t> expRam;               // 8096/8296 64K expansion, SuperPET bank RAM
    uint8_t expCtrl = 0;                    // 8096 $FFF0
    // SuperPET
    bool sp6809 = false;
    uint8_t spSystem = 0, spBank = 0;
    uint8_t dongleVal = 0xD6, donglePrev = 1, dongleWantOdd = 0;
    uint16_t dongleShift[8] = {0};
    void dongleReset();
    void dongleWrite(uint8_t v);
    void spUpdateCpu();
    const uint8_t* romBase(int set) const { return rom.data() + set; }

    uint8_t busRead(uint16_t a, bool m6809);
    void busWrite(uint16_t a, uint8_t v, bool m6809);
    uint8_t ioRead(uint16_t a);
    void ioWrite(uint16_t a, uint8_t v);
    void updateIrq();
    void tick(int cycles);
    uint64_t cycles = 0;

    // keyboard
    uint8_t keyRows[10] = {0};               // bit set = key down
    bool shiftLock = false;
    uint8_t joy = 0;

    // video
    uint8_t crtcAddr = 0, crtc[18] = {0};
    bool sync = false;
    int line = 0, lineCycles = 0;
    int shownW = 640, shownH = 200;
    uint32_t fb[W * H];
    int cyclesPerLine() const;
    int frameLines() const;
    bool syncAt(int ln) const;
    void render();

    // sound (VIA CB2)
    uint32_t srPhase = 0;
    double sampleDebt = 0, levelAcc = 0, levelN = 0;
    float dcIn = 0, dcOut = 0;
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    void sound(int n);

    // tape (datasette #1 on PIA1 CA1)
    std::vector<uint32_t> tapePulses;
    size_t tapePos = 0;
    int64_t tapeRemain = 0;
    bool tapeDeckPlay = false;
    // Saving to tape: the cassette write line (VIA PB3) while the motor runs
    TapeRecorder rec;
    std::vector<uint8_t> tapRaw;
    bool tapDirty = false, lastMotorRec = false;
    void flushRecording();
    bool motorOn() const { return !pia1.cb2Out(); }

    // IEEE-488 and the disk drive
    CbmDrive drive;
    struct Ieee {
        bool atnPrev = false, listening = false, talking = false, lastMe = false, opening = false, accepted = false;
        int sa = 0;
        bool prnListening = false, prnMe = false, prnCr = false; int prnSa = 0;
        bool nobody = false;                                           // ATN named a device that isn't there     // the printer, device 4
        std::vector<uint8_t> name, cmd;
        bool dav = false, ndac = false, nrfd = false, eoi = false;     // what the drive asserts
        uint8_t data = 0;                                              // logical data the drive asserts
        int64_t readySince = -1;
    } ie;
    bool petAtn() const { return !(viaPins() & 4); }
    bool petNrfd() const { return !(viaPins() & 2); }
    bool petNdac() const { return !pia2.ca2Out(); }
    bool petDav() const { return !pia2.cb2Out(); }
    bool petEoi() const { return !pia1.ca2Out(); }
    uint8_t petData() const { return uint8_t(~pia2.pinsB()); }
    uint8_t viaPins() const { return uint8_t((via.orb & via.ddrb) | ~via.ddrb); }
    void ieeeUpdate();
    void ieeeByte(uint8_t b, bool atn);
    void ieeeInputs();

    // autostart
    std::vector<uint8_t> injectPrg;
    int autoPhase = 0;               // 1 wait for READY then act, 2 wait for the load, 3 RUN
    int autoKind = 0;                // 1 inject PRG, 2 disk, 3 tape
    int autoWait = 0, autoFiles = 0;
    bool tapeWasOn = false;
    uint32_t frameCount = 0;
    void autostartStep();
    bool screenReady() const;
    void typeText(const std::string& s);
    void injectNow();
};
