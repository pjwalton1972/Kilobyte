# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
g++ -O2 -std=c++17 -o bbctest bbctest.cpp ../app/src/main/cpp/machines/bbc/bbc.cpp ../app/src/main/cpp/core/m6502.cpp ../app/src/main/cpp/core/via6522.cpp -lz
