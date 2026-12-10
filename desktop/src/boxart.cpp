// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "boxart.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <regex>

namespace boxart {

const char* packFor(const std::string& f) {
    static const std::map<std::string, const char*> PACKS = {
        {"spectrum", "spectrum"}, {"cpc", "cpc"},         {"c64", "c64"},         {"vic20", "vic20"},       {"bbc", "bbc"},
        {"apple2", "apple2"},     {"zx81", "zx81"},       {"atari800", "atari800"}, {"electron", "electron"}, {"oric", "oric"},
        {"dragon", "dragon32"},   {"coco", "coco"},       {"pc", "pc"},           {"atarist", "atarist"},   {"mac", "mac"},
        {"amiga", "amiga"},       {"msx", "msx"}};
    auto i = PACKS.find(f);
    return i == PACKS.end() ? nullptr : i->second;
}

std::string packUrl(const char* pack) { return std::string("https://www.kilobyte-emu.com/kilobyte_packs/") + pack + "-boxart.zip"; }

static std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
static bool allDigits(const std::string& s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }); }

static const std::set<std::string> EXTENSIONS = {"zip", "gz", "tzx", "tap", "pzx", "csw", "z80", "sna", "szx", "rzx", "trd", "scl", "mdv", "mdr",
    "dsk", "cdt", "prg", "t64", "d64", "g64", "nib", "crt", "ssd", "dsd", "uef", "do", "po", "woz", "p", "81", "p81", "atr", "xex", "cas", "car",
    "rom", "bin", "a0", "jpg", "jpeg", "png"};

static std::string stripExtensions(std::string s) {
    // every file extension, however many ("manicminer.tzx.zip")
    for (;;) {
        size_t dot = s.rfind('.');
        if (dot == std::string::npos || !EXTENSIONS.count(lower(s.substr(dot + 1)))) return s;
        s.erase(dot);
    }
}

std::string stem(const std::string& fileName) {
    std::string s = fileName;
    size_t dot = s.rfind('.');
    if (dot != std::string::npos && dot > 0) {
        std::string ext = lower(s.substr(dot + 1));
        s.erase(dot);
        // a game zipped with its own extension ("Game.tzx.zip"): the inner one too
        size_t d2 = s.rfind('.');
        if ((ext == "zip" || ext == "gz") && d2 != std::string::npos && d2 > 0 && EXTENSIONS.count(lower(s.substr(d2 + 1)))) s.erase(d2);
    }
    return s;
}

static const std::regex TAGS(R"(\([^)]*\)|\[[^\]]*\]|\{[^}]*\})");

