// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A receiver for a serial line that the computer drives bit by bit in
// software (the NewBrain's printer port): it watches the line's changes,
// works out the baud rate from the narrowest pulses (snapped to the standard
// rates) and hands on each byte (start bit, 8 data bits LSB first, stop).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

class SoftUart {
public:
    // baud: the rate it starts out expecting (the computer's usual one)
    explicit SoftUart(int clock, int baud = 9600) : clock(clock), baud(baud) { reset(); }

    // The line's level (true = mark, the idle state) at time t (clock ticks).
    template <typename F> void line(bool mark, int64_t t, F&& out) {
        if (mark == level) return;
        level = mark;
        if (inFrame && !mark && t - start >= int64_t(frameBit() * 9.5)) finish(out);   // the next start bit
        if (!inFrame) {
            if (!mark) { inFrame = true; start = t; edges.clear(); }
            return;
        }
        edges.push_back(t - start);
    }

    // Called now and then: a byte whose stop bit has passed is finished, and
    // bytes held back while the rate was in doubt are let go.
    template <typename F> void poll(int64_t t, F&& out) {
        if (inFrame && level && t - start >= int64_t(frameBit() * 11)) finish(out);
        if (!inFrame && !held.empty() && t - lastEnd > clock / 10) flush(out);
    }

    void reset() { level = true; inFrame = false; edges.clear(); held.clear(); bitT = double(clock) / baud; lastEnd = 0; sure = false; }

private:
    int clock, baud;
    double bitT;                                            // the rate in use, in clock ticks a bit
    bool level = true, inFrame = false;
    int64_t start = 0, lastEnd = 0;
    std::vector<int64_t> edges;                             // times of the changes, from the start edge
    std::vector<std::vector<int64_t>> held;                 // bytes that look slower than bitT

    bool sure = false;                                      // bitT has been seen to fit

    // The length of a bit in the byte coming in: no longer than the rate in
    // use once that's known (a byte may have no single-bit pulse).
    double frameBit() const { double b = snap(minPulse()); return sure ? std::min(b, bitT) : b; }

    double minPulse() const {
        double m = 1e18; int64_t prev = 0;
        for (int64_t e : edges) { m = std::min(m, double(e - prev)); prev = e; }
        return m < 1e17 ? m : bitT;
    }

    double snap(double t) const {
        static const int RATES[] = {110, 150, 300, 600, 1200, 2400, 4800, 9600, 19200};
        double best = t, err = 1e9;
        for (int r : RATES) { double b = double(clock) / r, e = std::abs(b - t) / b; if (e < err) { err = e; best = b; } }
        return best;
    }

    static uint8_t decode(const std::vector<int64_t>& edges, double bitT) {
        uint8_t v = 0;
        for (int i = 0; i < 8; i++) {
            int64_t at = int64_t(bitT * (1.5 + i));
            bool m = false;                                 // the start bit is a space
            for (int64_t e : edges) { if (e <= at) m = !m; else break; }
            if (m) v |= uint8_t(1 << i);
        }
        return v;
    }

    template <typename F> void flush(F&& out) {
        for (auto& h : held) out(decode(h, bitT));
        held.clear();
    }

    template <typename F> void finish(F&& out) {
        inFrame = false;
        lastEnd = start;
        // a space longer than any start bit (the line low since power on, or a
        // break) isn't a byte, nor is a glitch shorter than any
        if (edges.empty() || edges[0] > int64_t(clock / 110.0 * 10) || edges[0] < int64_t(clock / 19200.0 * 0.75)) return;
        double c = snap(minPulse());
        if (c < bitT * 0.75) { bitT = c; sure = true; flush(out); out(decode(edges, bitT)); return; }   // faster than thought
        if (c > bitT * 1.5) {
            // slower, or a byte with no single-bit pulse: hold it until a few agree
            held.push_back(edges);
            if (held.size() >= 3) {
                double m = 1e18;
                for (auto& h : held) { int64_t prev = 0; for (int64_t e : h) { m = std::min(m, double(e - prev)); prev = e; } }
                bitT = snap(m); sure = true;
                flush(out);
            }
            return;
        }
        sure = true;
        flush(out);
        out(decode(edges, bitT));
    }
};
