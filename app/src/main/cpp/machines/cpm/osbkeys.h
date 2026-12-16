// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Osborne keyboard matrix, shared by the Osborne 1 and the Executive:
// key codes are row * 8 + bit in MAME's osborne1 ROW0-ROW7 naming.
#pragma once
#include <cstdint>

namespace osbkeys {

// The order the address lines select rows in: bit b of the address reads ROW[ORDER[b]].
inline constexpr int ORDER[8] = {0, 1, 3, 4, 5, 2, 6, 7};

// Characters to keys: row, bit, shifted. Letters are on rows 3-5.
struct KeyPos { char c; int8_t row, bit; bool shift; };
inline const KeyPos KEYS[] = {
    {'[', 0, 7, false}, {']', 0, 7, true}, {'\'', 0, 6, false}, {'"', 0, 6, true},
    {'\r', 0, 5, false}, {'\t', 0, 1, false}, {'\x1b', 0, 0, false},
    {'8', 1, 7, false}, {'*', 1, 7, true}, {'7', 1, 6, false}, {'&', 1, 6, true},
    {'6', 1, 5, false}, {'^', 1, 5, true}, {'5', 1, 4, false}, {'%', 1, 4, true},
    {'4', 1, 3, false}, {'$', 1, 3, true}, {'3', 1, 2, false}, {'#', 1, 2, true},
    {'2', 1, 1, false}, {'@', 1, 1, true}, {'1', 1, 0, false}, {'!', 1, 0, true},
    {'9', 2, 7, false}, {'(', 2, 7, true}, {'.', 2, 4, false}, {'>', 2, 4, true},
    {' ', 2, 3, false}, {'0', 2, 2, false}, {')', 2, 2, true}, {'\b', 2, 1, false},
    {',', 5, 7, false}, {'<', 5, 7, true},
    {'=', 6, 7, false}, {'+', 6, 7, true}, {'\\', 6, 5, false}, {'|', 6, 5, true},
    {';', 6, 4, false}, {':', 6, 4, true}, {'/', 6, 3, false}, {'?', 6, 3, true},
    {'-', 6, 2, false}, {'_', 6, 2, true},
};
inline const char* const LETTERS[3] = {"QWERTYUI", "ASDFGHJK", "ZXCVBNM"};   // rows 3, 4, 5 from bit 0

inline bool find(char c, int& row, int& bit, bool& shift) {
    if (c == '\n') c = '\r';
    char u = (c >= 'a' && c <= 'z') ? char(c - 32) : c;
    for (int r = 0; r < 3; r++)
        for (int b = 0; LETTERS[r][b]; b++)
            if (LETTERS[r][b] == u) { row = 3 + r; bit = b; shift = c >= 'A' && c <= 'Z'; return true; }
    if (u == 'O') { row = 2; bit = 6; shift = c == 'O'; return true; }
    if (u == 'P') { row = 2; bit = 5; shift = c == 'P'; return true; }
    if (u == 'L') { row = 6; bit = 6; shift = c == 'L'; return true; }
    for (const KeyPos& k : KEYS) if (k.c == c) { row = k.row; bit = k.bit; shift = k.shift; return true; }
    return false;
}


} // namespace osbkeys
