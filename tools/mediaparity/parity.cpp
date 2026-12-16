// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "core/media.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
using namespace std;
int main(int argc, char** argv) {
    string out = argv[1], rep;
    for (int a = 2; a < argc; a++) {
        string f = argv[a];
        if (f.rfind("fam:", 0) == 0) { string fam = f.substr(4); auto ks = media::blankKinds(fam); for (size_t i = 0; i < ks.size(); i++) {
            auto& k = ks[i]; rep += "kind " + fam + " " + to_string(i) + " " + k.label + "|" + k.ext + "|" + k.hint + "|" + k.asset + "\n";
            if (k.asset.empty()) { auto b = media::makeBlank(k.id, "BLANK1"); ofstream(out + "/" + fam + "_" + to_string(i) + ".bin", ios::binary).write((char*)b.data(), b.size()); } } continue; }
        ifstream in(f, ios::binary); vector<uint8_t> d((istreambuf_iterator<char>(in)), {});
        string base = f.substr(f.rfind('/') + 1);
        for (string fam : {"c64","pet","bbc","atom","apple2","cpc","spectrum","msx","dragon","coco","ti99","atari800"}) for (int model : {0, 4032}) {
            media::Catalog c; if (!media::readCatalog(fam, model, d, c)) continue;
            rep += "cat " + base + " " + fam + " " + to_string(model) + " [" + c.title + "]\n";
            for (auto& e : c.entries) rep += "  " + e.name + "|" + e.kind + "|" + (e.runnable ? e.command : "-") + "\n"; }
    }
    ofstream(out + "/report.txt") << rep;
}
