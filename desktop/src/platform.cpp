// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The platform calls for macOS, Windows and Linux (iOS has its own,
// iosplatform.mm; downloads on Apple's systems are in applenet.mm).
#include "platform.h"
#include <mutex>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <urlmon.h>
#elif !defined(__APPLE__)
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

static std::mutex mainWorkLock;
static std::vector<std::function<void()>> mainWork;

void kbRunOnMainThread(std::function<void()> fn) {
    std::lock_guard<std::mutex> g(mainWorkLock);
    mainWork.push_back(std::move(fn));
}

void kbRunMainThreadWork() {
    std::vector<std::function<void()>> work;
    {
        std::lock_guard<std::mutex> g(mainWorkLock);
        work.swap(mainWork);
    }
    for (auto& w : work) w();
}

#ifndef KB_IOS
void kbShowOpenFileDialog(SDL_DialogFileCallback cb, void* ud, SDL_Window* win, const SDL_DialogFileFilter* filters,
                          int nfilters, const char* defaultLocation, bool allowMany) {
    SDL_ShowOpenFileDialog(cb, ud, win, filters, nfilters, defaultLocation, allowMany);
}

void kbShowFolder(const std::string& path) {
    SDL_OpenURL(("file://" + path).c_str());
}
#endif

#ifndef __APPLE__
#ifndef _WIN32
// Linux: curl, or wget, which nearly every system has.
static bool runProgram(std::vector<std::string> args) {
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) return false;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {}
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif

void kbDownload(const std::string& url, const std::string& path, std::function<void(bool, const std::string&)> done) {
    std::thread([url, path, done] {
        std::string part = path + ".part", err;
        SDL_RemovePath(part.c_str());
#ifdef _WIN32
        auto wide = [](const std::string& s) {
            std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0)), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), int(w.size()));
            if (!w.empty()) w.pop_back();
            return w;
        };
        HRESULT r = URLDownloadToFileW(nullptr, wide(url).c_str(), wide(part).c_str(), 0, nullptr);
        bool ok = SUCCEEDED(r);
        if (!ok) err = "the download failed (error " + std::to_string(long(r)) + ")";
#else
        bool ok = runProgram({"curl", "-fsSL", "--retry", "2", "-A", "Kilobyte", "-o", part, url}) ||
                  runProgram({"wget", "-q", "-U", "Kilobyte", "-O", part, url});
        if (!ok) err = "the download failed (Kilobyte uses curl or wget for downloads)";
#endif
        if (ok && !SDL_RenamePath(part.c_str(), path.c_str())) { ok = false; err = SDL_GetError(); }
        if (!ok) SDL_RemovePath(part.c_str());
        kbRunOnMainThread([done, ok, err] { done(ok, err); });
    }).detach();
}
#endif
