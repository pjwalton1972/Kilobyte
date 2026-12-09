// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// UEF tapes (Acorn BBC Micro / Electron), also gzipped, turned into a list of
// events, one per byte time: 0x0xx a data byte, 0x100 carrier tone, 0x200 a
// gap, 0x3xx a baud rate change (rate / 10).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

bool uefParse(const uint8_t* d, size_t len, std::vector<uint16_t>& events, std::string& err);
// Exec address of the first file on the tape (-1 if not found).
int uefFirstExec(const std::vector<uint16_t>& events);
// The events back as a .UEF file (byte runs, carrier tones, gaps, baud rates).
std::vector<uint8_t> uefWrite(const std::vector<uint16_t>& events);
