// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "core/background.h"
#include "library.h"
#include "boxart.h"
#include "platform.h"
#include "zipread.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <map>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <set>
#include <thread>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_WINDOWS_UTF8
#define STBI_NO_STDIO_WARNINGS
#include "stb_image.h"

static std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
static std::string baseOf(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
}
static bool exists(const std::string& p) { return SDL_GetPathInfo(p.c_str(), nullptr); }

static bool copyFile(const std::string& from, const std::string& to) {
    size_t n = 0;
    void* d = SDL_LoadFile(from.c_str(), &n);
    if (!d) return false;
    bool ok = SDL_SaveFile(to.c_str(), d, n);
    SDL_free(d);
    return ok;
}

// The cover's file beside a game: its name up to the last dot, as Android names it.
static std::string coverPath(const std::string& gamePath) {
    std::string dir = gamePath.substr(0, gamePath.find_last_of("/\\") + 1), name = baseOf(gamePath);
    size_t dot = name.rfind('.');
    if (dot != std::string::npos && dot > 0) name.erase(dot);
    return dir + "boxart/" + name + ".jpg";
}

// ------------------------------------------------------------ stand-in art
// Games without a cover get a drawing of what they came on (a cassette, a
// floppy disk or a cartridge) with the title on its label, tinted for the
// computer: the Android app's MediaArt, drawn with ImGui.

enum Kind { TAPE, DISK525, DISK35, CARTRIDGE, HARD_DISK };

static int kindFor(const std::string& family, const std::string& fileName) {
    static const std::set<std::string> TAPE_X = {"tap", "tzx", "pzx", "csw", "szx", "rzx", "mdv", "mdr", "cdt", "uef", "cas", "p", "81", "p81",
                                                 "tape", "t64", "sna", "z80", "cmd", "atm"};
    static const std::set<std::string> CART_X = {"crt", "car", "rom", "a0", "ccc", "bin", "mx1", "mx2", "rpk"};
    static const std::set<std::string> HARD_X = {"hdd", "vhd", "hdf"};
    std::string n = lower(fileName), ext;
    size_t dot = n.rfind('.');
    if (dot != std::string::npos) ext = n.substr(dot + 1);
    if (ext == "zip" || ext == "gz") {          // "Game.tzx.zip": the inner extension
        n.erase(dot);
        size_t d2 = n.rfind('.');
        ext = d2 == std::string::npos ? "" : n.substr(d2 + 1);
    }
    const std::string& f = family;
    if (TAPE_X.count(ext)) return TAPE;
    if (CART_X.count(ext)) return CARTRIDGE;
    if (HARD_X.count(ext)) return HARD_DISK;
    if (ext == "dsk" && (f == "cpc" || f == "spectrum" || f == "msx")) return DISK35;
    if (ext == "st" || ext == "msa" || ext == "adf" || f == "mac" || f == "amiga" || f == "lisa") return DISK35;
    if (!ext.empty() && ext.size() <= 4 && !std::isdigit(static_cast<unsigned char>(ext[0])) && ext != "img" && ext != "ima") return DISK525;
    // what the computer's games usually came on
    if (f == "pc" || f == "apple2" || f == "bbc" || f == "acornsys" || f == "c64" || f == "atari800" || f == "pet" || f == "rainbow") return DISK525;
    if (f == "ti99") return CARTRIDGE;
    if (f == "cpc" || f == "atarist" || f == "pc486" || f == "pentium" || f == "imac") return DISK35;
    return TAPE;
}

static unsigned accentFor(const std::string& f) {
    static const std::map<std::string, unsigned> A = {
        {"spectrum", 0xD8332B}, {"cpc", 0x2F7FC8}, {"c64", 0x6C5EB5}, {"vic20", 0x8B6A3E}, {"bbc", 0xC8282B}, {"apple2", 0x44A047},
        {"zx81", 0x505055}, {"atari800", 0xC86A1E}, {"electron", 0x2E8B57}, {"oric", 0xD8393B}, {"dragon", 0xB52A22}, {"coco", 0x3A62B0},
        {"trs80", 0xC9A86A}, {"pc", 0x1F3C8C}, {"atarist", 0x4C5A6E}, {"mac", 0x8A7F6A}, {"lisa", 0x9C8F74}, {"amiga", 0x2E64C8},
        {"msx", 0x3C3C46}, {"ti99", 0x2B2B2E}, {"pet", 0x7A766C}, {"rainbow", 0x1F3F8F}, {"ql", 0xE0242C}};
    auto i = A.find(f);
    return 0xFF000000u | (i == A.end() ? 0x607080u : i->second);
}

