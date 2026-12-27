// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// FM and MFM floppy tracks to and from flux: what a Greaseweazle reads off a
// disc, turned into sectors, and a track of sectors laid out again (with the
// usual gaps) as flux to write back. IBM-style address marks, CCITT CRCs:
// the 8271's and the 1770's FM (Acorn DFS) and MFM (ADFS) formats.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace flux {

struct Sector {
    uint8_t c = 0, h = 0, r = 0, n = 1;
    bool deleted = false;
    bool ok = false;                       // its data CRC was good
    std::vector<uint8_t> data;
};

// Durations between flux changes (ticks at freq Hz) to the sectors on the
// track. mfm says which: FM with 4us half-cells, MFM with 2us. Repeats of a
// sector (more than one revolution) are kept once, a good copy first.
std::vector<Sector> decode(const std::vector<uint32_t>& flux, uint32_t freq, bool mfm);

// A track of sectors (in the order given) to flux durations at freq Hz,
// filled out with gap to cover a little over one revolution at rpm.
std::vector<uint32_t> encode(const std::vector<Sector>& secs, uint32_t freq, bool mfm, double rpm = 300.0);

// The cells themselves (1 = a flux change), h ticks each to begin with, through the same
// phase-locked loop: steady is slower to follow the disc, quick faster. starts, if given,
// is filled with the cell reached at each of the times in marks (index pulses, in ticks).
enum class Pll { Normal, Steady, Quick };
std::vector<uint8_t> cells(const std::vector<uint32_t>& flux, double h, Pll pll = Pll::Normal,
                           const std::vector<uint32_t>* marks = nullptr, std::vector<size_t>* starts = nullptr);
// and back: MFM cells to flux durations, each change moved by up to precomp ticks away from
// the one it's crowded by, as inner tracks want.
std::vector<uint32_t> fromCells(const std::vector<uint8_t>& cells, double h, double precomp = 0);

uint16_t crc16(const uint8_t* d, size_t n, uint16_t crc = 0xFFFF);

}   // namespace flux
