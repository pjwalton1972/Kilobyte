// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Grundy NewBrain (1982). A Z80 at 4 MHz with 32K of RAM and 24K of ROM,
// and a COP420 at 250K instructions a second that scans the keyboard, drives
// the 16-character vacuum fluorescent display above the keys and runs the
// tapes, talking to the Z80 over its microbus and an interrupt line. The
// video circuit reads text (40 or 80 columns, 8 x 10 or 8 x 8 characters)
// or graphics lines from RAM, a 00 byte ending a row; a 50 Hz clock is the
// other interrupt. For its first few seconds the machine sees only the third
// ROM, until the power-up circuit lets go.
//
// Hardware details follow MAME's newbrain driver (Curt Coder; BSD-3-Clause),
// read for reference; the code is new.
#pragma once
#include "../../core/machine.h"
#include "../../core/swuart.h"
#include "../../core/z80.h"
#include "../../core/cop420.h"
#include "../../core/z80peri.h"
#include "../../core/fdc765.h"
#include <memory>
#include <cstdio>
#include <string>
#include <vector>

class NewBrain : public Machine, public Z80Bus, public Cop420::Io {
public:
    // roms: the three 8K system ROMs (ic6, ic7, ic8), the 4K character ROM,
    // the COP420's 1K, then (for the Expansion Interface Module) its three 8K
    // ROMs: e415 and e416 (paged in), e417 (at 8000h).
    NewBrain(const uint8_t* roms, size_t len);
    static constexpr size_t ROM_LEN = 0x6000 + 0x1000 + 0x400;
    static constexpr size_t EIM_ROM = ROM_LEN, EIM_ROM_LEN = 0x6000;
    // then the disc controller's: d413 (the computer's side, page 8) and d417 (its own Z80's)
    static constexpr size_t FDC_ROM = EIM_ROM + EIM_ROM_LEN, FDC_ROM_LEN = 0x4000;
    // then the Datapack's three ROM slots and the MicroPage's, 16K each
    static constexpr size_t PACK_ROM = FDC_ROM + FDC_ROM_LEN, PACK_ROM_LEN = 2 * 3 * 0x4000;
    // then the PI box's EPROM socket, 16K
    static constexpr size_t PIBOX_ROM = PACK_ROM + PACK_ROM_LEN, PIBOX_ROM_LEN = 0x4000;