// 0xAARRGGBB (as on Android) to ImGui's colour
static ImU32 col(unsigned argb) {
    return IM_COL32((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF, (argb >> 24) & 0xFF);
}
static unsigned darker(unsigned c, float f) {
    auto ch = [&](int sh) { return unsigned(std::min(255.0f, ((c >> sh) & 0xFF) * f)) << sh; };
    return 0xFF000000u | ch(16) | ch(8) | ch(0);
}

// Drawing in the Android art's 300 x 360 units, placed and scaled into the tile.
struct Art {
    ImDrawList* dl;
    ImVec2 o;
    float s;
    ImVec2 at(float x, float y) const { return ImVec2(o.x + x * s, o.y + y * s); }
    void rect(float l, float t, float r, float b, unsigned c, float rad = 0) const { dl->AddRectFilled(at(l, t), at(r, b), col(c), rad * s); }
    // a top-to-bottom gradient with rounded corners: the ends solid, the middle shaded
    void grad(float l, float t, float r, float b, unsigned top, unsigned bot, float rad) const {
        dl->AddRectFilled(at(l, t), at(r, t + (b - t) / 2 + 1), col(top), rad * s, ImDrawFlags_RoundCornersTop);
        dl->AddRectFilled(at(l, t + (b - t) / 2), at(r, b), col(bot), rad * s, ImDrawFlags_RoundCornersBottom);
        dl->AddRectFilledMultiColor(at(l, t + rad), at(r, b - rad), col(top), col(top), col(bot), col(bot));
    }
    void circle(float x, float y, float r, unsigned c) const { dl->AddCircleFilled(at(x, y), r * s, col(c)); }
    void shadow(float l, float t, float r, float b, float rad) const { rect(l + 6, t + 8, r + 6, b + 8, 0x55000000, rad); }

    // the title in up to three lines, as large as fits the box
    void label(float l, float t, float r, float b, const std::string& title, unsigned c, float maxSize) const {
        ImFont* font = ImGui::GetFont();
        float boxW = (r - l) * s, boxH = (b - t) * s;
        std::vector<std::string> words, lines;
        std::string w;
        for (char ch : title + " ") {
            if (ch == ' ') { if (!w.empty()) words.push_back(w); w.clear(); }
            else w += ch;
        }
        float size = maxSize * s;
        auto width = [&](const std::string& x) { return font->CalcTextSizeA(size, FLT_MAX, 0, x.c_str()).x; };
        for (;;) {
            lines.clear();
            std::string cur;
            for (auto& x : words) {
                std::string tt = cur.empty() ? x : cur + " " + x;
                if (width(tt) <= boxW || cur.empty()) cur = tt;
                else { lines.push_back(cur); cur = x; }
            }
            if (!cur.empty()) lines.push_back(cur);
            bool fits = lines.size() <= 3 && lines.size() * size * 1.15f <= boxH;
            for (auto& x : lines) if (width(x) > boxW) fits = false;
            if (fits || size <= 11) break;
            size -= 1;
        }
        if (lines.size() > 3) { lines.resize(3); lines[2] += "..."; }
        float lh = size * 1.15f, y = o.y + t * s + boxH / 2 - lh * lines.size() / 2;
        for (auto x : lines) {
            while (x.size() > 1 && width(x) > boxW) x = x.substr(0, x.size() - 2) + ".";
            float tw = width(x);
            dl->AddText(font, size, ImVec2(o.x + l * s + (boxW - tw) / 2, y), col(c), x.c_str());
            y += lh;
        }
    }
};

static void drawMedia(const Art& a, int kind, const std::string& title, unsigned accent) {
    const float w = 300, h = 360;
    const unsigned paper = 0xFFF4F1EA, ink = 0xFF1D1B19;
    switch (kind) {
    case TAPE: {
        float l = 14, t = 92, r = w - 14, b = 270;
        a.shadow(l, t, r, b, 14);
        a.grad(l, t, r, b, 0xFF3A3A3F, 0xFF1E1E22, 14);
        float ll = l + 16, lt = t + 12, lr = r - 16, lb = b - 46;
        a.rect(ll, lt, lr, lb, 0xFFF2EEE4, 6);
        a.rect(ll, lb - 30, lr, lb - 16, accent);
        float cx = (ll + lr) / 2, wl = cx - 62, wt = lb - 58, wr = cx + 62, wb = lb - 24;
        a.rect(wl, wt, wr, wb, 0xFF2A2420, 14);
        for (float x : {wl + 22, wr - 22}) { a.circle(x, (wt + wb) / 2, 13, 0xFFDDD6C8); a.circle(x, (wt + wb) / 2, 5, 0xFF2A2420); }
        a.label(ll + 10, lt + 6, lr - 10, wt - 4, title, ink, 34);
        // the ramp along the bottom edge, with its screw holes
        a.dl->AddQuadFilled(a.at(l + 50, b), a.at(l + 66, b - 30), a.at(r - 66, b - 30), a.at(r - 50, b), col(0xFF2C2C31));
        for (float x : {l + 90, (l + r) / 2 - 12, (l + r) / 2 + 12, r - 90}) a.circle(x, b - 14, 5, 0xFF111114);
        break;
    }
    case DISK525: {
        float sz = 272, l = (w - sz) / 2, t = (h - sz) / 2, r = (w + sz) / 2, b = (h + sz) / 2;
        a.shadow(l, t, r, b, 4);
        a.grad(l, t, r, b, 0xFF26262A, 0xFF0F0F12, 4);
        float ll = l + 18, lt = t + 14, lr = r - 18, lb = t + 108;
        a.rect(ll, lt, lr, lb, paper);
        a.rect(ll, lt, lr, lt + 12, accent);
        a.label(ll + 8, lt + 16, lr - 8, lb - 4, title, ink, 34);
        float cx = (l + r) / 2, cy = t + 168;
        a.circle(cx, cy, 34, 0xFF5A4A36);
        a.circle(cx, cy, 20, 0xFF0A0A0C);
        a.circle(cx + 50, cy + 4, 5, 0xFF5A4A36);
        a.rect(cx - 11, cy + 46, cx + 11, b - 10, 0xFF5A4A36, 11);
        a.rect(r - 6, t + 40, r + 1, t + 62, 0xFF0F0F12);
        break;
    }
    case DISK35: {
        float sz = 266, l = (w - sz) / 2, t = (h - sz) / 2, r = (w + sz) / 2, b = (h + sz) / 2;
        a.shadow(l, t, r, b, 8);
        a.grad(l, t, r, b, accent, darker(accent, 0.75f), 8);
        float sl = l + 62, sr = r - 50, sb = t + 92;
        a.dl->AddRectFilledMultiColor(a.at(sl, t), a.at(sr, sb), col(0xFFD6D9DE), col(0xFF9EA3AA), col(0xFF9EA3AA), col(0xFFD6D9DE));
        a.rect((sl + sr) / 2 + 6, t + 14, (sl + sr) / 2 + 34, sb - 18, 0xFF55595F);
        float ll = l + 26, lt = t + 116, lr = r - 26, lb = b - 6;
        a.rect(ll, lt, lr, lb, paper, 4);
        a.label(ll + 10, lt + 8, lr - 10, lb - 10, title, ink, 38);
        break;
    }
    case CARTRIDGE: {
        float l = 40, t = 20, r = w - 40, b = h - 26;
        a.shadow(l, t, r, b, 12);
        a.grad(l, t, r, b, 0xFF3C3C42, 0xFF1F1F24, 12);
        for (int i = 0; i < 5; i++) a.rect(l + 24, t + 16 + i * 12, r - 24, t + 21 + i * 12, 0xFF2A2A2F);
        float ll = l + 18, lt = t + 86, lr = r - 18, lb = b - 46;
        a.rect(ll, lt, lr, lb, accent, 6);
        a.rect(ll + 8, lt + 26, lr - 8, lb - 8, paper, 4);
        a.label(ll + 16, lt + 32, lr - 16, lb - 14, title, ink, 36);
        a.rect(l + 50, b - 30, r - 50, b, 0xFF1A1A1E);
        for (float x = l + 56; x < r - 60; x += 11) a.rect(x, b - 24, x + 5, b, 0xFFC9A24A);
        break;
    }
    default: {
        float l = 20, t = 70, r = w - 20, b = h - 70;
        a.shadow(l, t, r, b, 10);
        a.grad(l, t, r, b, 0xFFB9BDC3, 0xFF83888F, 10);
        for (auto p : {ImVec2(l + 14, t + 14), ImVec2(r - 14, t + 14), ImVec2(l + 14, b - 14), ImVec2(r - 14, b - 14)}) a.circle(p.x, p.y, 5, 0xFF6B7077);
        float ll = l + 30, lt = t + 26, lr = r - 30, lb = b - 26;
        a.rect(ll, lt, lr, lb, paper, 4);
        a.rect(ll, lt, lr, lt + 14, accent);
        a.label(ll + 10, lt + 20, lr - 10, lb - 8, title, ink, 36);
    }
    }
}

// ------------------------------------------------------------ the library

static const std::set<std::string> IMAGE_EXT = {"png", "jpg", "jpeg", "gif", "bmp"};
static const std::vector<std::string> IMAGE_DIRS = {"images", "covers", "boxart", "screenshots", "media"};

static std::vector<std::string> listDir(const std::string& dir) {
    std::vector<std::string> names;
    SDL_EnumerateDirectory(dir.c_str(), [](void* ud, const char*, const char* name) {
        static_cast<std::vector<std::string>*>(ud)->push_back(name);
        return SDL_ENUM_CONTINUE;
    }, &names);
    return names;
}
static bool isDir(const std::string& p) {
    SDL_PathInfo i;
    return SDL_GetPathInfo(p.c_str(), &i) && i.type == SDL_PATHTYPE_DIRECTORY;
}
static std::string extOf(const std::string& name) {
    size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? "" : lower(name.substr(dot + 1));
}
static std::string noExt(const std::string& name) {
    size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}
static bool isPicDir(const std::string& name) {
    for (auto& d : IMAGE_DIRS) if (lower(name) == d) return true;
    return false;
}
// "Elite (1984)(Acornsoft)[!].ssd" -> "Elite"
static std::string cleanTitle(const std::string& name) {
    std::string t, raw = boxart::stem(name);
    int depth = 0;
    for (char c : raw) {
        if (c == '(' || c == '[') depth++;
        else if ((c == ')' || c == ']') && depth > 0) depth--;
        else if (depth == 0) t += c == '_' ? ' ' : c;
    }
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    return t.empty() ? raw : t;
}

void GameLibrary::forget() {
    for (auto& c : covers) if (c.second.tex) SDL_DestroyTexture(c.second.tex);
    covers.clear();
    rescan = true;
}

std::string GameLibrary::shotPath(const std::string& gamePath) {
    std::string d = prefDir + "shots/";
    SDL_CreateDirectory(d.c_str());
    return d + baseOf(gamePath) + ".bmp";
}

void GameLibrary::readPlayed() {
    if (playedRead) return;
    playedRead = true;
    size_t n = 0;
    char* d = static_cast<char*>(SDL_LoadFile((prefDir + "played.txt").c_str(), &n));
    if (!d) return;
    std::string s(d, n), line;
    SDL_free(d);
    size_t at = 0;
    while (at < s.size()) {
        size_t e = s.find('\n', at);
        if (e == std::string::npos) e = s.size();
        line = s.substr(at, e - at);
        at = e + 1;
        size_t tab = line.find('\t');
        if (tab != std::string::npos) played[line.substr(tab + 1)] = std::atoll(line.substr(0, tab).c_str());
    }
}

void GameLibrary::markPlayed(const std::string& path) {
    readPlayed();
    played[path] = (long long)time(nullptr);
    std::string s;
    for (auto& p : played) s += std::to_string(p.second) + "\t" + p.first + "\n";
    SDL_SaveFile((prefDir + "played.txt").c_str(), s.data(), s.size());
    rescan = true;
}

// The folder shown: its folders and the games this computer can load, each
// with its picture.
void GameLibrary::scan() {
    readPlayed();
    loads = 0;
    entries.clear();
    std::set<std::string> ok(types.begin(), types.end());
    ok.insert("zip");
    auto isGame = [&](const std::string& name) {
        return ok.count(extOf(name)) && lower(name).find("-boxart.zip") == std::string::npos;
    };
    // pictures by name: beside the games or in a pictures folder (boxart wins)
    auto picsIn = [&](const std::string& d, const std::vector<std::string>& names) {
        std::map<std::string, std::string> pics;
        auto add = [&](const std::string& from) {
            for (auto& n : listDir(from)) if (IMAGE_EXT.count(extOf(n))) pics[lower(noExt(n))] = from + n;
        };
        add(d);
        for (auto it = IMAGE_DIRS.rbegin(); it != IMAGE_DIRS.rend(); ++it)
            for (auto& n : names) if (lower(n) == *it) add(d + n + "/");
        return pics;
    };
    auto pictureFor = [&](const std::map<std::string, std::string>& pics, const std::string& gamePath, const std::string& name) {
        auto p = pics.find(lower(noExt(name)));
        if (p != pics.end()) return p->second;
        std::string shot = shotPath(gamePath);
        return exists(shot) ? shot : std::string();
    };

    if (dir != root && dir.size() > root.size()) {
        Entry up;
        up.up = up.dir = true;
        std::string d = dir.substr(0, dir.size() - 1);
        up.path = d.substr(0, d.find_last_of('/') + 1);
        up.name = up.title = "Up";
        entries.push_back(up);
    }
    std::vector<std::string> names = listDir(dir);
    auto pics = picsIn(dir, names);
    for (auto& name : names) {
        if (name.empty() || name[0] == '.') continue;
        std::string path = dir + name;
        if (isDir(path)) {
            if (isPicDir(name)) continue;
            Entry f;
            f.dir = true;
            f.path = path + "/";
            f.name = f.title = name;
            // inside: how many games and folders, and three of them for the tile (covers first)
            std::vector<std::string> inner = listDir(f.path);
            auto innerPics = picsIn(f.path, inner);
            std::vector<std::string> withPic, without;
            for (auto& n : inner) {
                if (n.empty() || n[0] == '.') continue;
                if (isDir(f.path + n)) { if (!isPicDir(n)) f.folders++; continue; }
                if (!isGame(n)) continue;
                f.games++;
                (pictureFor(innerPics, f.path + n, n).empty() ? without : withPic).push_back(n);
            }
            std::sort(withPic.begin(), withPic.end());
            std::sort(without.begin(), without.end());
            for (auto* list : {&withPic, &without})
                for (auto& n : *list) {
                    if (f.fanTitles.size() >= 3) break;
                    f.fanPics.push_back(pictureFor(innerPics, f.path + n, n));
                    f.fanTitles.push_back(cleanTitle(n));
                    f.fanKinds.push_back(kindFor(family, n));
                }
            entries.push_back(f);
            continue;
        }
        if (!isGame(name)) continue;
        Entry g;
        g.path = path;
        g.name = name;
        g.title = cleanTitle(name);
        g.cover = coverPath(path);
        g.pic = pictureFor(pics, path, name);
        g.kind = kindFor(family, name);
        auto pl = played.find(path);
        if (pl != played.end()) g.played = pl->second;
        entries.push_back(g);
    }
    bool byRecent = geti && geti("libRecent", 0);
    std::stable_sort(entries.begin(), entries.end(), [byRecent](const Entry& a, const Entry& b) {
        if (a.up != b.up) return a.up;
        if (a.dir != b.dir) return a.dir;
        if (byRecent && !a.dir && a.played != b.played) return a.played > b.played;
        return lower(a.title) < lower(b.title);
    });
    rescan = false;
}

GameLibrary::Cover* GameLibrary::picture(const std::string& p) {
    if (p.empty()) return nullptr;
    Cover& c = covers[p];
    if (c.tried) return c.tex ? &c : nullptr;
    if (loads >= 4) return nullptr;     // a few a frame keeps scrolling smooth
    loads++;
    c.tried = true;
    int w, h, n;
    unsigned char* px = stbi_load(p.c_str(), &w, &h, &n, 4);
    if (!px) return nullptr;
    if (SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4)) {
        c.tex = SDL_CreateTextureFromSurface(ren, s);
        if (c.tex) SDL_SetTextureScaleMode(c.tex, SDL_SCALEMODE_LINEAR);
        SDL_DestroySurface(s);
    }
    stbi_image_free(px);
    c.w = w;
    c.h = h;
    return c.tex ? &c : nullptr;
}

