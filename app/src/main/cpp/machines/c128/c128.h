// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore 128 (PAL): the C64 core in C128 mode with the MMU (128K in two
// banks, BASIC 7.0 and the C128 KERNAL, common RAM, GO64), the VIC-IIe's extra
// keyboard lines, and the 8563 VDC 80-column screen. The picture follows the
// 40/80 DISPLAY key: VIC-II (40 columns) or VDC (80 columns), as when switching
// monitors. Disks (.D64) and programs go through the C64's virtual drive.
#pragma once
#include "../c64/c64.h"
#include <memory>

class C128 : public Machine {
public:
    bool hasSerialPort() const override { return true; }
    bool hasPrinter() const override { return true; }
    // roms: C64 BASIC (8K), C64 KERNAL (8K), CHARGEN (8K), C128 BASIC low/high (32K), C128 KERNAL (16K)
    C128(const uint8_t* roms, size_t romLen);

    static constexpr int W = 768, H = 272;
    // Extra keys: keypad lines K0-K2 (row in bits 0-2), then the locking keys.
    static constexpr int KEY_EXT = 72, KEY_4080 = 96, KEY_CAPS = 97;

    int width() const override { return W; }
    int height() const override { return H; }
    double frameRate() const override { return core->frameRate(); }
    double pixelAspect() const override { return 0.9375 / 2; }
    void displayArea(int* r) const override {
        if (core->show80()) { r[0] = 64; r[1] = 36; r[2] = 640; r[3] = 200; }
        else { r[0] = 64; r[1] = 35; r[2] = 640; r[3] = 200; }
    }
    void reset() override { core->reset(); }
    int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) override;
    void setKey(int key, bool down) override;
    void setJoystick(uint8_t bits) override { core->setJoystick(bits); }
    bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) override {
        return core->load(data, len, ext, autoStart, err);
    }
    void tapePlay(bool p) override { core->tapePlay(p); }
    bool tapePlaying() const override { return core->tapePlaying(); }
    bool tapeLoaded() const override { return core->tapeLoaded(); }
    void tapeRewind() override { core->tapeRewind(); }
    void tapeEject() override { core->tapeEject(); }
    std::vector<uint8_t> diskImage() override { return core->diskImage(); }
    std::vector<uint8_t> tapeImage() override { return core->tapeImage(); }
    std::string tapeImageExt() const override { return core->tapeImageExt(); }
    void diskEject() override { core->diskEject(); }
    std::vector<uint8_t> saveState() override;
    bool loadState(const uint8_t* data, size_t len) override;
    void setOption(int id, int value) override { if (id != OPT_MODEL && id != OPT_TRUE_DRIVE) core->setOption(id, value); }
    int getOption(int id) const override;

    C64& coreForTest() { return *core; }

private:
    std::unique_ptr<C64> core;
    uint32_t vicBuf[C64::W * C64::H];
    int frames = 0;
    bool lockDown[2] = {false, false};
};
