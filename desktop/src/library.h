// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The games library: a computer's games folder shown as covers (or a list),
// with its folders, sorted by name or by when each game was last played, and
// the box art packs that fill it. As the Android app's games browser: covers
// live beside the games in a "boxart" folder (Manic Miner.tzx ->
// boxart/Manic Miner.jpg), or any picture of the same name beside a game or in
// an images, covers, screenshots or media folder; failing those, the screen
// Kilobyte saved when it was last played.
#pragma once
#include <SDL3/SDL.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class GameLibrary {
public:
    SDL_Renderer* ren = nullptr;
    SDL_Window* win = nullptr;
    std::string prefDir;                                           // the app's own folder: packs, screenshots, play times
    std::function<void(const std::string&)> openGame, toast;
    std::function<void()> openOther;                                // the system's own file picker
    std::function<std::string(const std::string& family)> folderFor;  // the games folder for a computer
    std::function<void(const std::string& family, const std::string& folder)> setFolder;
    std::function<int(const std::string&, int)> geti;               // the app's settings
    std::function<void(const std::string&, int)> seti;
    float area[4] = {0, 0, 0, 0};       // on a touch screen the window fills this (x, y, w, h)

    // The window, while *visible.
    void draw(bool* visible, const char* family, const char* familyName, const char* const* fileTypes);
    // Let go of the pictures' textures (the window has closed).
    void forget();
    bool back();
    ~GameLibrary() { forget(); }

    // A game was loaded (for "recently played").
    void markPlayed(const std::string& path);
    // Where the screen saved for a game goes (its picture when it has no cover).
    std::string shotPath(const std::string& gamePath);
    // A game's picture changed: read the pictures again.
    void picturesChanged() { forget(); }

private:
    struct Entry {
        std::string path, name, title, cover, pic;  // cover: where a cover for it goes; pic: the picture shown
        int kind = 0;
        bool dir = false, up = false;
        long long played = 0;
        int games = 0, folders = 0;                 // a folder: what's in it
        std::vector<std::string> fanPics, fanTitles;  // a folder: up to three of its games, for its tile
        std::vector<int> fanKinds;
    };
    struct Cover { SDL_Texture* tex = nullptr; int w = 0, h = 0; bool tried = false; };

    std::string family, root, dir;                  // dir: the folder shown, root or inside it
    std::vector<Entry> entries;
    std::vector<std::string> types;
    std::map<std::string, Cover> covers;            // by picture file
    std::map<std::string, long long> played;
    bool playedRead = false;
    char find[128] = "";
    bool rescan = true;
    unsigned accent = 0xFF607080;
    int loads = 0;                                  // pictures read this frame
    // long press and the game menu
    bool longPressed = false;
    bool landing = true;              // put the controller on a game when they're next drawn
    std::string landOn;               // ...on this folder, just come out of
    int menuEntry = -1;
    bool menuWanted = false;          // open the game menu (once)
    // the box art job, on its own thread
    std::shared_ptr<std::atomic<bool>> busy = std::make_shared<std::atomic<bool>>(false);
    std::string status;
    // finding a cover in the pack by hand
    bool searching = false;
    Entry searchFor;
    std::string searchLib;
    std::vector<std::string> packNames;
    char searchText[128] = "";

    void scan();
    Cover* picture(const std::string& file);
    void getBoxArt(const char* familyName, std::function<void(const std::string& libDir)> then);
    void match(const std::string& libDir);
    void readPlayed();
    void gather(const Entry& folder);
    void setCover(const Entry& g, const std::string& from);
    void removeCover(const Entry& g);
    void drawTile(const Entry& e, float w, float h, bool hot);
    void drawGameMenu(const char* familyName);
    void drawSearch();
    bool activated();       // the item just drawn was tapped or clicked (not long-pressed)
};
