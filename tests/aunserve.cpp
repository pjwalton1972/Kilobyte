// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// aunserve: the built-in file server on its own, reachable over AUN.
//   aunserve FOLDER PORT SECONDS [station=host:port ...]
#include "../app/src/main/cpp/core/econetfs.h"
#include "../app/src/main/cpp/core/econetaun.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
int main(int argc, char** argv) {
    if (argc < 4) return 1;
    EconetFileServer fs; fs.serve(argv[1]);
    std::vector<EconetAun::Host> hosts;
    for (int i = 4; i < argc; i++) { int st, p; char h[64]; if (sscanf(argv[i], "%d=%63[^:]:%d", &st, h, &p) == 3) hosts.push_back({uint8_t(st), h, uint16_t(p)}); }
    EconetAun aun;
    if (!aun.start(uint16_t(atoi(argv[2])), 0, 254, hosts)) { printf("can't open the port\n"); return 1; }
    Econet::net().trace = getenv("TRACE") != nullptr;
    auto end = std::chrono::steady_clock::now() + std::chrono::seconds(atoi(argv[3]));
    while (std::chrono::steady_clock::now() < end) {
        for (int k = 0; k < 125; k++) Econet::net().tick(16);   // 1 ms of network time
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
