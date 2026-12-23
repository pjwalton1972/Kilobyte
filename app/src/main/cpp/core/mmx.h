// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The MMX operations as plain functions of two 64-bit values, so that the
// interpreter and the translator share them.
#pragma once
#include <cstdint>

typedef uint64_t (*MmxFn)(uint64_t a, uint64_t b);

// Indexed by the byte after 0F: result = mmxFn[op](destination, source).
// Null for codes that aren't two-operand MMX instructions (the moves, EMMS and
// the immediate shifts among them). The immediate shifts 71-73 are
// mmxShiftFn(op, reg)(destination, immediate).
extern const MmxFn mmxFn[256];
MmxFn mmxShiftFn(uint8_t op, int reg);   // null if not an instruction