std::vector<std::string> words(const std::string& name) {
    static const std::map<std::string, std::string> ROMAN = {{"ii", "2"}, {"iii", "3"}, {"iv", "4"}, {"vi", "6"}};
    static const std::set<std::string> NOISE = {"the", "a", "an", "of", "and", "el"};
    static const std::map<std::string, std::string> ABBREVIATIONS = {{"dr", "doctor"}, {"mr", "mister"}, {"st", "saint"}, {"vs", "versus"}};
    static const std::set<std::string> MODEL_NUMBERS = {"48", "128", "464", "6128", "64", "16"};
    static const std::regex VERSIONS(R"(\b(48k|128k|64k|16k|8k|v[a-z]?[-.]?\d+(\.\d+)*)\b)", std::regex::icase);
    static const std::regex PARTS(R"(\b(side|disk|disc|tape|part)\s*([a-d]|\d+)\b)");
    static const std::regex PART1(R"(\bpart\s+(one|i)\b)"), PART2(R"(\bpart\s+(two|ii)\b)"), PART3(R"(\bpart\s+(three|iii)\b)");

    std::string s = stripExtensions(name);
    s = std::regex_replace(s, TAGS, " ");
    s = std::regex_replace(s, VERSIONS, " ");
    // joined-up words: "neverendingStoryThe128" -> "neverending Story The 128"
    std::string t;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (i > 0) {
            char p = s[i - 1];
            bool lowUp = std::islower(static_cast<unsigned char>(p)) && std::isupper(static_cast<unsigned char>(c));
            bool upUpLow = std::isupper(static_cast<unsigned char>(p)) && std::isupper(static_cast<unsigned char>(c)) && i + 1 < s.size() &&
                           std::islower(static_cast<unsigned char>(s[i + 1]));
            bool alphaDigit = (std::isalpha(static_cast<unsigned char>(p)) && std::isdigit(static_cast<unsigned char>(c))) ||
                              (std::isdigit(static_cast<unsigned char>(p)) && std::isalpha(static_cast<unsigned char>(c)));
            if (lowUp || upUpLow || alphaDigit) t += ' ';
        }
        t += c;
    }
    s = lower(t);
    std::string u;
    for (char c : s) {
        if (c == '_') u += ' ';
        else if (c == '&') u += " and ";
        else if (c != '\'') u += c;
    }
    s = std::regex_replace(u, PARTS, " ");
    // separate games called "Part One" / "Part I" keep their part
    s = std::regex_replace(s, PART1, "partone");
    s = std::regex_replace(s, PART2, "parttwo");
    s = std::regex_replace(s, PART3, "partthree");

    std::vector<std::string> w;
    std::string cur;
    auto flush = [&] {
        if (cur.empty()) return;
        std::string x = cur;
        cur.clear();
        if (auto r = ROMAN.find(x); r != ROMAN.end()) x = r->second;
        if (NOISE.count(x)) return;
        if (auto a = ABBREVIATIONS.find(x); a != ABBREVIATIONS.end()) x = a->second;
        if (allDigits(x)) {
            size_t nz = x.find_first_not_of('0');
            x = nz == std::string::npos ? "0" : x.substr(nz);
        }
        w.push_back(x);
    };
    for (char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) cur += c;
        else flush();
    }
    flush();
    // a trailing model number goes, but not a title that is only a number ("1942")
    if (w.size() > 1 && MODEL_NUMBERS.count(w.back())) w.pop_back();
    return w;
}

static std::string join(const std::vector<std::string>& w) {
    std::string s;
    for (auto& x : w) s += x;
    return s;
}

std::string normalise(const std::string& name) { return join(words(name)); }

// The titles a file name might hold: the whole name; the name without a
// publisher on the end ("zybex_callisto_computers"); and each part between
// " - " ("Adventure 04 - Voodoo Castle - BBC v1.0").
static std::vector<std::vector<std::string>> candidates(const std::string& name, const std::set<std::string>& publishers) {
    static const std::set<std::string> PLATFORM = {"bbc", "micro", "electron", "acorn", "master", "atari", "xl", "xe", "c64", "spectrum",
                                                   "zx", "cpc", "amstrad", "apple", "vic", "20"};
    static const std::regex DASH(R"(\s+-\s+)");
    std::vector<std::vector<std::string>> out;
    std::vector<std::string> all = words(name);
    out.push_back(all);
    for (size_t i = 1; i < all.size(); i++)
        if (publishers.count(join(std::vector<std::string>(all.begin() + long(i), all.end())))) out.emplace_back(all.begin(), all.begin() + long(i));
    std::string s = std::regex_replace(stripExtensions(name), TAGS, " ");
    std::vector<std::string> parts;
    for (std::sregex_token_iterator it(s.begin(), s.end(), DASH, -1), end; it != end; ++it) {
        std::string p = *it;
        if (p.find_first_not_of(" \t") != std::string::npos) parts.push_back(p);
    }
    if (parts.size() > 1)
        for (auto& p : parts) {
            std::vector<std::string> w = words(p);
            if (!w.empty() && !std::all_of(w.begin(), w.end(), [&](const std::string& x) { return PLATFORM.count(x) > 0; })) out.push_back(w);
        }
    return out;
}

