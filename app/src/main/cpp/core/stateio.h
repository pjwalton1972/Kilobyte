// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// One routine both writes and reads a component's state: StateIO either
// appends to a buffer (saving) or takes from one (loading).
#pragma once
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <type_traits>
#include <vector>
#include <algorithm>

struct StateIO {
    bool saving;
    std::vector<uint8_t>* out = nullptr;
    const uint8_t* in = nullptr;
    size_t len = 0, pos = 0;
    bool ok = true;

    explicit StateIO(std::vector<uint8_t>& o) : saving(true), out(&o) {}
    StateIO(const uint8_t* d, size_t n) : saving(false), in(d), len(n) {}

    void raw(void* p, size_t n) {
        if (saving) { const uint8_t* b = static_cast<const uint8_t*>(p); out->insert(out->end(), b, b + n); return; }
        if (!ok || pos + n > len) { ok = false; memset(p, 0, n); return; }
        memcpy(p, in + pos, n);
        pos += n;
    }
    template <class T> void v(T& x) {
        static_assert(std::is_trivially_copyable<T>::value, "plain data only");
        raw(&x, sizeof x);
    }
    template <class T, size_t N> void arr(T (&a)[N]) { for (auto& x : a) v(x); }
    void bytes(std::vector<uint8_t>& b, size_t maxLen = 64u << 20) {
        uint32_t n = uint32_t(b.size());
        v(n);
        if (!saving) { if (n > maxLen) { ok = false; return; } b.resize(n); }
        if (n) raw(b.data(), n);
    }
    void deque(std::deque<uint8_t>& d) {
        std::vector<uint8_t> t(d.begin(), d.end());
        bytes(t, 1 << 20);
        if (!saving) d.assign(t.begin(), t.end());
    }
    void str(std::string& s) {
        std::vector<uint8_t> t(s.begin(), s.end());
        bytes(t, 1 << 20);
        if (!saving) s.assign(t.begin(), t.end());
    }
    // A big block stored as its non-zero 4K pages (memory is mostly empty).
    void sparse(uint8_t* p, size_t n) {
        uint32_t pages = uint32_t((n + 4095) / 4096);
        v(pages);
        if (!saving && pages != (n + 4095) / 4096) { ok = false; return; }
        std::vector<uint8_t> map((pages + 7) / 8, 0);
        if (saving) {
            for (uint32_t i = 0; i < pages; i++) {
                size_t sz = std::min<size_t>(4096, n - size_t(i) * 4096);
                const uint8_t* q = p + size_t(i) * 4096;
                bool zero = true;
                for (size_t k = 0; k < sz; k++) if (q[k]) { zero = false; break; }
                if (!zero) map[i / 8] |= uint8_t(1 << (i & 7));
            }
        }
        raw(map.data(), map.size());
        for (uint32_t i = 0; i < pages; i++) {
            size_t sz = std::min<size_t>(4096, n - size_t(i) * 4096);
            if (map[i / 8] & (1 << (i & 7))) raw(p + size_t(i) * 4096, sz);
            else if (!saving) memset(p + size_t(i) * 4096, 0, sz);
        }
    }
};
