// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The family of the computer a file is for (nullptr: none), as the Android
// app decides it. ext: lower case, no dot; hint: the running computer.
const char* detectFamily(const std::string& ext, const std::vector<uint8_t>& data, const std::string& hint);
// A PCW9512 start-up disc (its track 0 sector 1 adds up to 01h, as the 9512's loader wants).
bool isPcw9512Disk(const std::vector<uint8_t>& d);
