// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "econet.h"
#include <algorithm>
#include <cstdio>

// Never destroyed: stations kept in statics elsewhere (the AUN link, the file
// server) detach themselves as the program exits, after a static here would
// already be gone (macOS aborts on the destroyed lock).
Econet& Econet::net() {
    static Econet* e = new Econet;
    return *e;
}

void Econet::attach(EconetStation* s) {
    std::lock_guard<std::recursive_mutex> g(m);
    if (std::find(stations.begin(), stations.end(), s) == stations.end()) stations.push_back(s);
}

void Econet::detach(EconetStation* s) {
    std::lock_guard<std::recursive_mutex> g(m);
    stations.erase(std::remove(stations.begin(), stations.end(), s), stations.end());
}

void Econet::transmit(EconetStation* from, const std::vector<uint8_t>& f) {
    if (f.empty()) return;
    std::lock_guard<std::recursive_mutex> g(m);
    if (trace && f.size() < 4) {
        fprintf(stderr, "econet raw:");
        for (size_t i = 0; i < f.size(); i++) fprintf(stderr, " %02X", f[i]);
        fprintf(stderr, "\n");
    } else if (trace) {
        fprintf(stderr, "econet %3d -> %3d:", f[2], f[0]);
        size_t lim = trace > 1 ? f.size() : 24;
        for (size_t i = 4; i < f.size() && i < lim; i++) fprintf(stderr, " %02X", f[i]);
        fprintf(stderr, f.size() > lim ? " ... (%zu)\n" : " (%zu)\n", f.size());
    }
    // Copy the list: a station may reply (and so transmit) from inside econetReceive.
    std::vector<EconetStation*> to = stations;
    for (auto* s : to) {
        if (s == from) continue;
        // Everyone on the wire hears every frame (Amcom's E-Net doesn't use
        // Econet's addressing); each station decides what's for it.
        if (s->econetId() != 0) s->econetReceiveFrom(from, f);
    }
}

void Econet::tick(int cycles) {
    std::lock_guard<std::recursive_mutex> g(m);
    std::vector<EconetStation*> to = stations;
    for (auto* s : to) if (!s->selfClocked()) s->econetTick(cycles);
}
