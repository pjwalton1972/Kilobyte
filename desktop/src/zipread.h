// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <vector>

struct ZipEntry { std::string name; std::vector<uint8_t> data; std::vector<uint8_t> extra; };   // extra: the central directory's extra field

// The files in a ZIP archive (stored or deflated; folders skipped).
// Returns false if it isn't a ZIP the reader understands.
bool readZip(const std::vector<uint8_t>& zip, std::vector<ZipEntry>& out);

// The files of a ZIP archive on disk, one at a time, without holding the whole
// archive in memory: want(name) picks the files, got(name, data) takes each.
// Returns false if the file isn't a ZIP the reader understands.
bool eachInZipFile(const std::string& path, const std::function<bool(const std::string&)>& want,
                   const std::function<void(const std::string&, const std::vector<uint8_t>&)>& got);
