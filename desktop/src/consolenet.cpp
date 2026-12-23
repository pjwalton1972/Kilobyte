// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Downloads on the games consoles (the Switch and the Vita), with libcurl.
#include "core/background.h"
#include "platform.h"
#ifdef KB_CONSOLE
#include <curl/curl.h>
#include <cstdio>
#include <ctime>
#ifdef KB_VITA
#define CONSOLE "Vita"
#define SETTINGS "Settings"
#else
#define CONSOLE "Switch"
#define SETTINGS "System Settings"
#endif

// Why a download failed, in words. A console whose battery has been flat can have
// the wrong date, and then no website's certificate is in date.
static thread_local std::string fetchError;
std::string kbFetchError() { return fetchError; }
static std::string why(CURLcode rc) {
    if (time(nullptr) < time_t(KB_BUILT) - 2 * 86400) return "the " CONSOLE "'s clock is wrong, so websites can't be checked: set the date and time in " SETTINGS;
    switch (rc) {
        case CURLE_COULDNT_RESOLVE_HOST: return "its address couldn't be found: is the " CONSOLE " online?";
        case CURLE_COULDNT_CONNECT: return "it couldn't be connected to: is the " CONSOLE " online?";
        case CURLE_OPERATION_TIMEDOUT: return "it took too long to answer";
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_PEER_FAILED_VERIFICATION: return "its certificate wasn't accepted: check the date and time in " SETTINGS;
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

// Kept from one download to the next: a website's connection stays open for the
// next page from it, and it's opening one that takes the time (the certificates'
// list alone is a third of a second's work for a Vita).
struct Fetcher {
    CURL* c = curl_easy_init();
    ~Fetcher() { if (c) curl_easy_cleanup(c); }
};

int kbFetch(const std::string& url, const std::string& path, const std::string& etag, std::string& newEtag) {
    newEtag.clear();
    fetchError.clear();
    if (background::stopping()) return 0;
    std::string part = path + ".part";
    FILE* f = fopen(part.c_str(), "wb");
    if (!f) return 0;
    long status = 0;
    CURLcode rc = CURLE_FAILED_INIT;
    static thread_local Fetcher fetcher;
    if (CURL* c = fetcher.c) {
        curl_easy_reset(c);
        curl_slist* h = nullptr;
        if (!etag.empty()) h = curl_slist_append(h, ("If-None-Match: " + etag).c_str());
        curl_easy_setopt(c, CURLOPT_URL, url.c_str());
#ifdef KB_VITA
        curl_easy_setopt(c, CURLOPT_CAINFO, "app0:/cacert.pem");       // (the Vita's own list is years old)
#endif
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
        curl_easy_reset(c);
        curl_slist_free_all(h);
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
