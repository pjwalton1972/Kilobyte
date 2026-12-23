// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Hard disks for the computers that have them, as the Android app offers:
// which computers, what the drive is called, and making new disk images.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct HardDiskNew {
    std::string label;                  // e.g. "40 MB (FreeDOS)"
    std::string ext;                    // file type of the new image
    // Write the new image; asset(name) reads a file built into the app.
    std::function<bool(const std::string& path, const std::string& name, std::function<std::vector<uint8_t>(const std::string&)> asset, std::string& err)> make;
    bool bootsFromCd = false;           // 486 and Pentium PCs: a blank disk, so start from the CD
};

struct HardDiskKind {
    std::string drive;                  // "Hard disk (IDE)", "Winchester (ADFS :0)"...
    std::vector<std::string> exts;      // images it takes
    std::vector<HardDiskNew> news;
    std::string hint;                   // what to do with a new disk
};

// The hard disk drive of this computer and model, or nullptr if it has none.
const HardDiskKind* hardDiskKind(const std::string& family, int model);
