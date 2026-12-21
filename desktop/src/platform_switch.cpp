// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The platform calls for a Nintendo Switch running homebrew (libnx).
#include "core/background.h"
#include "platform.h"
#ifdef KB_SWITCH
#include <switch.h>
#include <curl/curl.h>
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>
#include <exception>

static bool romfs = false, sockets = false;

// ---- the log: sdmc:/switch/<app>/start.log, a fresh one each time. Each line
// is written and closed at once, so what's there after a crash is all of it.
static const char* const LOG = "sdmc:/switch/" APP_NAME "/start.log";
void kbStartLog(const char* step) {
    if (FILE* f = fopen(LOG, "a")) {
        fprintf(f, "%8llu ms  %s\n", static_cast<unsigned long long>(armTicksToNs(armGetSystemTick()) / 1000000), step);
        fclose(f);
    }
}
static void sdlLog(void*, int, SDL_LogPriority, const char* message) { kbStartLog(message); }

void kbFatal(const char* message) {
    kbStartLog(message);
    SDL_Quit();
    consoleInit(nullptr);
    printf("\n  " APP_NAME " couldn't start:\n\n  %s\n\n  (The log is %s)\n\n  Press + to close.\n", message, LOG);
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
}

// A crash: where it was, as offsets into the program (for addr2line on the
// .elf), then on to the system's own crash report.
extern "C" {
extern char __start__[] __attribute__((visibility("hidden")));
alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
void __libnx_exception_handler(ThreadExceptionDump* c) {
    char b[256];
    u64 base = u64(__start__);
    snprintf(b, sizeof b, "CRASH type %x at +%llx from +%llx, address %llx", unsigned(c->error_desc), static_cast<unsigned long long>(c->pc.x - base),
             static_cast<unsigned long long>(c->lr.x - base), static_cast<unsigned long long>(c->far.x));
    kbStartLog(b);
    u64 fp = c->fp.x;
    for (int i = 0; i < 24 && fp && !(fp & 7); i++) {
        MemoryInfo mi;
        u32 pi;
        if (R_FAILED(svcQueryMemory(&mi, &pi, fp)) || !(mi.perm & Perm_R)) break;
        u64 next = reinterpret_cast<u64*>(fp)[0], ret = reinterpret_cast<u64*>(fp)[1];
        snprintf(b, sizeof b, "  from +%llx", static_cast<unsigned long long>(ret - base));
        kbStartLog(b);
        if (next <= fp) break;
        fp = next;
    }
}
}

void kbSystemStart() {
    // An error nobody caught: say what in the log, and stop here for the
    // system's crash report (an ordinary exit would leave threads running in
    // memory that's been given back, and take the whole Switch down).
    std::set_terminate([] {
        try { if (std::exception_ptr e = std::current_exception()) std::rethrow_exception(e); kbStartLog("STOPPED: terminated"); }
        catch (const std::exception& e) { kbStartLog((std::string("STOPPED: ") + e.what()).c_str()); }
        catch (...) { kbStartLog("STOPPED: an unknown error"); }
        svcBreak(BreakReason_Panic, 0, 0);
        svcExitProcess();
    });
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/" APP_NAME, 0777);
    remove(LOG);
    kbStartLog(APP_NAME " " KILOBYTE_VERSION);
    SDL_SetLogOutputFunction(sdlLog, nullptr);
    char b[128];
    Result r = romfsInit();                            // the ROMs, discs and fonts, inside the .nro
    romfs = R_SUCCEEDED(r);
    snprintf(b, sizeof b, "files in the .nro: %s (%x)", romfs ? "ok" : "FAILED", unsigned(r));
    kbStartLog(b);
    r = socketInitializeDefault();
    sockets = R_SUCCEEDED(r);
    snprintf(b, sizeof b, "network: %s (%x)", sockets ? "ok" : "FAILED", unsigned(r));
    kbStartLog(b);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    appletLockExit();                                  // closed from the HOME menu: time to save first
}