// The computer's box art library: fetched once (or taken from the games
// folder, if the pack is there), unpacked into the app's own folder; then().
void GameLibrary::getBoxArt(const char* familyName, std::function<void(const std::string&)> then) {
    const char* pack = boxart::packFor(family);
    if (!pack || *busy) return;
    std::string base = prefDir + "BoxArt/", libDir = base + pack + "/";
    SDL_CreateDirectory(libDir.c_str());
    if (exists(libDir + ".pack")) { then(libDir); return; }
    std::string local = root + pack + "-boxart.zip";
    std::string zip = exists(local) ? local : base + pack + "-boxart.zip";
    *busy = true;
    auto unpack = [this, libDir, zip, local, then] {
        status = "Unpacking the covers...";
        auto b = busy;
        background::run([this, b, libDir, zip, local, then] {
            int n = 0;
            bool ok = eachInZipFile(zip, [](const std::string& name) { return extOf(name) == "jpg"; },
                                    [&](const std::string& name, const std::vector<uint8_t>& d) {
                                        if (SDL_SaveFile((libDir + baseOf(name)).c_str(), d.data(), d.size())) n++;
                                    });
            if (zip != local) SDL_RemovePath(zip.c_str());
            if (ok && n > 0) {
                std::string mark = "unpacked " + std::to_string(n);
                SDL_SaveFile((libDir + ".pack").c_str(), mark.data(), mark.size());
            }
            kbRunOnMainThread([this, b, ok, n, libDir, then] {
                *b = false;
                if (!ok || n == 0) { status = "The box art pack wasn't a ZIP of covers."; return; }
                status.clear();
                then(libDir);
            });
        });
    };
    if (zip == local) { unpack(); return; }
    status = std::string("Downloading the ") + familyName + " box art pack. This only happens once...";
    kbDownload(boxart::packUrl(pack), zip, [this, unpack](bool ok, const std::string& err) {
        if (!ok) {
            *busy = false;
            status = "Couldn't download the box art pack: " + err;
            return;
        }
        unpack();
    });
}

