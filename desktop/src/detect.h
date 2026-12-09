// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The family of the computer a file is for (nullptr: none), as the Android
// app decides it. ext: lower case, no dot; hint: the running computer.
const char* detectFamily(const std::string& ext, const std::vector<uint8_t>& data, const std::string& hint);
