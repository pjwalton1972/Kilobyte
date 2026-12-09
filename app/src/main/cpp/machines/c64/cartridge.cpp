// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "cartridge.h"
#include <cstring>

static uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint16_t be16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }

bool Cartridge::load(const uint8_t* d, size_t len, std::string& err) {
    if (len < 0x40 || memcmp(d, "C64 CARTRIDGE", 13) != 0) { err = "Not a C64 .CRT cartridge"; return false; }
    uint32_t hdr = be32(d + 0x10);
    if (hdr < 0x40 || hdr > len) hdr = 0x40;
    int t = be16(d + 0x16);
    switch (t) {
        case NORMAL: case SIMONS_BASIC: case OCEAN: case FUN_PLAY: case SUPER_GAMES:
        case EPYX_FASTLOAD: case C64GS: case DINAMIC: case ZAXXON: case MAGIC_DESK: case EASYFLASH:
            break;
        default:
            err = "This cartridge type (" + std::to_string(t) + ") isn't supported yet";
            return false;
    }
    std::vector<Chip> cs;
    size_t p = hdr;
    while (p + 16 <= len && memcmp(d + p, "CHIP", 4) == 0) {
        uint32_t plen = be32(d + p + 4);
        uint16_t bk = be16(d + p + 10), addr = be16(d + p + 12), size = be16(d + p + 14);
        if (plen < 16 || p + 16 + size > len) break;
        cs.push_back(Chip{bk, addr, std::vector<uint8_t>(d + p + 16, d + p + 16 + size)});
        p += plen;
    }
    if (cs.empty()) { err = "The cartridge file has no ROM"; return false; }
    type = t;
    name.assign((const char*)d + 0x20, strnlen((const char*)d + 0x20, 32));
    // CRT stores the line levels: 0 = asserted (active low).
    startExrom = d[0x18] == 0;
    startGame = d[0x19] == 0;
    chips = std::move(cs);
    int maxBank = 0;
    for (auto& c : chips) maxBank = std::max(maxBank, c.bank);
    roml.assign(maxBank + 1, std::vector<uint8_t>());
    romh.assign(maxBank + 1, std::vector<uint8_t>());
    for (auto& c : chips) {
        size_t n = c.data.size();
        if (c.addr == 0x8000) {
            std::vector<uint8_t> lo(c.data.begin(), c.data.begin() + std::min<size_t>(n, 0x2000));
            lo.resize(0x2000, 0xFF);
            roml[c.bank] = lo;
            if (n > 0x2000) {                       // a 16K chip: upper half is ROMH
                std::vector<uint8_t> hi(c.data.begin() + 0x2000, c.data.end());
                hi.resize(0x2000, 0xFF);
                romh[c.bank] = hi;
            }
        } else if (c.addr == 0xA000 || c.addr == 0xE000) {
            std::vector<uint8_t> hi = c.data;
            if (hi.size() < 0x2000) {               // 4K ultimax ROMs sit at the top
                std::vector<uint8_t> h(0x2000, 0xFF);
                memcpy(h.data() + 0x2000 - hi.size(), hi.data(), hi.size());
                hi = h;
            }
            hi.resize(0x2000);
            romh[c.bank] = hi;
        }
    }
    reset();
    return true;
}

void Cartridge::reset() {
    bank = 0;
    efControl = 0;
    memset(efRam, 0, sizeof efRam);
    exrom = startExrom;
    game = startGame;
    switch (type) {
        case OCEAN:
            // Ocean carts larger than 128K map their banks to $A000 too.
            break;
        case C64GS: case DINAMIC: case MAGIC_DESK: case FUN_PLAY:
            exrom = true; game = false;
            break;
        case SUPER_GAMES:
            exrom = true; game = true;
            break;
        case EPYX_FASTLOAD:
            exrom = true; game = false; epyxTouched = now;
            break;
        case EASYFLASH:
            applyEasyFlash();
            break;
        default:
            break;
    }
}