// Covers for the games here without a picture, matched by title.
void GameLibrary::match(const std::string& libDir) {
    std::vector<Entry> todo;
    for (auto& g : entries) if (!g.dir && (g.pic.empty() || g.pic == shotPath(g.path))) todo.push_back(g);
    if (todo.empty()) { status = "Every game here has a cover."; return; }
    *busy = true;
    status = "Matching " + std::to_string(todo.size()) + " games to covers...";
    auto b = busy;
    background::run([this, b, todo, libDir] {
        std::vector<std::string> all, main;
        for (auto& n : listDir(libDir)) {
            if (extOf(n) != "jpg") continue;
            all.push_back(n);
            if (n.find("[alt") == std::string::npos) main.push_back(n);
        }
        boxart::Index index(main, all);
        int found = 0;
        for (auto& g : todo) {
            std::string art = boxart::bestMatch(g.name, index);
            if (art.empty()) continue;
            SDL_CreateDirectory(g.cover.substr(0, g.cover.find_last_of('/') + 1).c_str());
            if (copyFile(libDir + art, g.cover)) found++;
        }
        size_t total = todo.size();
        kbRunOnMainThread([this, b, found, total] {
            *b = false;
            status = "Found covers for " + std::to_string(found) + " of the " + std::to_string(total) + " games without one.";
            forget();
        });
    });
}

