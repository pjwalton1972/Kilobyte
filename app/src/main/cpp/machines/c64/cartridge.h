// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// C64 expansion-port cartridges from .CRT files: the cartridge's ROM banks,
// its /EXROM and /GAME lines, and the bank-switching logic of the common
// hardware types.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../../core/state.h"

class Cartridge {
public:
    // Hardware types (CRT header numbering).
    enum Type {
        NORMAL = 0, SIMONS_BASIC = 4, OCEAN = 5, FUN_PLAY = 7, SUPER_GAMES = 8,
        EPYX_FASTLOAD = 10, C64GS = 15, DINAMIC = 17, ZAXXON = 18, MAGIC_DESK = 19,
        EASYFLASH = 32,
    };

    bool load(const uint8_t* data, size_t len, std::string& err);
    void reset();
    bool present() const { return !chips.empty(); }
    void remove() { chips.clear(); roml.clear(); romh.clear(); exrom = game = false; }

    // Expansion-port lines, true = asserted (pulled low).
    bool exrom = false, game = false;
    bool ultimax() const { return game && !exrom; }

    // ROM reads. `a` is the CPU address in $8000-$9FFF (ROML), $A000-$BFFF or
    // $E000-$FFFF (ROMH).
    uint8_t readRomL(uint16_t a);
    uint8_t readRomH(uint16_t a);
    bool hasRomL() const;
    bool hasRomH() const;
    // Writes to ROM areas (EasyFlash RAM etc.); returns true if handled.
    bool writeRom(uint16_t, uint8_t) { return false; }
    // I/O areas $DE00-$DEFF (IO1) and $DF00-$DFFF (IO2).
    uint8_t readIO1(uint16_t a);
    uint8_t readIO2(uint16_t a);
    void writeIO1(uint16_t a, uint8_t v);
    void writeIO2(uint16_t a, uint8_t v);
    // Called every cycle (Epyx FastLoad's capacitor timeout).
    void tick(uint64_t cycle) {
        if (type == EPYX_FASTLOAD && exrom && cycle - epyxTouched > 512) exrom = false;
        now = cycle;
    }

    void save(StateWriter& w) const;
    void load(StateReader& r);

    int type = NORMAL;
    std::string name;

private:
    struct Chip { int bank; uint16_t addr; std::vector<uint8_t> data; };
    std::vector<Chip> chips;
    // Bank number -> 8K image for ROML ($8000) and ROMH ($A000/$E000).
    std::vector<std::vector<uint8_t>> roml, romh;
    int bank = 0;
    bool startExrom = false, startGame = false;
    uint8_t efControl = 0;
    uint8_t efRam[256] = {0};
    uint64_t epyxTouched = 0, now = 0;
    void applyEasyFlash();
    const std::vector<uint8_t>* romlBank() const;
    const std::vector<uint8_t>* romhBank() const;
};
