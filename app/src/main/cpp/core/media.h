// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Disks for the front ends: new blank disks for each computer, and reading a
// disk's directory with what to type to run each program. The same as the
// Android app's BlankDisks.kt and DiskCatalog.kt (checked byte for byte by
// tools/mediaparity), so the desktop version offers the same.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace media {

struct BlankKind {
    std::string label, ext, hint;
    std::string asset;      // made from a file built into the app (empty: made here)
    int id;                 // for make()
};

// The blank disks a computer family offers.
std::vector<BlankKind> blankKinds(const std::string& family);
// Make one; name is the disk's title (e.g. "BLANK1").
std::vector<uint8_t> makeBlank(int id, const std::string& name);

struct Entry { std::string name, kind, command; bool runnable; };
struct Catalog { std::string title; std::vector<Entry> entries; };

// The directory of a disk image, or false if this kind of disk can't be read.
bool readCatalog(const std::string& family, int model, const std::vector<uint8_t>& data, Catalog& out);

// An old-map ADFS free space map and empty root directory (7 sectors).
std::vector<uint8_t> adfsMap(int sectors);

}  // namespace media