// A cover for a game: copied into its folder's boxart folder, in place of any other.
void GameLibrary::setCover(const Entry& g, const std::string& from) {
    std::string ext = extOf(from);
    if (ext.empty()) ext = "jpg";
    std::string dest = g.cover.substr(0, g.cover.size() - 3) + ext;
    SDL_CreateDirectory(dest.substr(0, dest.find_last_of('/') + 1).c_str());
    for (auto& e : IMAGE_EXT) {
        std::string other = g.cover.substr(0, g.cover.size() - 3) + e;
        if (other != dest) SDL_RemovePath(other.c_str());
    }
    if (copyFile(from, dest)) status = "New cover for " + g.title + ".";
    else status = "Couldn't save the cover.";
    forget();
}

void GameLibrary::removeCover(const Entry& g) {
    for (auto& e : IMAGE_EXT) SDL_RemovePath((g.cover.substr(0, g.cover.size() - 3) + e).c_str());
    if (!g.pic.empty()) SDL_RemovePath(g.pic.c_str());
    status = "Removed the cover of " + g.title + ".";
    forget();
}

// Every game in the folders inside a folder (however deep) moved up into it,
// with its cover. Same names get a number; exact copies are kept once; folders
// left empty go.
void GameLibrary::gather(const Entry& folder) {
    std::set<std::string> ok(types.begin(), types.end());
    ok.insert("zip");
    int moved = 0, dupes = 0, failed = 0;
    auto same = [](const std::string& a, const std::string& b) {
        size_t na = 0, nb = 0;
        void* da = SDL_LoadFile(a.c_str(), &na);
        void* db = SDL_LoadFile(b.c_str(), &nb);
        bool s = da && db && na == nb && std::memcmp(da, db, na) == 0;
        SDL_free(da);
        SDL_free(db);
        return s;
    };
    std::function<void(const std::string&)> walk = [&](const std::string& d) {
        for (auto& n : listDir(d)) {
            std::string p = d + n;
            if (isDir(p)) { walk(p + "/"); continue; }
            if (d == folder.path || !ok.count(extOf(n))) continue;
            std::string dest = folder.path + n;
            if (exists(dest)) {
                if (same(p, dest)) { SDL_RemovePath(p.c_str()); dupes++; continue; }
                std::string b = noExt(n), x = extOf(n);
                for (int i = 2; exists(dest); i++) dest = folder.path + b + " (" + std::to_string(i) + ")" + (x.empty() ? "" : "." + x);
            }
            if (!SDL_RenamePath(p.c_str(), dest.c_str())) { failed++; continue; }
            moved++;
            // its cover comes too
            for (auto& e : IMAGE_EXT) {
                std::string c = d + "boxart/" + noExt(n) + "." + e;
                if (!exists(c)) continue;
                SDL_CreateDirectory((folder.path + "boxart/").c_str());
                SDL_RenamePath(c.c_str(), (folder.path + "boxart/" + noExt(baseOf(dest)) + "." + e).c_str());
            }
        }
        if (d != folder.path && listDir(d).empty()) SDL_RemovePath(d.c_str());
    };
    walk(folder.path);
    // folders now holding only an empty boxart folder go too
    std::function<bool(const std::string&)> prune = [&](const std::string& d) {
        bool empty = true;
        for (auto& n : listDir(d)) {
            std::string p = d + n;
            if (isDir(p) && prune(p + "/")) continue;
            empty = false;
        }
        if (empty && d != folder.path) SDL_RemovePath(d.c_str());
        return empty;
    };
    prune(folder.path);
    status = "Gathered " + std::to_string(moved) + " games into " + folder.name +
             (dupes ? ", " + std::to_string(dupes) + " copies left out" : "") + (failed ? ", " + std::to_string(failed) + " couldn't be moved" : "") + ".";
    forget();
}

bool GameLibrary::activated() {
    ImGuiIO& io = ImGui::GetIO();
    // a long press (a finger held still) is the game menu, not a tap
    if (ImGui::IsItemActive() && io.MouseDownDuration[0] > 0.55f && io.MouseDragMaxDistanceSqr[0] < 100 && !longPressed) {
        longPressed = true;
        return false;
    }
    if (ImGui::IsItemDeactivated() && longPressed) return false;
    if (kbPadUi() && ImGui::IsItemDeactivated() && !io.MouseReleased[0]) return true;      // the controller's A
    return ImGui::IsItemDeactivated() && ImGui::IsItemHovered() && !longPressed && io.MouseDragMaxDistanceSqr[0] < 200;
}