void kbSystemEnd() {
    background::stop();                                // a download still going gives up; nothing may outlive the program
    curl_global_cleanup();
    if (sockets) socketExit();
    if (romfs) romfsExit();
    appletUnlockExit();
}

bool kbDocked() { return appletGetOperationMode() == AppletOperationMode_Console; }

// Why a download failed, in words. A Switch whose battery has been flat can have
// the wrong date, and then no website's certificate is in date.
static thread_local std::string fetchError;
std::string kbFetchError() { return fetchError; }
static std::string why(CURLcode rc) {
    if (time(nullptr) < time_t(KB_BUILT) - 2 * 86400) return "the Switch's clock is wrong, so websites can't be checked: set the date and time in System Settings";
    switch (rc) {
        case CURLE_COULDNT_RESOLVE_HOST: return "its address couldn't be found: is the Switch online?";
        case CURLE_COULDNT_CONNECT: return "it couldn't be connected to: is the Switch online?";
        case CURLE_OPERATION_TIMEDOUT: return "it took too long to answer";
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_PEER_FAILED_VERIFICATION: return "its certificate wasn't accepted: check the date and time in System Settings";
        default: return curl_easy_strerror(rc);
    }
}

static size_t toFile(char* p, size_t n, size_t c, void* f) { return fwrite(p, n, c, static_cast<FILE*>(f)) * n; }
static size_t header(char* p, size_t n, size_t c, void* out) {
    std::string l(p, n * c);
    std::string& tag = *static_cast<std::string*>(out);
    if (l.rfind("HTTP/", 0) == 0) tag.clear();         // (a redirect's own headers don't count)
    else if (l.size() > 5 && SDL_strncasecmp(l.c_str(), "etag:", 5) == 0) {
        std::string v = l.substr(5);
        while (!v.empty() && v[0] == ' ') v.erase(0, 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == '\n' || v.back() == ' ')) v.pop_back();
        tag = v;
    }
    return n * c;
}

int kbFetch(const std::string& url, const std::string& path, const std::string& etag, std::string& newEtag) {
    newEtag.clear();
    fetchError.clear();
    if (background::stopping()) return 0;
    std::string part = path + ".part";
    FILE* f = fopen(part.c_str(), "wb");
    if (!f) return 0;
    long status = 0;
    CURLcode rc = CURLE_FAILED_INIT;
    if (CURL* c = curl_easy_init()) {
        curl_slist* h = nullptr;
        if (!etag.empty()) h = curl_slist_append(h, ("If-None-Match: " + etag).c_str());
        curl_easy_setopt(c, CURLOPT_URL, url.c_str());
        curl_easy_setopt(c, CURLOPT_USERAGENT, APP_NAME);
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, toFile);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
        curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, header);
        curl_easy_setopt(c, CURLOPT_HEADERDATA, &newEtag);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, +[](void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int { return background::stopping() ? 1 : 0; });
        if (h) curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
        rc = curl_easy_perform(c);
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
        curl_slist_free_all(h);
        curl_easy_cleanup(c);
    }
    if (fclose(f) != 0) rc = CURLE_WRITE_ERROR;
    if (rc != CURLE_OK || status != 200) {
        if (rc != CURLE_OK) { fetchError = why(rc); SDL_Log("%s: %s (%d)", url.c_str(), curl_easy_strerror(rc), int(rc)); }
        remove(part.c_str());
        return rc == CURLE_OK ? int(status) : 0;
    }
    return kbReplaceFile(part, path) ? 200 : 0;
}

void kbDownload(const std::string& url, const std::string& path, std::function<void(bool, const std::string&)> done) {
    background::run([url, path, done] {
        std::string tag;
        int st = kbFetch(url, path, "", tag);
        std::string err = st == 200 ? "" : st ? "the server answered " + std::to_string(st) : kbFetchError().empty() ? "the download failed" : kbFetchError();
        kbRunOnMainThread([done, st, err] { done(st == 200, err); });
    });
}
#endif