const std::vector<uint8_t>* Cartridge::romlBank() const {
    if (bank < (int)roml.size() && !roml[bank].empty()) return &roml[bank];
    return nullptr;
}

const std::vector<uint8_t>* Cartridge::romhBank() const {
    if (bank < (int)romh.size() && !romh[bank].empty()) return &romh[bank];
    // Ocean and similar carts show the same bank at $A000 when /GAME is low.
    if (type == OCEAN && bank < (int)roml.size() && !roml[bank].empty()) return &roml[bank];
    return nullptr;
}

bool Cartridge::hasRomL() const { return romlBank() != nullptr; }
bool Cartridge::hasRomH() const { return romhBank() != nullptr; }

uint8_t Cartridge::readRomL(uint16_t a) {
    auto* b = romlBank();
    return b ? (*b)[a & 0x1FFF] : 0xFF;
}

uint8_t Cartridge::readRomH(uint16_t a) {
    auto* b = romhBank();
    return b ? (*b)[a & 0x1FFF] : 0xFF;
}

void Cartridge::applyEasyFlash() {
    // $DE02: bit 0 GAME, bit 1 EXROM (1 = assert), bit 2 = GAME from bit 0
    // instead of the boot jumper (which asserts /GAME: Ultimax at power-on).
    exrom = efControl & 2;
    game = (efControl & 4) ? (efControl & 1) : true;
}

uint8_t Cartridge::readIO1(uint16_t a) {
    switch (type) {
        case C64GS: bank = 0; break;                          // reading resets to bank 0
        case DINAMIC: bank = (a & 0xFF) % std::max<size_t>(1, roml.size()); break;
        case EPYX_FASTLOAD: exrom = true; epyxTouched = now; break;
        case SIMONS_BASIC: game = false; break;               // 8K mode
        default: break;
    }
    return 0xFF;
}

void Cartridge::writeIO1(uint16_t a, uint8_t v) {
    int nb = std::max<int>(1, (int)std::max(roml.size(), romh.size()));
    switch (type) {
        case OCEAN: bank = (v & 0x3F) % nb; break;
        case C64GS: bank = (a & 0x3F) % nb; break;
        case MAGIC_DESK:
            bank = (v & 0x7F) % nb;
            exrom = !(v & 0x80);
            break;
        case FUN_PLAY:
            if (v == 0x86) { exrom = false; game = false; }
            else bank = (((v >> 3) & 7) | ((v & 1) << 3)) % nb;
            break;
        case SIMONS_BASIC: game = true; break;                // 16K mode
        case EASYFLASH:
            if ((a & 2) == 0) bank = (v & 0x3F) % nb;
            else { efControl = v & 0x87; applyEasyFlash(); }
            break;
        default: break;
    }
}

uint8_t Cartridge::readIO2(uint16_t a) {
    if (type == EPYX_FASTLOAD && !roml.empty() && !roml[0].empty()) return roml[0][0x1F00 | (a & 0xFF)];
    if (type == EASYFLASH) return efRam[a & 0xFF];
    return 0xFF;
}

void Cartridge::writeIO2(uint16_t a, uint8_t v) {
    int nb = std::max<int>(1, (int)std::max(roml.size(), romh.size()));
    if (type == SUPER_GAMES) {
        bank = (v & 3) % nb;
        if (v & 4) { exrom = false; game = false; } else { exrom = true; game = true; }
    } else if (type == EASYFLASH) {
        efRam[a & 0xFF] = v;
    }
}

void Cartridge::save(StateWriter& w) const {
    w.u8(exrom); w.u8(game); w.u16((uint16_t)bank); w.u8(efControl); w.bytes(efRam, sizeof efRam);
}

void Cartridge::load(StateReader& r) {
    exrom = r.u8(); game = r.u8(); bank = r.u16(); efControl = r.u8(); r.bytes(efRam, sizeof efRam);
}