// A tile: a cover, the drawn tape or disk, a folder, or the way up.
void GameLibrary::drawTile(const Entry& e, float tileW, float tileH, bool hot) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetItemRectMin();
    float fs = ImGui::GetFontSize();
    if (hot) dl->AddRectFilled(at, ImVec2(at.x + tileW, at.y + tileH), ImGui::GetColorU32(ImGuiCol_FrameBgHovered), fs * 0.3f);
    float s = std::min(tileW / 300, tileH / 360);
    Art a{dl, ImVec2(at.x + (tileW - 300 * s) / 2, at.y + (tileH - 360 * s) / 2), s};
    if (e.up) {
        // an arrow pointing up
        a.dl->AddTriangleFilled(a.at(150, 60), a.at(250, 170), a.at(50, 170), ImGui::GetColorU32(ImGuiCol_Text));
        a.dl->AddRectFilled(a.at(115, 165), a.at(185, 300), ImGui::GetColorU32(ImGuiCol_Text));
        return;
    }
    if (e.dir) {
        // the folder, with three of its games fanned out inside
        float top = 70, bottom = 340, left = 14, right = 300 - 14;
        a.grad(left, top - 26, left + 120, top + 20, 0xFFB86A12, 0xFFB86A12, 14);
        a.grad(left, top, right, bottom, 0xFFB86A12, 0xFF7A420A, 18);
        size_t n = e.fanTitles.size();
        static const float ANG[3][3] = {{0}, {-7, 7}, {-10, 0, 10}};
        for (size_t i = 0; i < n; i++) {
            float ang = ANG[n - 1][i] * 3.14159265f / 180, ch = 210;
            float cx = 150 + (float(i) - (n - 1) / 2.0f) * 58;
            Cover* cv = picture(e.fanPics[i]);
            float cw = cv ? std::min(170.0f, cv->w * ch / cv->h) : 150;
            ImVec2 pivot = a.at(cx, top + 30 + ch);
            auto rot = [&](float x, float y) {   // a point of the cover, turned about the pivot
                ImVec2 p = a.at(x, y);
                float dx = p.x - pivot.x, dy = p.y - pivot.y;
                return ImVec2(pivot.x + dx * std::cos(ang) - dy * std::sin(ang), pivot.y + dx * std::sin(ang) + dy * std::cos(ang));
            };
            float l = cx - cw / 2, t = top + 22, r = cx + cw / 2, b = top + 22 + ch;
            dl->AddQuadFilled(rot(l + 4, t + 4), rot(r + 4, t + 4), rot(r + 4, b + 4), rot(l + 4, b + 4), col(0x66000000));
            if (cv) dl->AddImageQuad(ImTextureRef(ImTextureID(reinterpret_cast<intptr_t>(cv->tex))), rot(l, t), rot(r, t), rot(r, b), rot(l, b));
            else {
                // its tape or disk, small
                float ms = (r - l) / 300 * s;
                drawMedia(Art{dl, ImVec2(a.o.x + l * s, a.o.y + t * s + (b - t) * s / 2 - 180 * ms), ms}, e.fanKinds[i], e.fanTitles[i], accent);
            }
        }
        if (n == 0) a.rect(left + 24, top + 18, right - 24, top + 180, 0xFFEDE6D6, 8);
        float front = 190;
        a.grad(left, front, right, bottom, 0xFFF6B444, 0xFFD9851C, 18);
        a.rect(left + 18, front + 6, right - 18, front + 9, 0x55FFFFFF);
        std::string label = e.games ? std::to_string(e.games) + (e.games == 1 ? " game" : " games")
                          : e.folders ? std::to_string(e.folders) + (e.folders == 1 ? " folder" : " folders") : "empty";
        a.label(left + 10, bottom - 75, right - 10, bottom - 20, label, 0xCC3B2208, 34);
        return;
    }
    Cover* cv = picture(e.pic);
    if (cv) {
        // the whole picture, as large as fits, on the tile's floor
        float k = std::min(tileW / cv->w, tileH / cv->h), w = cv->w * k, h = cv->h * k;
        ImVec2 p0(at.x + (tileW - w) / 2, at.y + (tileH - h));
        dl->AddImage(ImTextureRef(ImTextureID(reinterpret_cast<intptr_t>(cv->tex))), p0, ImVec2(p0.x + w, p0.y + h));
        if (hot) dl->AddRect(p0, ImVec2(p0.x + w, p0.y + h), ImGui::GetColorU32(ImGuiCol_ButtonHovered), 0.0f, 0, 3.0f);
    } else {
        drawMedia(a, e.kind, e.title, accent);
    }
}

void GameLibrary::drawGameMenu(const char* familyName) {
    if (menuWanted) {
        ImGui::OpenPopup("##gamemenu");
        menuWanted = false;
    }
    if (!ImGui::BeginPopup("##gamemenu")) { menuEntry = -1; return; }
    if (menuEntry < 0 || size_t(menuEntry) >= entries.size()) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    Entry e = entries[size_t(menuEntry)];
    ImGui::TextDisabled("%s", e.name.c_str());
    ImGui::Separator();
    bool done = false;
    if (e.dir) {
        if (ImGui::MenuItem("Gather the games from its sub-folders into it")) { gather(e); done = true; }
    } else {
        if (ImGui::MenuItem("Choose a picture for the cover...")) {
            struct Ask { GameLibrary* lib; Entry g; };
            static const SDL_DialogFileFilter IMAGES[] = {{"Pictures", "png;jpg;jpeg;gif;bmp"}};
            kbShowOpenFileDialog([](void* ud, const char* const* list, int) {
                std::unique_ptr<Ask> a(static_cast<Ask*>(ud));
                if (!list || !list[0]) return;
                std::string f = list[0];
                GameLibrary* lib = a->lib;
                Entry g = a->g;
                kbRunOnMainThread([lib, g, f] { lib->setCover(g, f); });
            }, new Ask{this, e}, win, IMAGES, 1, nullptr, false);
            done = true;
        }
        if (boxart::packFor(family) && ImGui::MenuItem("Find the cover in the box art pack...")) {
            Entry g = e;
            getBoxArt(familyName, [this, g](const std::string& lib) {
                searchFor = g;
                searchLib = lib;
                packNames.clear();
                for (auto& n : listDir(lib)) if (extOf(n) == "jpg") packNames.push_back(n);
                std::sort(packNames.begin(), packNames.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
                std::string w;
                for (auto& x : boxart::words(g.name)) w += (w.empty() ? "" : " ") + x;
                std::snprintf(searchText, sizeof searchText, "%s", w.c_str());
                searching = true;
            });
            done = true;
        }
        if (!e.pic.empty() && ImGui::MenuItem("Remove the cover")) { removeCover(e); done = true; }
    }
    if (done) { menuEntry = -1; ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

// Covers in the pack whose names hold every word typed, to choose one by hand.
void GameLibrary::drawSearch() {
    if (!searching) return;
    if (!ImGui::IsPopupOpen("Find the cover")) ImGui::OpenPopup("Find the cover");
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x * 0.92f, ImGui::GetFontSize() * 48), io.DisplaySize.y * 0.8f), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("Find the cover", &searching)) return;
    ImGui::TextWrapped("A cover for %s:", searchFor.name.c_str());
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##q", "Words in the title", searchText, sizeof searchText);
    std::vector<std::string> want;
    std::string w;
    for (char c : lower(searchText) + " ") {
        if (c == ' ') { if (!w.empty()) want.push_back(w); w.clear(); }
        else w += c;
    }
    std::vector<const std::string*> hits;
    for (auto& n : packNames) {
        std::string ln = lower(n);
        bool all = true;
        for (auto& x : want) if (ln.find(x) == std::string::npos) all = false;
        if (all) hits.push_back(&n);
        if (hits.size() >= 60) break;
    }
    if (hits.empty()) ImGui::TextDisabled("No covers in the pack have those words. Try fewer.");
    ImGui::BeginChild("##hits");
    float fs = ImGui::GetFontSize(), tw = fs * 7, th = tw * 4 / 3, gap = ImGui::GetStyle().ItemSpacing.x;
    int cols = std::max(1, int((ImGui::GetContentRegionAvail().x + gap) / (tw + gap)));
    for (size_t i = 0; i < hits.size(); i++) {
        if (i % size_t(cols)) ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::PushID(int(i));
        bool hit = ImGui::InvisibleButton("##c", ImVec2(tw, th));
        ImVec2 at = ImGui::GetItemRectMin();
        if (Cover* cv = picture(searchLib + *hits[i])) {
            float k = std::min(tw / cv->w, th / cv->h);
            ImVec2 p0(at.x + (tw - cv->w * k) / 2, at.y + th - cv->h * k);
            ImGui::GetWindowDrawList()->AddImage(ImTextureRef(ImTextureID(reinterpret_cast<intptr_t>(cv->tex))), p0,
                                                 ImVec2(p0.x + cv->w * k, p0.y + cv->h * k));
        }
        if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRect(at, ImVec2(at.x + tw, at.y + th), ImGui::GetColorU32(ImGuiCol_ButtonHovered), 0.0f, 0, 3.0f);
        ImVec2 lp = ImGui::GetCursorScreenPos();
        ImVec4 clip(lp.x, lp.y, lp.x + tw, lp.y + ImGui::GetTextLineHeight() * 2);
        ImGui::GetWindowDrawList()->AddText(nullptr, 0, lp, ImGui::GetColorU32(ImGuiCol_Text), noExt(*hits[i]).c_str(), nullptr, tw, &clip);
        ImGui::Dummy(ImVec2(tw, ImGui::GetTextLineHeight() * 2));
        ImGui::PopID();
        ImGui::EndGroup();
        if (hit) {
            setCover(searchFor, searchLib + *hits[i]);
            searching = false;
            ImGui::CloseCurrentPopup();
            break;
        }
    }
    ImGui::EndChild();
    ImGui::EndPopup();
}

