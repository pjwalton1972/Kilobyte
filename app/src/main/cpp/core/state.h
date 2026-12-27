// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Little helpers for writing and reading save-state blobs.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "z80.h"

struct StateWriter {
    std::vector<uint8_t> v;
    void u8(uint8_t x) { v.push_back(x); }
    void u16(uint16_t x) { u8(x & 0xFF); u8(x >> 8); }
    void u32(uint32_t x) { u16(x & 0xFFFF); u16(x >> 16); }
    void bytes(const uint8_t* p, size_t n) { v.insert(v.end(), p, p + n); }
    void cpu(const Z80& c) {
        u8(c.A); u8(c.F); u16(c.BC); u16(c.DE); u16(c.HL);
        u8(c.A_); u8(c.F_); u16(c.BC_); u16(c.DE_); u16(c.HL_);
        u16(c.IX); u16(c.IY); u16(c.SP); u16(c.PC); u16(c.WZ);
        u8(c.I); u8(c.R);
        u8(c.iff1); u8(c.iff2); u8(c.halted); u8(c.im); u8(c.eiDelay);
        u32((uint32_t)c.t);
    }
};

struct StateReader {
    const uint8_t* p; size_t n; size_t i = 0; bool ok = true;
    StateReader(const uint8_t* data, size_t len) : p(data), n(len) {}
    size_t left() const { return n - i; }
    uint8_t u8() { if (i >= n) { ok = false; return 0; } return p[i++]; }
    uint16_t u16() { uint16_t a = u8(); return a | (u8() << 8); }
    uint32_t u32() { uint32_t a = u16(); return a | (uint32_t(u16()) << 16); }
    bool bytes(uint8_t* d, size_t k) { if (i + k > n) { ok = false; return false; } memcpy(d, p + i, k); i += k; return true; }
    void cpu(Z80& c) {
        c.A = u8(); c.F = u8(); c.BC = u16(); c.DE = u16(); c.HL = u16();
        c.A_ = u8(); c.F_ = u8(); c.BC_ = u16(); c.DE_ = u16(); c.HL_ = u16();
        c.IX = u16(); c.IY = u16(); c.SP = u16(); c.PC = u16(); c.WZ = u16();
        c.I = u8(); c.R = u8();
        c.iff1 = u8(); c.iff2 = u8(); c.halted = u8(); c.im = u8(); c.eiDelay = u8();
        c.t = (int32_t)u32();
    }
};
