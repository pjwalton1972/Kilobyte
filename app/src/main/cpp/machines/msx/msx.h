// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// MSX1 and MSX2 (European, 50 Hz): Z80 at 3.58 MHz, AY-3-8910, 8255 PPI (slots,
// keyboard, cassette motor, key click). MSX1: TMS9918A video (the V9938 in its
// TMS mode), 64K RAM in slot 3. MSX2: V9938 with 128K VRAM, slot 3 expanded
// (3-0: 128K memory-mapped RAM, 3-1: the sub-ROM), RP5C01 clock.
// Slot 1 takes cartridges (plain 16/32K, Konami, Konami SCC with its sound
// chip, ASCII 8K and 16K mappers); slot 2 holds the Disk BASIC ROM with a
// Philips-style WD2793 interface when a disk is used. Tapes (.CAS) load
// through the BIOS tape routines.
#pragma once
#include "../../core/machine.h"
#include "../../core/z80.h"
#include "../../core/ay8912.h"
#include "../../core/v9938.h"
#include <string>
#include <vector>

#include "../../core/usart8251.h"

class Msx : public Machine, public Z80Bus {
public:
    // An RS-232C cartridge (8251, 8253, its ROM) in slot 1 when no game is in, for the WiFi modem.
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    uint8_t lptData = 0, lptStrobe = 1;      // the printer port
    // roms: MSX BIOS + BASIC (32K), the Disk BASIC ROM (16K), the MSX2 BIOS +
    // BASIC (32K) and the MSX2 sub-ROM (16K).
    Msx(const uint8_t* roms, size_t romLen);

    static constexpr int W = V9938::W, H = V9938::H;
    static constexpr int CLOCK = 3579545;
    static constexpr int LINE = 228, LINES = 313;
    void displayArea(int* r) const override {
        r[0] = V9938::BORDER_X; r[1] = vdp.topBorder(); r[2] = 512; r[3] = vdp.activeLines();
    }

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return double(CLOCK) / (LINE * LINES); }
    double pixelAspect() const override { return 0.625; }
    void reset() override;
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    // Keys are matrix positions: row * 8 + bit (rows 0-10).
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { joy = bits; }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override;
    void tapePlay(bool) override {}
    bool tapePlaying() const override { return false; }
    bool tapeLoaded() const override { return !tape.empty(); }
    void tapeRewind() override { tapePos = 0; }
    void tapeEject() override { tape.clear(); tapePos = 0; tapeDirty = false; }
    std::vector<uint8_t> tapeImage() override { return tapeDirty ? tape : std::vector<uint8_t>(); }
    std::string tapeImageExt() const override { return "cas"; }
    bool tapeDirty = false;
    std::vector<uint8_t> diskImage() override { return disk; }
    void diskEject() override { disk.clear(); diskDirty = false; }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override;
    int getOption(int id) const override;

    // Z80Bus
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;

    // test access
    uint8_t peek(uint16_t a) { return read(a); }
    Z80& cpuForTest() { return cpu; }
    void typeForTest(const std::string& s) { typeQueue += s; }
    const char* mapperName() const;

private:
    Z80 cpu;
    int model = 1;
    std::vector<uint8_t> bios1, diskRom, bios2, subRom;
    const uint8_t* bios() const { return model == 2 ? bios2.data() : bios1.data(); }
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x20000);
    uint8_t mapReg[4] = {3, 2, 1, 0};          // MSX2 memory mapper segments (ports FC-FF)
    uint8_t subSlot = 0;                       // MSX2: secondary slot register of slot 3
    uint8_t& ramAt(uint16_t a) { return model == 2 ? ram[(mapReg[a >> 14] & 7) * 0x4000 + (a & 0x3FFF)] : ram[a]; }
    int subOf(uint16_t a) const { return (subSlot >> ((a >> 14) * 2)) & 3; }
    int frames = 0;
    int lineCycles = 0, line = 0;

    // ---- PPI 8255
    uint8_t slotReg = 0;                      // port A: primary slot per 16K page
    uint8_t ppiC = 0x50;                      // port C: keyboard row, motor, click...
    bool keys[11 * 8] = {};
    uint8_t joy = 0;
    int slotOf(uint16_t a) const { return (slotReg >> ((a >> 14) * 2)) & 3; }

    // ---- RS-232C cartridge (slot 1, when no game cartridge is in)
    std::vector<uint8_t> rs232Rom;
    Usart8251 usart;
    uint16_t pitCount[3] = {12, 12, 0};        // 8253 counters 0 (receive clock) and 1 (transmit clock)
    bool pitLow[3] = {true, true, true};
    uint8_t rsIrqMask = 0xFF;
    bool rs232On() const { return serial.enabled && cart.empty() && !rs232Rom.empty(); }

    // ---- cartridge (slot 1)
    enum Mapper { MAP_NONE, MAP_PLAIN, MAP_KONAMI, MAP_KONAMI_SCC, MAP_ASCII8, MAP_ASCII16 };
    std::vector<uint8_t> cart;
    Mapper mapper = MAP_NONE;
    uint32_t cartBase = 0x4000;               // plain ROMs: where the image starts
    int bank[4] = {0, 1, 2, 3};               // 8K banks at 4000, 6000, 8000, A000
    uint8_t cartRead(uint16_t a);
    void cartWrite(uint16_t a, uint8_t v);
    static Mapper guessMapper(const std::vector<uint8_t>& rom);

    // ---- Konami SCC
    int8_t sccWave[5][32] = {};
    uint16_t sccFreq[5] = {};
    uint8_t sccVol[5] = {};
    uint8_t sccEnable = 0;
    uint32_t sccPos[5] = {};                  // 16.16 position in the 32-step waveform
    bool sccActive() const { return mapper == MAP_KONAMI_SCC && (bank[2] & 0x3F) == 0x3F; }
    uint8_t sccRead(uint16_t a);
    void sccWrite(uint16_t a, uint8_t v);

    // ---- video
    V9938 vdp;

    // ---- RP5C01 clock (MSX2): four blocks of thirteen nibbles; block 0 is the host's time
    uint8_t rtcReg = 0, rtcMode = 0;
    uint8_t rtcRam[4][13] = {};
    uint8_t rtcRead();
    void rtcWrite(uint8_t v);

    // ---- sound
    AY8912 psg;
    int16_t* audioOut = nullptr;
    int audioN = 0, audioMax = 0;
    int sampleAcc = 0;
    double dcIn = 0, dcOut = 0;
    void sample();

    // ---- disk: WD2793 behind the Philips interface in slot 2
    bool diskRomOn = false;
    std::vector<uint8_t> disk;
    bool diskDirty = false;
    int diskSides = 2;
    uint8_t fdcCmd = 0, fdcStatus = 0, fdcTrack = 0, fdcSector = 1, fdcData = 0;
    uint8_t fdcSide = 0, fdcDrive = 0;
    int headTrack = 0;
    bool fdcIrq = false, fdcDrq = false, stepIn = true;
    std::vector<uint8_t> fdcBuf;
    size_t fdcPos = 0;
    bool fdcWriting = false;
    int motorTimer = 0;
    uint8_t fdcRead(int reg);
    void fdcWrite(int reg, uint8_t v);
    long sectorOffset() const;

    // ---- tape (.CAS through BIOS traps)
    std::vector<uint8_t> tape;
    size_t tapePos = 0;
    bool tapeTrap();

    // ---- autostart typing (straight into the BIOS key buffer)
    std::string typeQueue;
    int typeDelay = 0;
    void typeStep();

    bool fastDisk = true;
    void powerOn();
};
