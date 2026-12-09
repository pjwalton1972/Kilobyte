// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore 1541 GCR disk images (.NIB raw nibbles, .G64) decoded into
// ordinary sectors (.D64 layout), so the virtual drive can read them.
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

struct GcrStats {
    int tracks = 0;           // tracks found in the image
    int sectorsGood = 0;      // sectors decoded with good checksums
    int sectorsBad = 0;       // sectors found but with bad checksums / missing data
};

// Raw GCR tracks for the true 1541 drive. Index = half-track number
// (track 1 = 2, track 1.5 = 3 ... up to 84); an empty vector = no data.
using GcrTracks = std::vector<std::vector<uint8_t>>;

// NIB/G64 images as raw tracks (one disk revolution each).
bool loadGcrTracks(const uint8_t* data, size_t len, GcrTracks& out, std::string& err);
// Format a .D64 image into standard 1541 GCR tracks.
GcrTracks d64ToGcr(const std::vector<uint8_t>& d64);

// Returns a .D64 image (35 or 40 tracks). Accepts NIB ("MNIB-1541-RAW") and
// G64 ("GCR-1541") images.
// Decode the sectors of raw tracks (as the true drive leaves them) over a
// .D64 image: what the drive has written goes back into the image.
void gcrTracksToD64(const GcrTracks& tracks, std::vector<uint8_t>& d64);

bool gcrToD64(const uint8_t* data, size_t len, std::vector<uint8_t>& d64, std::string& err, GcrStats* stats = nullptr);
