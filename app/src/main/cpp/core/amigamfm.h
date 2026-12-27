// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// AmigaDOS floppy tracks (880K: eleven 512-byte sectors, odd and even bits
// apart) to and from MFM cells, one cell to a byte (1 = a flux change).
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace amigamfm {

using Cells = std::vector<uint8_t>;

struct Track {
    static constexpr int SECTORS = 11;
    bool found[SECTORS] = {}, ok[SECTORS] = {};         // its header was good; its data was too
    uint8_t label[SECTORS][16] = {};                    // (almost always nulls)
    uint8_t data[SECTORS][512] = {};
    int others = 0;                                     // good headers for some other track
    int good() const { int n = 0; for (bool b : ok) n += b; return n; }
    int seen() const { int n = 0; for (bool b : found) n += b; return n; }
};

// Adds the sectors of track number tr (cylinder x 2 + side) in the cells to t; a good copy replaces a bad one.
void decode(const Cells& c, int tr, Track& t);
// A clean track: a gap, the sectors, and gap to make total cells. A sector whose data was bad
// keeps a checksum that says so; one that wasn't found is left out.
Cells encode(const Track& t, int tr, size_t total);

}   // namespace amigamfm