void GameLibrary::draw(bool* visible, const char* fam, const char* familyName, const char* const* fileTypes) {
    std::string want = folderFor ? folderFor(fam) : "";
    if (fam != family || want != root) {
        family = fam;
        root = dir = want;
        accent = accentFor(family);
        types.clear();
        for (const char* const* t = fileTypes; t && *t; t++) types.push_back(lower(*t));
        rescan = true;
        if (!*busy) status.clear();
    }
    if (!exists(dir)) dir = root;
    if (rescan) scan();
    loads = 0;

    ImGuiIO& io = ImGui::GetIO();
    ImGuiWindowFlags flags = 0;
    if ((KB_TOUCH || kbPadUi()) && area[2] > 0) {
        // iPad and iPhone: the whole screen below the menu bar
        ImGui::SetNextWindowPos(ImVec2(area[0], area[1]));
        ImGui::SetNextWindowSize(ImVec2(area[2], area[3]));
        flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse;
    } else {
        ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x * 0.9f, ImGui::GetFontSize() * 52),
                                        std::min(io.DisplaySize.y * 0.8f, ImGui::GetFontSize() * 40)), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    }
    std::string title = std::string(familyName) + " games###games";
    if (!ImGui::Begin(title.c_str(), visible, flags)) { ImGui::End(); return; }

    // where: the folder, and the way to another
    std::string where = dir.size() > root.size() ? dir.substr(root.size()) : "";
    ImGui::TextDisabled("%s", (root + where).c_str());
#ifndef KB_IOS
    ImGui::SameLine();
    if (ImGui::SmallButton("Choose Folder...")) {
        struct Ask { GameLibrary* lib; std::string fam; };
        kbShowOpenFolderDialog([](void* ud, const char* const* list, int) {
            std::unique_ptr<Ask> a(static_cast<Ask*>(ud));
            if (!list || !list[0]) return;
            std::string f = list[0];
            if (!f.empty() && f.back() != '/' && f.back() != '\\') f += '/';
            GameLibrary* lib = a->lib;
            std::string fm = a->fam;
            kbRunOnMainThread([lib, fm, f] { if (lib->setFolder) lib->setFolder(fm, f); lib->rescan = true; });
        }, new Ask{this, family}, win, root.c_str());
    }
