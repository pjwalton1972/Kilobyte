// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "platform.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace plat {

// Paths are kept in UTF-8; on Windows, std::filesystem needs telling.
static fs::path P(const std::string& s) {
#ifdef _WIN32
    return fs::u8path(s);
#else
    return fs::path(s);
#endif
}
static std::string S(const fs::path& p) {
#ifdef _WIN32
    return p.u8string();               // (a std::string in C++17)
#else
    return p.string();
#endif
}

bool exists(const std::string& p) { std::error_code e; return fs::exists(P(p), e); }

bool makeDir(const std::string& p) {
    std::error_code e;
    fs::create_directories(P(p), e);
    return fs::is_directory(P(p), e);
}

bool replace(const std::string& from, const std::string& to) {
    std::error_code e;
    fs::rename(P(from), P(to), e);
    return !e;
}

std::vector<std::string> list(const std::string& dir) {
    std::vector<std::string> out;
    std::error_code e;
    for (fs::directory_iterator it(P(dir), e), end; !e && it != end; it.increment(e))
        if (it->is_regular_file(e)) out.push_back(S(it->path().filename()));
    return out;
}

std::string programDir() {
#ifdef _WIN32
    wchar_t b[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, b, DWORD(sizeof b / sizeof b[0]));
    return S(fs::path(std::wstring(b, n)).parent_path());
#elif defined(__APPLE__)
    char b[4096];
    uint32_t n = sizeof b;
    if (_NSGetExecutablePath(b, &n) != 0) return ".";
    std::error_code e;
    fs::path exe = fs::canonical(b, e);
    if (e) exe = b;
    fs::path dir = exe.parent_path();                           // …/RetroBeeb Server.app/Contents/MacOS
    if (dir.filename() == "MacOS" && dir.parent_path().filename() == "Contents") return (dir.parent_path() / "Resources").string();
    return dir.string();
#else
    char b[4096];
    long n = readlink("/proc/self/exe", b, sizeof b - 1);
    if (n <= 0) return ".";
    return fs::path(std::string(b, size_t(n))).parent_path().string();
#endif
}

std::string defaultDataDir() {
#ifdef _WIN32
    PWSTR w = nullptr;
    std::string base = ".";
    if (SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &w) == S_OK) base = S(fs::path(w));
    CoTaskMemFree(w);
    return base + "\\RetroBeeb Server";
#elif defined(__APPLE__)
    const char* h = getenv("HOME");
    return std::string(h ? h : ".") + "/Library/Application Support/RetroBeeb Server";
#else
    return "/var/lib/retrobeeb-server";
#endif
}

std::string defaultBundleDir() {
#if defined(_WIN32) || defined(__APPLE__)
    return programDir() + "/bundled";
#else
    return "/usr/share/retrobeeb-server/bundled";
#endif
}

#ifndef __APPLE__        // (the Mac's are in tray_mac.mm)
void openUrl(const std::string& url) {
#ifdef _WIN32
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    std::string c = "xdg-open '" + url + "' >/dev/null 2>&1 &";
    if (system(c.c_str()) != 0) {}
#endif
}

void alert(const std::string& message) {
    fprintf(stderr, "%s\n", message.c_str());
#ifdef _WIN32
    MessageBoxA(nullptr, message.c_str(), "RetroBeeb Server", MB_OK | MB_ICONWARNING);
#endif
}
#endif

}  // namespace plat