static int levenshtein(const std::string& a, const std::string& b) {
    std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) prev[j] = int(j);
    for (size_t i = 1; i <= a.size(); i++) {
        cur[0] = int(i);
        for (size_t j = 1; j <= b.size(); j++) cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

static std::set<std::string> digitsOf(const std::set<std::string>& w) {
    std::set<std::string> d;
    for (auto& x : w) if (allDigits(x)) d.insert(x);
    return d;
}

// How alike a game's title is to a cover's, 0..1.
static double similarity(const std::vector<std::string>& gl, const std::string& nk, const std::set<std::string>& nw) {
    std::string gk = join(gl);
    std::set<std::string> gw(gl.begin(), gl.end());
    if (nk.empty() || gk.empty()) return 0;
    if (digitsOf(gw) != digitsOf(nw)) return 0;     // sequels must agree: "Skool Daze 2" is not "Skool Daze"
    if (nk == gk) return 1;
    double score = 0;
    // the cover's title carries on from the game's ("Elite" / "Elite Plus")
    if (gk.size() >= 5 && nk.compare(0, gk.size(), gk) == 0 && gk.size() >= 0.6 * nk.size()) score = 0.7 + 0.25 * double(gk.size()) / nk.size();
    // shared words, in any order
    if (!nw.empty() && !gw.empty()) {
        double inter = 0;
        for (auto& x : gw) if (nw.count(x)) inter++;
        score = std::max(score, inter / (gw.size() + nw.size() - inter));
    }
    // spelling slips ("Spellbound" / "Spelbound")
    if (gk.size() >= 6 && std::abs(int(gk.size()) - int(nk.size())) <= 2) {
        int d = levenshtein(gk, nk);
        if (d <= std::max(1, int(gk.size()) / 8)) score = std::max(score, 1.0 - double(d) / std::max(gk.size(), nk.size()));
    }
    // all the game's words are in a longer cover title ("Cybertron" / "Cybertron Mission")
    bool containsAll = std::all_of(gw.begin(), gw.end(), [&](const std::string& x) { return nw.count(x) > 0; });
    if (gk.size() >= 6 && containsAll && nw.size() > gw.size() &&
        (gk.size() >= 0.55 * nk.size() || (gl.size() >= 2 && gk.size() >= 0.45 * nk.size())))
        score = std::max(score, 0.72 + 0.2 * double(gk.size()) / nk.size());
    return score;
}

Index::Index(const std::vector<std::string>& n, const std::vector<std::string>& all) : names(n) {
    for (auto& x : names) {
        std::vector<std::string> w = words(x);
        keys.push_back(join(w));
        wordSets.emplace_back(w.begin(), w.end());
    }
    // publishers named in the covers' tags: "(Callisto Computers)"
    static const std::regex PAREN(R"(\(([^)]*)\))"), NUMX(R"(\d+x*)");
    for (auto& x : all)
        for (std::sregex_iterator it(x.begin(), x.end(), PAREN), end; it != end; ++it) {
            std::string k = normalise((*it)[1].str());
            if (k.size() >= 4 && !allDigits(k) && !std::regex_match(k, NUMX)) publishers.insert(k);
        }
}

std::string bestMatch(const std::string& game, const Index& index) {
    std::string best;
    double bestScore = 0;
    for (auto& gl : candidates(game, index.publishers)) {
        if (gl.empty()) continue;
        for (size_t i = 0; i < index.names.size(); i++) {
            const std::string& n = index.names[i];
            double s = similarity(gl, index.keys[i], index.wordSets[i]);
            if (s <= 0) continue;
            if (n.find("(Europe)") != std::string::npos || n.find("(UK)") != std::string::npos) s += 0.001;  // PAL releases on ties
            s -= n.size() * 0.00001;                                                                         // then the plainest name
            if (s > bestScore) { bestScore = s; best = n; }
        }
    }
    return bestScore >= 0.72 ? best : "";
}

}  // namespace boxart