#endif
    // a file somewhere else: the system's picker
    ImGui::SameLine();
    if (openOther && ImGui::SmallButton("Other File...")) openOther();
    // the tools: box art, finding, the view and the order
    if (boxart::packFor(family)) {
        bool any = false;
        for (auto& e : entries) if (!e.dir) any = true;
        ImGui::BeginDisabled(*busy || !any);
        if (ImGui::Button("Get Box Art")) getBoxArt(familyName, [this](const std::string& lib) { match(lib); });
        ImGui::EndDisabled();
        ImGui::SameLine();
    }
    bool listView = geti && geti("libList", 0), byRecent = geti && geti("libRecent", 0);
    if (ImGui::Button(listView ? "Grid" : "List") && seti) seti("libList", !listView);
    ImGui::SameLine();
    if (ImGui::Button(byRecent ? "A-Z" : "Recent") && seti) { seti("libRecent", !byRecent); rescan = true; }
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) forget();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 6, ImGui::GetContentRegionAvail().x));
    ImGui::InputTextWithHint("##find", "Find a game", find, sizeof find);
    if (!status.empty()) ImGui::TextWrapped("%s", status.c_str());
    ImGui::Separator();

    std::vector<int> shown;
    std::string f = lower(find);
    for (size_t i = 0; i < entries.size(); i++)
        if (f.empty() || entries[i].up || lower(entries[i].title).find(f) != std::string::npos) shown.push_back(int(i));

    ImGui::BeginChild("##grid", ImVec2(0, 0), kbPadUi() ? ImGuiChildFlags_NavFlattened : ImGuiChildFlags_None);
    // a controller starts on the first game (or the folder just left)
    auto land = [this](int i) {
        if (!landing || !kbPadUi() || ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown) ||      // (not with the press that opened this)
             (entries[size_t(i)].up && entries.size() > 1)) return;
        if (!landOn.empty() && entries[size_t(i)].path != landOn) return;
        ImGui::FocusItem();
        ImGui::SetNavCursorVisible(true);
        landing = false;
    };
    bool any = false;
    for (auto& e : entries) if (!e.up) any = true;
    if (!any) {
        ImGui::TextWrapped("No %s games in this folder yet.", familyName);
#ifdef KB_IOS
        ImGui::TextWrapped("Put them in Kilobyte's \"%s\" folder in the Files app, then tap Refresh.", familyName);
#else
        ImGui::TextWrapped("Choose the folder where you keep them, or put them in this one.");
#endif
    }
    if (!ImGui::IsMouseDown(0)) longPressed = false;
    float fs = ImGui::GetFontSize(), gap = ImGui::GetStyle().ItemSpacing.x;
    int open = -1;
    if (listView) {
        // a row each: a small picture and the name
        float rowH = fs * 3.2f, picW = rowH * 0.75f;
        ImGuiListClipper clip;
        clip.Begin(int(shown.size()), rowH + ImGui::GetStyle().ItemSpacing.y);
        while (clip.Step())
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
                const Entry& e = entries[size_t(shown[size_t(r)])];
                ImGui::PushID(shown[size_t(r)]);
                ImGui::InvisibleButton("##row", ImVec2(ImGui::GetContentRegionAvail().x, rowH), kbPadUi() ? ImGuiButtonFlags_EnableNav : 0);
                land(shown[size_t(r)]);
                bool hot = ImGui::IsItemHovered();
                if (activated()) open = shown[size_t(r)];
                if (longPressed && ImGui::IsItemActive() && !ImGui::IsPopupOpen("##gamemenu")) { menuEntry = shown[size_t(r)]; menuWanted = true; }
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { menuEntry = shown[size_t(r)]; menuWanted = true; }
                ImVec2 at = ImGui::GetItemRectMin(), to = ImGui::GetItemRectMax();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                if (hot) dl->AddRectFilled(at, to, ImGui::GetColorU32(ImGuiCol_HeaderHovered), fs * 0.2f);
                ImGui::SetCursorScreenPos(at);
                ImGui::Dummy(ImVec2(picW, rowH));
                drawTile(e, picW, rowH, false);
                ImGui::SetCursorScreenPos(ImVec2(at.x + picW + fs, at.y + (rowH - ImGui::GetTextLineHeight()) / 2));
                ImGui::TextUnformatted(e.up ? "Up" : e.title.c_str());
                ImGui::SetCursorScreenPos(ImVec2(at.x, to.y + ImGui::GetStyle().ItemSpacing.y));
                ImGui::Dummy(ImVec2(0, 0));
                ImGui::PopID();
            }
        clip.End();
    } else {
        float tileW = fs * 8.5f, tileH = tileW * 4 / 3, labelH = ImGui::GetTextLineHeight() * 2;
        int cols = std::max(1, int((ImGui::GetContentRegionAvail().x + gap) / (tileW + gap)));
        int rows = int((shown.size() + size_t(cols) - 1) / size_t(cols));
        ImGuiListClipper clip;
        clip.Begin(rows, tileH + labelH + ImGui::GetStyle().ItemSpacing.y * 2);
        while (clip.Step())
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++)
                for (int c = 0; c < cols; c++) {
                    size_t i = size_t(r) * size_t(cols) + size_t(c);
                    if (i >= shown.size()) break;
                    const Entry& e = entries[size_t(shown[i])];
                    if (c > 0) ImGui::SameLine();
                    ImGui::BeginGroup();
                    ImGui::PushID(shown[i]);
                    ImGui::InvisibleButton("##tile", ImVec2(tileW, tileH), kbPadUi() ? ImGuiButtonFlags_EnableNav : 0);
                    land(shown[i]);
                    bool hot = ImGui::IsItemHovered();
                    if (activated()) open = shown[i];
                    if (longPressed && ImGui::IsItemActive() && !ImGui::IsPopupOpen("##gamemenu")) { menuEntry = shown[i]; menuWanted = true; }
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { menuEntry = shown[i]; menuWanted = true; }
                    drawTile(e, tileW, tileH, hot);
                    // under it, its name (a picture's title; folders always)
                    ImVec2 lp = ImGui::GetCursorScreenPos();
                    ImVec4 lclip(lp.x, lp.y, lp.x + tileW, lp.y + labelH);
                    bool named = e.dir || picture(e.pic) != nullptr;
                    if (named) {
                        float tw = ImGui::CalcTextSize(e.title.c_str(), nullptr, false, tileW).x;
                        ImGui::GetWindowDrawList()->AddText(nullptr, 0, ImVec2(lp.x + std::max(0.0f, (tileW - tw) / 2), lp.y),
                                                            ImGui::GetColorU32(ImGuiCol_Text), e.title.c_str(), nullptr, tileW, &lclip);
                    }
                    ImGui::Dummy(ImVec2(tileW, labelH));
                    if (hot && !e.up) ImGui::SetTooltip("%s", e.name.c_str());
                    ImGui::PopID();
                    ImGui::EndGroup();
                }
        clip.End();
    }
    if (!landOn.empty() && !ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown)) landOn.clear();         // (not in sight: the first one, next time round)
    ImGui::EndChild();
    drawGameMenu(familyName);
    drawSearch();
    ImGui::End();

    if (open >= 0) {
        Entry e = entries[size_t(open)];
        if (e.dir) {
            landing = true;
            landOn = e.up ? dir : "";
            dir = e.path;
            find[0] = 0;
            forget();
        } else if (openGame) {
            openGame(e.path);
            *visible = false;
        }
    }
    if (!*visible) { forget(); landing = true; landOn.clear(); }
}

// The controller's Back button: up a folder, and false at the top.
bool GameLibrary::back() {
    for (auto& e : entries) if (e.up) {
        landing = true;
        landOn = dir;
        dir = std::string(e.path);
        find[0] = 0;
        forget();
        return true;
    }
    return false;
}
