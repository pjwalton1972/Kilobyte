// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct ZipEntry { std::string name; std::vector<uint8_t> data; };

// The files in a ZIP archive (stored or deflated; folders skipped).
// Returns false if it isn't a ZIP the reader understands.
bool readZip(const std::vector<uint8_t>& zip, std::vector<ZipEntry>& out);