    static constexpr int W = 640, VID_H = 250, VFD_H = 36, H = VFD_H + VID_H;
    static constexpr int CLOCK = 4000000;
    static constexpr int FRAME_T = CLOCK / 50;
    static constexpr int SAMPLE_RATE = 44100;
    bool hasPrinter() const override { return true; }
    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return 50.0; }
    // 640 dots across a 4:3 television
    double pixelAspect() const override { return 0.52; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;

    // Keys: the keyboard's row (Y0-Y15) x 4 + bit.
    enum : int { KEY_STOP = 0 * 4 + 1, KEY_NEWLINE = 13 * 4 + 1, KEY_SPACE = 14 * 4 + 2, KEY_SHIFT = 15 * 4 + 0, KEY_DOWN = 1 * 4 + 0,
                 KEY_GRAPHICS = 15 * 4 + 1, KEY_REPEAT = 15 * 4 + 2, KEY_CONTROL = 15 * 4 + 3 };
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t) override {}
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool play) override { tapeOn = play; }
    bool tapePlaying() const override { return tapeOn; }
    bool tapeLoaded() const override { return !tapeEdges.empty(); }
    void tapeRewind() override { tapePos = 0; tapeIdx = 0; }
    void tapeEject() override { tapeEdges.clear(); tapeEnds.clear(); tapePos = 0; tapeIdx = 0; tapeOn = false; tapeFiles.clear(); tapeDirty = false; }
    // the tape's files (as loaded, then any SAVEd), as a ZIP with their _dir.txt
    std::vector<uint8_t> tapeImage() override;
    std::string tapeImageExt() const override { return "nbt"; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Z80Bus
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    int floppyDrives() const override { return hasFdc() ? 2 : 0; }
    bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) override;
    std::vector<uint8_t> driveImage(int d) override;
    bool driveLoaded(int d) const override;
    bool driveModified(int d) const override;
    void driveEject(int d) override;
    std::vector<uint8_t> diskImage() override { return driveImage(0); }
    void diskEject() override { driveEject(0); }
    uint8_t in(uint16_t port) override;
    uint8_t mainIn(uint16_t port);
    uint8_t in0x14();
    void out(uint16_t port, uint8_t v) override;

    // Cop420::Io
    uint8_t inG() override;
    void outG(uint8_t v) override;
    void outD(uint8_t v) override;
    uint8_t inIN() override;
    int inSI() override { return tapeLevel() ^ tdo; }
    void outSO(int v) override { so = v & 1; }
    void outSK(int v) override { if (v) sr402 = uint16_t((sr402 << 1) | so); }

    // test access
    uint16_t pcForTest() const { return cpu.PC; }
    uint16_t fdcPcForTest() const { return fcpu.PC; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    std::string vfdText() const;
    void tapeEdgesForTest(const std::vector<uint32_t>& e) { tapeEject(); tapeEdges = e; tapeEnds.push_back(e.empty() ? 0 : e.back()); tapeOn = true; }
    std::string tapeInfo() const { char b[160]; snprintf(b, sizeof b, "pos %lld idx %zu/%zu motor %d g1 %d g3 %d k6 %d ends %zu", (long long)tapePos, tapeIdx, tapeEdges.size(), motor, g1, g3, k6, tapeEnds.size()); return b; }
    uint8_t copRam(int i) const { return cop.ram[i & 63]; }
    std::string vfdRaw() const { std::string o; char b[8]; for (auto d : digits) { snprintf(b, sizeof b, "%04X ", d); o += b; } return o; }

private:
    Z80 cpu;
    Cop420 cop;
    uint8_t rom[0x6000] = {}, chr[0x1000] = {};
    uint8_t ram[0x8000] = {};
    uint32_t fb[W * H];

    // model 1: the NewBrain alone; 2: with the Expansion Interface Module;
    // 3: with the EIM and the disc controller; 4: the NewBrain A (no TV, the display alone);
    // 5: with a Datapack; 6: with a MicroPage; 7: with the NBUG PI box
    int model = 1;
    bool eim() const { return model == 2 || model == 3; }
    bool hasFdc() const { return model == 3 && hasFdcRom; }
    // ---- the Datapack and the MicroPage: four sockets behind port 80h, paged
    // into 8000h (an 8K chip, or a 16K chip's first half) and, for a 16K chip,
    // 6000h (its second half, over the top 8K of RAM). Bits 1-2 pick socket
    // 0-2, bit 3 socket 3 (8K of RAM); bit 7 set: 8K mode, 6000h stays RAM.
    bool pack() const { return ((model == 5 || model == 6) && hasPackRom) || (model == 7 && hasPiboxRom); }
    // ---- the PI box: one EPROM socket (8K or 16K) and 8K of battery-backed
    // RAM, paged by its status register (ports 204-207): D1-D0 00 the EPROM,
    // 11 the RAM; D7 16K mode (6000h-9FFFh, an 8K chip wrapping to 6000h).
    // Its PIO (192-195, the Centronics port), CTC (196-199) and ACIA (200-201)
    // answer as idle.
    uint8_t piboxRom[0x4000];
    bool piboxIs8k = true, hasPiboxRom = false;
    uint8_t piboxReg = 0;
    uint8_t packRom[2][3][0x4000];
    bool packIs8k[2][3] = {};
    bool hasPackRom = false;
    uint8_t packRam[0x2000] = {};
    uint8_t packReg = 0x80;
    // the pack's byte for an address, or nullptr where the main board answers
    uint8_t* packAt(uint16_t a, bool& writable);
    // ---- the disc controller: its own Z80 (ROM at 0000h, a window onto the
    // computer's bus above), a uPD765 it polls, and the computer's ROM in page 8
    struct FdcBus : Z80Bus {
        NewBrain* nb;
        uint8_t read(uint16_t a) override;
        void write(uint16_t a, uint8_t v) override;
        uint8_t in(uint16_t port) override;
        void out(uint16_t port, uint8_t v) override;
    } fdcBus;
    Z80 fcpu{nullptr};
    Fdc765 fdc;
    uint8_t fdcRom[FDC_ROM_LEN] = {};
    bool hasFdcRom = false;
    bool fPaging = false, fMa16 = false, fAtt = false, fPa15 = false, fRun = false, fTc = false;
    int fdcFrac = 0;
    void fdcIoDec(uint8_t v);
    void fdcAux(uint8_t v);
    uint8_t pagedRead(uint32_t a);
    void pagedWrite(uint32_t a, uint8_t v);
    std::string driveExt[2];
    // ---- the EIM: 64K of RAM in 8K pages, three ROMs, page registers, a CTC
    // (the two tones, and the serial clocks), a DAC, an ACIA and an ADC
    uint8_t eimRom[EIM_ROM_LEN] = {};
    bool hasEimRom = false;
    std::vector<uint8_t> eimRam;
    uint8_t pr[16], psr = 0, enrg2 = 0, anout = 0;
    bool rck = false, tck = false, anint = false;
    Z80Ctc ctc;
    int eimPage(uint16_t a) const;
    // where an address goes: a main-board block (0-3 RAM, 5-7 ROM, 4 nothing), or EIM memory
    const uint8_t* eimDecode(uint16_t a, int& block, bool& writable);
    void eimEnrg2(uint8_t v);
    int16_t eimSample() const;
    int64_t audioT = 0;

    // power-up and reset: the CPUs wait, then only the third ROM answers
    int64_t sinceReset = 0;
    bool running = false, pwrup = false;

    // interrupts
    uint8_t enrg = 0;
    // The printer port: PO (ENRG1 bit 7, high = mark) driven bit by bit by the ROM's driver
    SoftUart prnLine{CLOCK};
    int64_t frameBase = 0;
    int64_t nowT() const { return frameBase + cpu.t; }
    bool clk = false, clkint = true, copint = true;
    int clkT = 0;
    bool intLine() const { return (!clk && !clkint) || !copint || (eim() && anint && (enrg2 & 2)); }

    // video
    bool tvp = false, rv = false, fs = false, w32 = false, ucr = false, l80 = false;
    uint16_t tvl = 0;
    void renderVideo();

    // the COP's surroundings: keyboard counter (405), key latch (403), display shift register (402)
    uint8_t keys[16] = {};
    uint8_t c405 = 0, d403 = 0, q403 = 0x0F;
    uint16_t sr402 = 0;
    int so = 0, tdo = 0;
    bool k6 = false, g1 = true, g3 = true;
    uint16_t digits[16] = {};
    void renderVfd();
    int copFrac = 0;

    // the tape: the times (in COP cycles) the signal changes, starting low,
    // and where each file ends; it moves while the COP has a motor on
    std::vector<uint32_t> tapeEdges, tapeEnds;
    int64_t tapePos = 0;
    size_t tapeIdx = 0;
    bool tapeOn = false, motor = false;
    int motorHold = 0;                   // COP cycles the relay stays in after the drive goes
    int runAfterFile = -1;               // type RUN once the tape passes this file's end
    bool tapeLevel() const { return tapeIdx & 1; }
    void tapeAppend(const std::vector<uint8_t>& file);
    std::vector<std::pair<std::string, std::vector<uint8_t>>> tapeFiles;
    bool tapeDirty = false;
    // SAVE: the COP's tape output, decoded back into blocks as it goes
    int64_t copCycles = 0, recLast = 0;
    int recShorts = 0, recLongs = 0;
    std::vector<int> recBits;
    std::vector<uint8_t> recBlock, recFile;
    std::string recName;
    void recEdge();
    void recEndBlock();

    std::string typeQueue;
    int typeWait = 0, typeKey = -1, shiftLead = 0, shiftTail = 0;
    bool typeShift = false;
    void typeStep();
};
