// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Two kinds of service: svn folders (each page a file, perhaps gzipped; the
// folder's page lists them, and each file's ETag means only what changed
// comes again) and GitHub repositories (one zip when there's a new commit).
#include "ttxservices.h"
#include "platform.h"
#include "core/background.h"
#include "zipread.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <zlib.h>

const std::vector<TtxService> TTX_SERVICES = {
    {"Ceefax (London)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/London", "CeefaxLondon"},
    {"Ceefax (East)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/East", "CeefaxEast"},
    {"Ceefax (East Midlands)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/EastMidlands", "CeefaxEastMids"},
    {"Ceefax (Northern Ireland)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/NorthernIreland", "CeefaxNI"},
    {"Ceefax (Scotland)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/Scotland", "CeefaxScotland"},
    {"Ceefax (South)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/South", "CeefaxSouth"},
    {"Ceefax (South West)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/SouthWest", "CeefaxSouthWest"},
    {"Ceefax (Wales)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/Wales", "CeefaxWales"},
    {"Ceefax (West)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/West", "CeefaxWest"},
    {"Ceefax (Yorks and Lincs)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/Yorks%26Lincs", "CeefaxYorksAndLincs"},
    {"Ceefax (Worldwide)", "svn", "https://internal.nathanmediaservices.co.uk/svn/ceefax/Worldwide", "CeefaxWorldwide"},
    {"Teefax", "github", "teletexx/service-teefax", "Teefax"},
    {"Oracle", "github", "BrettRogersUK/oracle-teletext-recreation", "Oracle"},
    {"SPARK", "github", "spark-teletext/spark-teletext", "SPARK"},
    {"Nemetext", "github", "JamieNemeth/nemetext", "Nemetext"},
    {"Artfax", "github", "teletexx/service-artfax", "Artfax"},
    {"Webfax 1", "github", "Webfax-Teletext/Webfax-Teletext", "Webfax1"},
    {"Webfax 2", "github", "Webfax-Teletext/Webfax2-Teletext", "Webfax2"},
    {"Bollentekst", "svn", "https://feeds.bmn-online.nl/svn/teletext/bollentekst", "Bollentekst"},
    {"HBN1", "svn", "https://feeds.bmn-online.nl/svn/teletext/hbn1", "HBN1"},
};

const TtxService* ttxService(const std::string& path) {
    for (auto& s : TTX_SERVICES) if (path == s.path) return &s;
    return nullptr;
}

namespace {

std::string reason(const char* otherwise) { std::string e = kbFetchError(); return e.empty() ? otherwise : e; }

bool readAll(const std::string& p, std::string& out) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char b[16384]; size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) out.append(b, n);
    fclose(f);
    return true;
}

bool writeAll(const std::string& p, const void* d, size_t n) {
    std::string part = p + ".new";
    FILE* f = fopen(part.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(d, 1, n, f) == n;
    ok = fclose(f) == 0 && ok;
    return ok && kbReplaceFile(part, p);
}

bool gunzip(const std::string& in, std::string& out) {
    z_stream z{};
    if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) return false;
    z.next_in = (Bytef*)in.data();
    z.avail_in = uInt(in.size());
    out.clear();
    char buf[65536];
    int r;
    do {
        z.next_out = (Bytef*)buf; z.avail_out = sizeof buf;
        r = inflate(&z, Z_NO_FLUSH);
        out.append(buf, sizeof buf - z.avail_out);
    } while (r == Z_OK && out.size() < (8u << 20));
    inflateEnd(&z);
    return r == Z_STREAM_END;
}

// The state kept beside the pages: "key value" lines (revision, commit, and
// etag:<file> for each page).
std::map<std::string, std::string> loadState(const std::string& dir) {
    std::map<std::string, std::string> m;
    std::string t;
    if (!readAll(dir + ".state", t)) return m;
    size_t a = 0;
    while (a < t.size()) {
        size_t e = t.find('\n', a);
        std::string l = t.substr(a, e == std::string::npos ? std::string::npos : e - a);
        a = e == std::string::npos ? t.size() : e + 1;
        size_t sp = l.find(' ');
        if (sp != std::string::npos) m[l.substr(0, sp)] = l.substr(sp + 1);
    }
    return m;
}

void saveState(const std::string& dir, const std::map<std::string, std::string>& m) {
    std::string t;
    for (auto& kv : m) t += kv.first + " " + kv.second + "\n";
    writeAll(dir + ".state", t.data(), t.size());
}

