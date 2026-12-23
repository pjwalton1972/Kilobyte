// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The platform calls for macOS, Windows and Linux (iOS has its own,
// iosplatform.mm; downloads on Apple's systems are in applenet.mm).
#include "core/background.h"
#include "platform.h"
#include "filebrowser.h"
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <urlmon.h>
#elif !defined(__APPLE__) && !defined(KB_CONSOLE)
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
    if (kbOwnFileDialogs()) { filebrowser::openFile(cb, ud, filters, nfilters, defaultLocation); return; }
    SDL_ShowOpenFileDialog(cb, ud, win, filters, nfilters, defaultLocation, allowMany);
}

void kbShowFolder(const std::string& path) {
    SDL_OpenURL(("file://" + path).c_str());
}

void kbPrintPdf(const std::string& path, const std::string&) {
    SDL_OpenURL(("file://" + path).c_str());
}
#endif

bool kbPadUi() {
#ifdef KB_CONSOLE
    return true;
#else
    static const bool t = SDL_getenv("KILOBYTE_PADUI") != nullptr;
    return t;
#endif
}
bool kbOwnFileDialogs() { return kbPadUi(); }

void kbShowOpenFolderDialog(SDL_DialogFileCallback cb, void* ud, SDL_Window* win, const char* defaultLocation) {
    if (kbOwnFileDialogs()) filebrowser::openFolder(cb, ud, defaultLocation);
    else SDL_ShowOpenFolderDialog(cb, ud, win, defaultLocation, false);
}

bool kbReplaceFile(const std::string& from, const std::string& to) {
#ifdef KB_CONSOLE
    // its file system won't rename over a file that's there
    SDL_PathInfo pi;
    if (SDL_GetPathInfo(from.c_str(), &pi) && pi.type == SDL_PATHTYPE_FILE) remove(to.c_str());
#endif
    return SDL_RenamePath(from.c_str(), to.c_str());
}

#ifndef KB_CONSOLE
void kbSystemStart() {}
void kbSystemEnd() { background::stop(); }        // (only where threads are kept: see core/background.h)
void kbStartLog(const char*) {}
void kbFatal(const char*) {}
bool kbDocked() { return false; }
bool kbRightChooses() { return false; }
std::string kbFetchError() { return ""; }
#endif

#if !defined(__APPLE__) && !defined(KB_CONSOLE)
// kbFetch: curl (Linux has it, and Windows 10 and 11 have curl.exe), with the
// response's headers in a file beside, for the status and the ETag.
static bool runCurl(const std::vector<std::string>& args);
int kbFetch(const std::string& url, const std::string& path, const std::string& etag, std::string& newEtag) {
    std::string part = path + ".part", head = path + ".head";
    std::vector<std::string> a = {"-sS", "-L", "--max-time", "60", "-A", "Kilobyte teletext", "-D", head, "-o", part};
    if (!etag.empty()) { a.push_back("-H"); a.push_back("If-None-Match: " + etag); }
    a.push_back(url);
    bool ran = runCurl(a);
    int status = 0;
    newEtag.clear();
    if (FILE* f = fopen(head.c_str(), "rb")) {
        char line[1024];
        while (fgets(line, sizeof line, f)) {
            std::string l = line;
            if (l.rfind("HTTP/", 0) == 0) { size_t sp = l.find(' '); status = sp == std::string::npos ? 0 : atoi(l.c_str() + sp + 1); newEtag.clear(); }
            else if (l.size() > 5 && (l.compare(0, 5, "ETag:") == 0 || l.compare(0, 5, "etag:") == 0)) {
                std::string v = l.substr(5);
                while (!v.empty() && (v[0] == ' ')) v.erase(0, 1);
                while (!v.empty() && (v.back() == '\r' || v.back() == '\n' || v.back() == ' ')) v.pop_back();
                newEtag = v;
            }
        }
        fclose(f);
    }
    SDL_RemovePath(head.c_str());
    if (!ran || status != 200) { SDL_RemovePath(part.c_str()); return ran ? status : 0; }
    if (!kbReplaceFile(part, path)) return 0;
    return 200;
}

#ifdef _WIN32
static bool runCurl(const std::vector<std::string>& args) {
    std::wstring cmd = L"curl.exe";
    for (auto& a : args) {
        std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, a.c_str(), -1, nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, a.c_str(), -1, w.data(), int(w.size()));
        if (!w.empty()) w.pop_back();
        cmd += L" \"" + w + L"\"";           // (the addresses and names here hold no quotes)
    }
    STARTUPINFOW si{}; si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return code == 0;
}
#endif

#ifndef _WIN32
static bool runProgram(std::vector<std::string> args);
static bool runCurl(const std::vector<std::string>& args) {
    std::vector<std::string> a = {"curl"};
    a.insert(a.end(), args.begin(), args.end());
    return runProgram(a);
}
#endif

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
    background::run([url, path, done] {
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
    });
}
#endif

#ifndef KB_IOS
void kbBattery(int& percent, bool& charging, int& minutesLeft) {
    int secs = -1, pct = -1;
    SDL_PowerState ps = SDL_GetPowerInfo(&secs, &pct);
    bool has = ps != SDL_POWERSTATE_NO_BATTERY && ps != SDL_POWERSTATE_UNKNOWN && ps != SDL_POWERSTATE_ERROR;
    percent = has ? pct : -1;
    charging = ps == SDL_POWERSTATE_CHARGING || ps == SDL_POWERSTATE_CHARGED;
    minutesLeft = has && !charging && secs > 0 ? secs / 60 : -1;
    if (const char* t = SDL_getenv("KILOBYTE_BATTERY")) { percent = atoi(t); charging = false; minutesLeft = 190; }   // tests
}
#endif
