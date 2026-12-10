// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Box art: the packs of covers on kilobyte-emu.com, and matching game files to
// covers by title. The same rules as the Android app's BoxArt.kt, so a games
// folder's "boxart" covers are shared between them.
#pragma once
#include <set>
#include <string>
#include <vector>

namespace boxart {

// The pack for a computer ("spectrum" -> "spectrum"), or nullptr if it has none.
const char* packFor(const std::string& family);
std::string packUrl(const char* pack);

// The words of a title, without tags like "(Europe)", versions, noise words
// or file extensions.
std::vector<std::string> words(const std::string& name);
std::string normalise(const std::string& name);

// The covers' titles, ready to match many games quickly. `all` includes
// the "[alt]" covers (other releases), which only supply publishers' names.
struct Index {
    std::vector<std::string> names, keys;
    std::vector<std::set<std::string>> wordSets;
    std::set<std::string> publishers;
    Index(const std::vector<std::string>& names, const std::vector<std::string>& all);
};

// The best cover for a game file's name, or "" if none is close enough.
std::string bestMatch(const std::string& game, const Index& index);

// The game's name without its extensions ("Manic Miner.tzx.zip" -> "Manic Miner").
std::string stem(const std::string& fileName);

}  // namespace boxart