bool safeName(const std::string& n) {
    if (n.empty() || n[0] == '.' || n.size() > 80) return false;
    for (char c : n) if (!(isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_')) return false;
    return true;
}

bool wanted(const std::string& n) {
    std::string l = n;
    for (auto& c : l) c = char(tolower((unsigned char)c));
    for (const char* x : {".tti", ".tti.gz", ".ttix", ".ttix.gz"}) {
        size_t k = strlen(x);
        if (l.size() > k && l.compare(l.size() - k, k, x) == 0) return true;
    }
    return l == "vbit.conf" || l == "vbit.conf.gz";
}

bool updateSvn(const std::string& dir, const TtxService& s, bool& changed, std::string& why) {
    std::string base = std::string(s.url) + "/", tag, html;
    std::string list = dir + ".list";
    int st = kbFetch(base, list, "", tag);
    if (st != 200 || !readAll(list, html)) { why = st ? "the server answered " + std::to_string(st) : reason("it couldn't be reached"); return false; }
    SDL_RemovePath(list.c_str());
    auto state = loadState(dir);
    size_t r = html.find("Revision ");
    std::string rev = r == std::string::npos ? "" : html.substr(r + 9, html.find_first_not_of("0123456789", r + 9) - r - 9);
    if (!rev.empty() && state["revision"] == rev) return true;
    std::set<std::string> keep;
    int fetched = 0;
    bool missed = false;             // a page that didn't come: not up to date yet
    for (size_t p = html.find("href=\""); p != std::string::npos; p = html.find("href=\"", p + 6)) {
        size_t e = html.find('"', p + 6);
        if (e == std::string::npos) break;
        std::string n = html.substr(p + 6, e - p - 6);
        if (!safeName(n) || !wanted(n)) continue;
        bool gz = n.size() > 3 && n.compare(n.size() - 3, 3, ".gz") == 0;
        std::string local = gz ? n.substr(0, n.size() - 3) : n;
        keep.insert(local);
        std::string dest = dir + local, have;
        bool exists = readAll(dest, have);
        std::string got = dir + ".fetch";
        int code = kbFetch(base + n, got, exists ? state["etag:" + n] : "", tag);
        if (code != 200 && code != 304) { missed = true; if (background::stopping()) break; }
        if (code == 200) {
            std::string raw, text;
            readAll(got, raw);
            SDL_RemovePath(got.c_str());
            if (gz) { if (!gunzip(raw, text)) continue; } else text = raw;
            if (writeAll(dest, text.data(), text.size())) {
                state["etag:" + n] = tag;
                changed = true;
                if (++fetched % 50 == 0) saveState(dir, state);      // (so if the app is closed these needn't be fetched again)
            }
        }
    }
    if (background::stopping()) { why = "closing"; saveState(dir, state); return false; }
    if (keep.empty()) { why = "no pages in its folder"; return false; }
    // Pages the service no longer has go.
    int count = 0;
    char** names = SDL_GlobDirectory(dir.c_str(), nullptr, 0, &count);
    for (int i = 0; names && i < count; i++) {
        std::string n = names[i];
        if (n[0] != '.' && !keep.count(n)) { SDL_RemovePath((dir + n).c_str()); changed = true; }
    }
    SDL_free(names);
    if (missed) state.erase("revision"); else state["revision"] = rev;
    saveState(dir, state);
    return true;
}

bool updateGithub(const std::string& dir, const TtxService& s, bool& changed, std::string& why) {
    std::string tag, body, info = dir + ".commit";
    int st = kbFetch(std::string("https://api.github.com/repos/") + s.url + "/commits/HEAD", info, "", tag);
    if (st != 200 || !readAll(info, body)) { why = st ? "GitHub answered " + std::to_string(st) : reason("GitHub couldn't be reached"); return false; }
    SDL_RemovePath(info.c_str());
    size_t k = body.find("\"sha\"");
    size_t q = k == std::string::npos ? k : body.find('"', body.find(':', k) + 1);
    std::string sha = q == std::string::npos ? "" : body.substr(q + 1, 40);
    auto state = loadState(dir);
    int have = 0;
    char** names = SDL_GlobDirectory(dir.c_str(), "*.tti*", 0, &have);
    SDL_free(names);
    if (!sha.empty() && state["commit"] == sha && have > 0) return true;
    std::string zipPath = dir + ".zip", zipData;
    st = kbFetch(std::string("https://codeload.github.com/") + s.url + "/zip/" + (sha.empty() ? "HEAD" : sha), zipPath, "", tag);
    if (st != 200 || !readAll(zipPath, zipData)) { why = reason("the download failed"); return false; }
    SDL_RemovePath(zipPath.c_str());
    std::vector<uint8_t> z(zipData.begin(), zipData.end());
    std::vector<ZipEntry> files;
    if (!readZip(z, files)) { why = "its zip couldn't be read"; return false; }
    // The pages, flat in the folder (their own folders' names joined on).
    int n = 0;
    int old = 0;
    char** olds = SDL_GlobDirectory(dir.c_str(), nullptr, 0, &old);
    for (int i = 0; olds && i < old; i++) if (olds[i][0] != '.') SDL_RemovePath((dir + olds[i]).c_str());
    SDL_free(olds);
    for (auto& f : files) {
        std::string name = f.name.substr(f.name.find('/') + 1);
        std::string leaf = name.substr(name.rfind('/') + 1);
        if (!wanted(leaf)) continue;
        std::string flat;
        for (char c : name) flat += c == '/' ? '_' : c;
        if (leaf == "vbit.conf") flat = "vbit.conf";
        if (!safeName(flat)) continue;
        if (writeAll(dir + flat, f.data.data(), f.data.size())) n++;
    }
    if (!n) { why = "no pages in it"; return false; }
    state["commit"] = sha;
    saveState(dir, state);
    changed = true;
    return true;
}

}  // namespace

bool ttxUpdate(const std::string& root, const TtxService& s, bool& changed, std::string& why) {
    changed = false;
    std::string dir = root + s.path + "/";
    SDL_CreateDirectory(dir.c_str());
    return std::string(s.kind) == "svn" ? updateSvn(dir, s, changed, why) : updateGithub(dir, s, changed, why);
}
