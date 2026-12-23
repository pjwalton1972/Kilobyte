// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "filebrowser.h"
#include "platform.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace filebrowser {
namespace {
struct Entry { std::string name; bool dir; Uint64 size; };

bool showing = false, folders = false, fresh = false;
SDL_DialogFileCallback callback = nullptr;
void* userdata = nullptr;
std::string dir, last;                  // last: the folder just come out of, to land on it
std::vector<std::string> types;         // lower case, no dots; empty for every file
std::vector<Entry> entries;
float dragged = 0;

std::string low(std::string s) { for (auto& c : s) c = char(SDL_tolower(uint8_t(c))); return s; }

// The top of the file system: "sdmc:/" on the Switch, "/" elsewhere. On a Vita,
// ux0:/data/, all that homebrew installed as "safe" may look at.
#ifdef KB_VITA
size_t rootLen(const std::string&) { return 10; }
#else
size_t rootLen(const std::string& p) { size_t c = p.find(":/"); return c == std::string::npos ? 1 : c + 2; }
#endif
bool atTop() { return dir.size() <= rootLen(dir); }

void scan() {
    entries.clear();
    SDL_EnumerateDirectory(dir.c_str(), [](void*, const char* base, const char* name) -> SDL_EnumerationResult {
        if (name[0] == '.') return SDL_ENUM_CONTINUE;
        SDL_PathInfo pi;
        if (!SDL_GetPathInfo((std::string(base) + name).c_str(), &pi)) return SDL_ENUM_CONTINUE;
        bool d = pi.type == SDL_PATHTYPE_DIRECTORY;
        if (!d) {
            if (folders) return SDL_ENUM_CONTINUE;
            std::string n = low(name);
            size_t dot = n.find_last_of('.');
            std::string ext = dot == std::string::npos ? "" : n.substr(dot + 1);
            if (!types.empty() && std::find(types.begin(), types.end(), ext) == types.end()) return SDL_ENUM_CONTINUE;
        }
        entries.push_back({name, d, pi.size});
        return SDL_ENUM_CONTINUE;
    }, nullptr);
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.dir != b.dir ? a.dir : low(a.name) < low(b.name);
    });
    fresh = true;
}

void go(const std::string& d) { dir = d; scan(); }

void up() {
    if (atTop()) return;
    std::string d = dir.substr(0, dir.size() - 1);
    size_t s = d.find_last_of('/');
    last = d.substr(s + 1);
    go(d.substr(0, s + 1));
}

void finish(const char* path) {
    showing = false;
    const char* list[2] = {path, nullptr};
    SDL_DialogFileCallback cb = callback;
    callback = nullptr;
    if (cb) cb(userdata, list, -1);     // (an empty list when it was cancelled)
}

void start(SDL_DialogFileCallback cb, void* ud, const char* from) {
    if (showing) finish(nullptr);
    callback = cb; userdata = ud;
    showing = true;
    last.clear();
    std::string d = from ? from : "";
    std::replace(d.begin(), d.end(), '\\', '/');
    SDL_PathInfo pi;
    // the folder asked for, or the nearest one above it that's there
    while (!d.empty() && !(SDL_GetPathInfo(d.c_str(), &pi) && pi.type == SDL_PATHTYPE_DIRECTORY)) {
        while (!d.empty() && d.back() == '/') d.pop_back();
        size_t s = d.find_last_of('/');
        d = s == std::string::npos ? "" : d.substr(0, s + 1);
    }
#ifdef KB_SWITCH
    if (d.empty()) d = "sdmc:/";
#elif defined(KB_VITA)
    if (d.compare(0, 10, "ux0:/data/") != 0) d = "ux0:/data/";
#else
    if (d.empty()) d = "/";
#endif
    if (d.back() != '/') d += '/';
    go(d);
}

std::string sizeText(Uint64 n) {
    char b[32];
    if (n >= 1024 * 1024) SDL_snprintf(b, sizeof b, "%.1f MB", double(n) / 1048576);
    else SDL_snprintf(b, sizeof b, "%d KB", int((n + 1023) / 1024));
    return b;
}
}  // namespace

void openFile(SDL_DialogFileCallback cb, void* ud, const SDL_DialogFileFilter* filters, int n, const char* from) {
    folders = false;
    types.clear();
    bool all = n <= 0;
    for (int i = 0; i < n; i++) {
        std::string t;
        for (const char* p = filters[i].pattern;; p++) {
            if (*p && *p != ';') { t += *p; continue; }
            if (t == "*") all = true;
            else if (!t.empty()) types.push_back(low(t));
            t.clear();
            if (!*p) break;
        }
    }
    if (all) types.clear();
    start(cb, ud, from);
}

void openFolder(SDL_DialogFileCallback cb, void* ud, const char* from) {
    folders = true;
    types.clear();
    start(cb, ud, from);
}

bool isOpen() { return showing; }

void back() {
    if (!showing) return;
    if (atTop()) finish(nullptr); else up();
}

void draw() {
    if (!showing) return;
    ImGuiIO& io = ImGui::GetIO();
    float fs = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    if (fresh) ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::Begin("Files###filebrowser", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(folders ? "Choose a folder" : "Choose a file");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", dir.c_str());
    const float bh = fs * 2.0f;
    bool cancel = ImGui::Button("Cancel", ImVec2(fs * 6, bh));
    ImGui::SameLine();
    ImGui::BeginDisabled(atTop());
    bool goUp = ImGui::Button("Up a Folder", ImVec2(fs * 9, bh));
    ImGui::EndDisabled();
    bool use = false;
    if (folders) { ImGui::SameLine(); use = ImGui::Button("Use This Folder", ImVec2(fs * 11, bh)); }
    ImGui::Separator();
    ImGui::BeginChild("##files", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
    if (io.MouseClicked[0]) dragged = 0;
    if (io.MouseDown[0]) dragged += std::fabs(io.MouseDelta.x) + std::fabs(io.MouseDelta.y);
    int chosen = -1;
    if (entries.empty()) ImGui::TextDisabled(folders ? "No folders in here." : "Nothing in here that can be opened.");
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0, 0.5f));
    bool landed = false;
    for (size_t i = 0; i < entries.size(); i++) {
        const Entry& e = entries[i];
        ImGui::PushID(int(i));
        std::string label = e.dir ? e.name + "/" : e.name;
        // (a finger that has moved is scrolling, not choosing)
        if (ImGui::Selectable(label.c_str(), false, 0, ImVec2(0, fs * 2.0f)) && (dragged < fs || !io.MouseReleased[0])) chosen = int(i);
        if (fresh && !landed && (last.empty() || last == e.name)) {
            ImGui::FocusItem();
            if (kbPadUi()) ImGui::SetNavCursorVisible(true);
            ImGui::SetScrollHereY(0.5f);
            landed = true;
        }
        if (!e.dir) {
            std::string s = sizeText(e.size);
            ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddText(ImVec2(b.x - ImGui::CalcTextSize(s.c_str()).x - fs * 0.5f, (a.y + b.y - fs) / 2),
                                                ImGui::GetColorU32(ImGuiCol_TextDisabled), s.c_str());
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    fresh = false;
    ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize(), from = ImGui::GetIO().MouseClickedPos[0];
    if (from.x >= at.x && from.x < at.x + size.x && from.y >= at.y && from.y < at.y + size.y && ImGui::IsMouseDragging(0, fs * 0.4f))
        ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);
    ImGui::EndChild();
    ImGui::End();
    if (cancel) finish(nullptr);
    else if (goUp) up();
    else if (use) { std::string d = dir; finish(d.c_str()); }
    else if (chosen >= 0) {
        Entry e = entries[size_t(chosen)];
        if (e.dir) { last.clear(); go(dir + e.name + "/"); }
        else { std::string f = dir + e.name; finish(f.c_str()); }
    }
}
}  // namespace filebrowser
